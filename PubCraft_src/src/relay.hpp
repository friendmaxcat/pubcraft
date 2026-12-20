#pragma once
#include "common.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
#include <atomic>
#include <memory>
#include <string>

// Pause between two HTTP exchanges with the relay (index.php) while there is little traffic.
// Bigger value = fewer requests to the web host, but more latency.
#ifndef RELAY_POLL_MS
#define RELAY_POLL_MS 100
#endif

// Tunnel for the PC that hosts the game. For every player that joins through the relay it opens a
// plain TCP connection to the local game server (127.0.0.1:port) and passes the bytes through
// index.php. The game protocol itself is untouched. Only outgoing HTTPS is used: no public IP,
// no port forwarding.
class RelayHost {
public:
    struct State { std::atomic<bool> run{true}; };
    ~RelayHost(){ stop(); }
    bool start(u16 localPort, const std::string& signalUrl, const std::string& room, std::string& err);
    void stop();
    bool active() const { return st_ && st_->run; }
private:
    std::shared_ptr<State> st_;
};

// Tunnel for a player. Opens a listening socket on 127.0.0.1 (random port); the game connects to
// it like to a normal server and the bytes travel through index.php to the hosting PC and back.
class RelayClient {
public:
    struct State { std::atomic<bool> run{true}; };
    ~RelayClient(){ stop(); }
    bool start(const std::string& signalUrl, const std::string& room, u16& outLocalPort, std::string& err);
    void stop();
private:
    std::shared_ptr<State> st_;
};
