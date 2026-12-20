<?php
// PubCraft relay / signaling server (pure PHP, file based, works on free shared hosting).
//
// Nobody needs a public IP or port forwarding: the host PC and every player only make
// OUTGOING https requests to this script, and it passes the bytes between them.
//
//   host PC  --POST action=host-->   index.php   <--POST action=client--  player
//
// Actions (all answers are text/plain; errors start with "ERR|"):
//   register&room=R            host PC opens room R            -> OK|hostToken
//   host&room=R&tok=T&seq=N    host PC exchange (body = frames) -> frames
//   unhost&room=R&tok=T        host PC closes the room
//   join&room=R                player joins                     -> OK|cid|clientToken
//   client&room=R&cid=C&tok=T&seq=N   player exchange (body = raw bytes) -> frames
//   leave&room=R&cid=C&tok=T   player leaves
//
// Frame format (both directions): "<cid> <len>\n" followed by <len> raw bytes.
//   len = -2  (host side only) a new player connected
//   len = -1  that connection is closed

header('Content-Type: text/plain; charset=utf-8');
header('Cache-Control: no-store');
header('Access-Control-Allow-Origin: *');

const HOST_TTL   = 15;        // host is "online" if it exchanged within this many seconds
const CLIENT_TTL = 20;        // player is dropped after this many seconds of silence
const MAX_CHUNK  = 262144;    // max bytes handed out per connection per exchange
const MAX_TOTAL  = 1048576;   // max bytes per exchange response
const MAX_QUEUE  = 8388608;   // max queued bytes per connection (protects the disk)
const MAX_CLIENTS = 32;

$dataDir = __DIR__ . '/data';
if (!is_dir($dataDir)) { @mkdir($dataDir, 0777, true); }

function safe_room($s) {
    $s = preg_replace('/[^a-zA-Z0-9_\-]/', '', (string)$s);
    if ($s === '') $s = 'pubcraft';
    return substr($s, 0, 32);
}
function out($s) { echo $s; exit; }
function jread($f) { $d = is_file($f) ? json_decode((string)@file_get_contents($f), true) : null; return is_array($d) ? $d : null; }
function jwrite($f, $a) { file_put_contents($f, json_encode($a), LOCK_EX); }
function append_locked($f, $data) {
    $h = @fopen($f, 'ab'); if (!$h) return;
    flock($h, LOCK_EX); fwrite($h, $data); fflush($h); flock($h, LOCK_UN); fclose($h);
}
// read up to $max bytes from the front of a queue file and remove them from it
function take($f, $max) {
    if (!is_file($f)) return '';
    $h = @fopen($f, 'c+'); if (!$h) return '';
    flock($h, LOCK_EX);
    $d = stream_get_contents($h);
    $res = '';
    if ($d !== false && $d !== '') {
        $res = substr($d, 0, $max);
        $rest = substr($d, $max);
        ftruncate($h, 0); rewind($h);
        if ($rest !== '' && $rest !== false) fwrite($h, $rest);
    }
    fflush($h); flock($h, LOCK_UN); fclose($h);
    return $res;
}
function next_id($dir) {
    $h = fopen($dir . '/next', 'c+'); flock($h, LOCK_EX);
    $n = (int)stream_get_contents($h) + 1;
    ftruncate($h, 0); rewind($h); fwrite($h, (string)$n); fflush($h);
    flock($h, LOCK_UN); fclose($h);
    return $n;
}
function rrmdir($d) {
    if (!is_dir($d)) return;
    foreach (scandir($d) as $e) { if ($e === '.' || $e === '..') continue; $p = "$d/$e"; is_dir($p) ? rrmdir($p) : @unlink($p); }
    @rmdir($d);
}
function frame($cid, $len, $data = '') { return $cid . ' ' . $len . "\n" . $data; }
function size_of($f) { return is_file($f) ? (int)filesize($f) : 0; }
function drop_client($dir, $cid) {
    foreach (['c_%d.json', 'c_%d.closed', 'c_%d.resp', 'up_%d.bin', 'down_%d.bin'] as $t) @unlink($dir . '/' . sprintf($t, $cid));
}

$action = $_GET['action'] ?? '';
$room   = safe_room($_GET['room'] ?? 'pubcraft');
$tok    = preg_replace('/[^a-f0-9]/', '', (string)($_GET['tok'] ?? ''));
$seq    = (int)($_GET['seq'] ?? 0);
$ip     = $_SERVER['REMOTE_ADDR'] ?? '0.0.0.0';
$now    = time();
$dir    = $dataDir . '/r_' . $room;
$hostF  = $dir . '/host.json';

if ($action === 'register') {
    $h = jread($hostF);
    if ($h && ($now - (int)$h['ts']) < HOST_TTL && ($h['ip'] ?? '') !== $ip) out('ERR|busy');
    // occasional cleanup of abandoned rooms
    if (mt_rand(1, 20) === 1) {
        foreach (glob($dataDir . '/r_*', GLOB_ONLYDIR) as $d) {
            $o = jread($d . '/host.json');
            if (!$o || ($now - (int)$o['ts']) > 3600) rrmdir($d);
        }
    }
    rrmdir($dir); @mkdir($dir, 0777, true);
    $t = bin2hex(random_bytes(8));
    jwrite($hostF, ['tok' => $t, 'ts' => $now, 'ip' => $ip, 'seq' => 0]);
    out("OK|$t");
}

if ($action === 'unhost') {
    $h = jread($hostF);
    if ($h && hash_equals($h['tok'], $tok)) rrmdir($dir);
    out('OK');
}

if ($action === 'join') {
    $h = jread($hostF);
    if (!$h) out('ERR|not_found');
    if (($now - (int)$h['ts']) > HOST_TTL) out('ERR|host_offline');
    if (count(glob($dir . '/c_*.json')) >= MAX_CLIENTS) out('ERR|full');
    $cid = next_id($dir);
    $t = bin2hex(random_bytes(8));
    jwrite($dir . "/c_$cid.json", ['tok' => $t, 'ts' => $now, 'seq' => 0]);
    append_locked($dir . '/events.q', "C $cid\n");
    out("OK|$cid|$t");
}

if ($action === 'leave') {
    $cid = (int)($_GET['cid'] ?? 0);
    $c = jread($dir . "/c_$cid.json");
    if ($c && hash_equals($c['tok'], $tok) && !is_file($dir . "/c_$cid.closed")) {
        touch($dir . "/c_$cid.closed");
        append_locked($dir . '/events.q', "X $cid\n");
    }
    out('OK');
}

if ($action === 'host') {
    $h = jread($hostF);
    if (!$h) out('ERR|not_found');
    if (!hash_equals($h['tok'], $tok)) out('ERR|auth');
    // retry of the previous request (its answer got lost): hand out the same answer again
    if ($seq > 0 && $seq === (int)$h['seq'] && is_file($dir . '/host.resp')) {
        $h['ts'] = $now; jwrite($hostF, $h);
        out((string)file_get_contents($dir . '/host.resp'));
    }
    // 1) frames from the host -> queues of the players
    $body = (string)file_get_contents('php://input');
    $pos = 0; $n = strlen($body);
    while ($pos < $n) {
        $nl = strpos($body, "\n", $pos); if ($nl === false) break;
        $p = explode(' ', substr($body, $pos, $nl - $pos));
        if (count($p) !== 2) break;
        $cid = (int)$p[0]; $len = (int)$p[1];
        $pos = $nl + 1;
        if ($len < 0) {
            if (is_file($dir . "/c_$cid.json") && !is_file($dir . "/c_$cid.closed")) touch($dir . "/c_$cid.closed");
        } else {
            if ($pos + $len > $n) break;
            $data = substr($body, $pos, $len); $pos += $len;
            if ($len > 0 && is_file($dir . "/c_$cid.json") && !is_file($dir . "/c_$cid.closed")
                && size_of($dir . "/down_$cid.bin") < MAX_QUEUE) append_locked($dir . "/down_$cid.bin", $data);
        }
    }
    // 2) events (joined / left) and data of the players -> host
    $resp = '';
    foreach (explode("\n", take($dir . '/events.q', 65536)) as $ev) {
        if ($ev === '') continue;
        $e = explode(' ', $ev); $cid = (int)($e[1] ?? 0);
        if ($e[0] === 'C') $resp .= frame($cid, -2);
        elseif ($e[0] === 'X') $resp .= frame($cid, -1);
    }
    foreach (glob($dir . '/c_*.json') as $f) {
        $cid = (int)substr(basename($f), 2);
        $c = jread($f); if (!$c) continue;
        $closed = is_file($dir . "/c_$cid.closed");
        if (!$closed && ($now - (int)$c['ts']) > CLIENT_TTL) {       // player vanished
            touch($dir . "/c_$cid.closed"); $closed = true;
            $resp .= frame($cid, -1);
        }
        if ($closed) {
            if (($now - (int)$c['ts']) > CLIENT_TTL) drop_client($dir, $cid);
            continue;
        }
        if (strlen($resp) >= MAX_TOTAL) continue;
        $d = take($dir . "/up_$cid.bin", MAX_CHUNK);
        if ($d !== '') $resp .= frame($cid, strlen($d), $d);
    }
    $h['ts'] = $now; $h['seq'] = $seq;
    if ($seq > 0) file_put_contents($dir . '/host.resp', $resp, LOCK_EX);
    jwrite($hostF, $h);
    out($resp);
}

if ($action === 'client') {
    $cid = (int)($_GET['cid'] ?? 0);
    $cf = $dir . "/c_$cid.json";
    $c = jread($cf);
    if (!$c) out('ERR|not_found');
    if (!hash_equals($c['tok'], $tok)) out('ERR|auth');
    $h = jread($hostF);
    $hostGone = !$h || ($now - (int)$h['ts']) > HOST_TTL;
    if (is_file($dir . "/c_$cid.closed") || $hostGone) {
        drop_client($dir, $cid);
        out(frame($cid, -1));
    }
    if ($seq > 0 && $seq === (int)$c['seq'] && is_file($dir . "/c_$cid.resp")) {
        $c['ts'] = $now; jwrite($cf, $c);
        out((string)file_get_contents($dir . "/c_$cid.resp"));
    }
    $body = (string)file_get_contents('php://input');
    if ($body !== '' && size_of($dir . "/up_$cid.bin") < MAX_QUEUE) append_locked($dir . "/up_$cid.bin", $body);
    $d = take($dir . "/down_$cid.bin", MAX_CHUNK);
    $resp = $d === '' ? '' : frame($cid, strlen($d), $d);
    $c['ts'] = $now; $c['seq'] = $seq;
    if ($seq > 0) file_put_contents($dir . "/c_$cid.resp", $resp, LOCK_EX);
    jwrite($cf, $c);
    out($resp);
}

out('PubCraft relay server OK');
