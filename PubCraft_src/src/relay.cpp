#include "relay.hpp"
#include <thread>
#include <vector>
#include <unordered_map>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winhttp.lib")

namespace {

std::string enc(const std::string& s){
    static const char* hex="0123456789ABCDEF"; std::string o;
    for(unsigned char c: s){ if(isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~') o.push_back((char)c); else { o.push_back('%'); o.push_back(hex[c>>4]); o.push_back(hex[c&15]); } }
    return o;
}

// One keep-alive HTTPS connection to the relay.
class HttpConn {
public:
    ~HttpConn(){ close(); }
    bool open(const std::string& baseUrl){
        close();
        std::wstring w = toWide(baseUrl);
        URL_COMPONENTS uc{}; uc.dwStructSize=sizeof(uc);
        wchar_t host[256]{}; wchar_t path[2048]{};
        uc.lpszHostName=host; uc.dwHostNameLength=256;
        uc.lpszUrlPath=path; uc.dwUrlPathLength=2048;
        if(!WinHttpCrackUrl(w.c_str(), (DWORD)w.size(), 0, &uc)) return false;
        secure_ = (uc.nScheme == INTERNET_SCHEME_HTTPS);
        path_.assign(path, uc.dwUrlPathLength); if(path_.empty()) path_ = L"/";
        s_ = WinHttpOpen(L"PubCraft/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if(!s_) return false;
        WinHttpSetTimeouts(s_, 5000, 5000, 10000, 15000);
        std::wstring hn(host, uc.dwHostNameLength);
        c_ = WinHttpConnect(s_, hn.c_str(), uc.nPort, 0);
        return c_ != nullptr;
    }
    void close(){
        if(c_){ WinHttpCloseHandle(c_); c_=nullptr; }
        if(s_){ WinHttpCloseHandle(s_); s_=nullptr; }
    }
    bool request(const std::string& query, const std::string& body, std::string& resp, int& status){
        resp.clear(); status=0;
        if(!c_) return false;
        std::wstring full = path_ + L"?" + toWide(query);
        HINTERNET r = WinHttpOpenRequest(c_, L"POST", full.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure_?WINHTTP_FLAG_SECURE:0);
        if(!r) return false;
        bool ok = WinHttpSendRequest(r, L"Content-Type: application/octet-stream", (DWORD)-1L,
                                     body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(),
                                     (DWORD)body.size(), (DWORD)body.size(), 0)
                  && WinHttpReceiveResponse(r, NULL);
        if(ok){
            DWORD code=0, sz=sizeof(code);
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
            status = (int)code;
            for(;;){
                DWORD avail=0;
                if(!WinHttpQueryDataAvailable(r,&avail) || avail==0) break;
                std::string buf; buf.resize(avail);
                DWORD got=0;
                if(!WinHttpReadData(r, buf.data(), avail, &got) || got==0) break;
                resp.append(buf.data(), got);
            }
        }
        WinHttpCloseHandle(r);
        return ok;
    }
private:
    HINTERNET s_=nullptr, c_=nullptr; std::wstring path_; bool secure_=false;
};

struct Frame { unsigned cid=0; int len=0; std::string data; };

void appendFrame(std::string& o, unsigned cid, int len, const char* d){
    o += std::to_string(cid); o.push_back(' '); o += std::to_string(len); o.push_back('\n');
    if(len>0) o.append(d, (size_t)len);
}
std::vector<Frame> parseFrames(const std::string& s){
    std::vector<Frame> out; size_t pos=0;
    while(pos<s.size()){
        size_t nl = s.find('\n', pos); if(nl==std::string::npos) break;
        unsigned cid=0; int len=0;
        if(sscanf(s.substr(pos, nl-pos).c_str(), "%u %d", &cid, &len)!=2) break;
        pos = nl+1;
        Frame f; f.cid=cid; f.len=len;
        if(len>0){ if(pos+(size_t)len>s.size()) break; f.data = s.substr(pos,(size_t)len); pos += (size_t)len; }
        out.push_back(std::move(f));
    }
    return out;
}
std::string trim(std::string s){ while(!s.empty() && (s.back()=='\n'||s.back()=='\r'||s.back()==' ')) s.pop_back(); return s; }

void setNb(SOCKET s){ u_long m=1; ioctlsocket(s, FIONBIO, &m); BOOL nd=TRUE; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nd, sizeof(nd)); }

// send as much as the socket takes; false = socket is dead
bool flushOut(SOCKET s, std::string& out){
    while(!out.empty()){
        int n = send(s, out.data(), (int)std::min<size_t>(out.size(), 65536), 0);
        if(n>0){ out.erase(0,(size_t)n); continue; }
        return WSAGetLastError()==WSAEWOULDBLOCK;
    }
    return true;
}

SOCKET connectLocal(u16 port){
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(s==INVALID_SOCKET) return s;
    sockaddr_in a{}; a.sin_family=AF_INET; a.sin_port=htons(port); inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if(connect(s,(sockaddr*)&a,sizeof(a))!=0){ closesocket(s); return INVALID_SOCKET; }
    setNb(s);
    return s;
}

bool registerRoom(HttpConn& h, const std::string& room, std::string& tok, std::string& err){
    std::string resp; int st=0;
    if(!h.request("action=register&room="+enc(room), "", resp, st) || st!=200){ err="signal server unreachable"; return false; }
    resp = trim(resp);
    if(resp.rfind("OK|",0)!=0){ err = resp=="ERR|busy" ? "room code is used by someone else" : "signal: "+resp; return false; }
    tok = resp.substr(3);
    return true;
}

// ---------------------------------------------------------------- host side
void hostLoop(std::shared_ptr<RelayHost::State> S, std::string url, std::string room, std::string tok, u16 port){
    HttpConn h; h.open(url);
    struct Conn { SOCKET sock=INVALID_SOCKET; std::string out; };
    std::unordered_map<unsigned, Conn> conns;
    std::string pending, carry; bool havePending=false;
    unsigned seq=0; int fails=0;
    std::vector<char> buf(262144);

    auto closeAll = [&]{ for(auto& kv: conns) closesocket(kv.second.sock); conns.clear(); };

    while(S->run){
        if(!havePending){
            pending.swap(carry); carry.clear();
            for(auto it=conns.begin(); it!=conns.end();){
                Conn& c = it->second;
                bool dead = !flushOut(c.sock, c.out);
                if(!dead){
                    int r = recv(c.sock, buf.data(), (int)buf.size(), 0);
                    if(r>0) appendFrame(pending, it->first, r, buf.data());
                    else if(r==0) dead=true;
                    else if(WSAGetLastError()!=WSAEWOULDBLOCK) dead=true;
                }
                if(dead){ appendFrame(pending, it->first, -1, nullptr); closesocket(c.sock); it = conns.erase(it); }
                else ++it;
            }
            seq++; havePending=true;
        }
        std::string resp; int st=0;
        bool ok = h.request("action=host&room="+enc(room)+"&tok="+tok+"&seq="+std::to_string(seq), pending, resp, st) && st==200;
        if(ok && resp.rfind("ERR|",0)==0){
            std::string r = trim(resp);
            if(r=="ERR|auth" || r=="ERR|not_found"){        // room was lost on the server: open it again
                std::string e;
                closeAll();
                if(registerRoom(h, room, tok, e)){ havePending=false; carry.clear(); seq=0; Sleep(RELAY_POLL_MS); continue; }
            }
            ok = false;
        }
        if(!ok){
            fails++; h.close(); h.open(url);
            Sleep(fails<5 ? 300 : 1500);
            continue;                       // same pending data + same seq: the server de-duplicates
        }
        fails=0; havePending=false;
        size_t sent = pending.size();
        for(auto& f: parseFrames(resp)){
            if(f.len==-2){
                SOCKET s = connectLocal(port);
                if(s==INVALID_SOCKET) appendFrame(carry, f.cid, -1, nullptr);
                else { Conn c; c.sock=s; conns[f.cid]=std::move(c); }
            } else if(f.len==-1){
                auto it = conns.find(f.cid);
                if(it!=conns.end()){ closesocket(it->second.sock); conns.erase(it); }
            } else if(f.len>0){
                auto it = conns.find(f.cid);
                if(it!=conns.end()) it->second.out += f.data;
            }
        }
        for(auto& kv: conns) flushOut(kv.second.sock, kv.second.out);
        if(sent < 16384 && resp.size() < 16384) Sleep(RELAY_POLL_MS);
    }
    closeAll();
    std::string r; int st=0;
    h.request("action=unhost&room="+enc(room)+"&tok="+tok, "", r, st);   // no-op if the room was taken over meanwhile
}

// ---------------------------------------------------------------- client side
void clientLoop(std::shared_ptr<RelayClient::State> S, std::string url, std::string room, unsigned cid, std::string tok, SOCKET listenSock){
    HttpConn h; h.open(url);
    const std::string q = "&room="+enc(room)+"&cid="+std::to_string(cid)+"&tok="+tok;

    // wait until the game connects to the local port. The game side can be slow
    // here: joining through the relay first runs a blocking HTTPS round trip
    // (action=join), so give this up to ~60 seconds instead of 15.
    SOCKET local = INVALID_SOCKET;
    for(int i=0; i<600 && S->run && local==INVALID_SOCKET; i++){
        fd_set r; FD_ZERO(&r); FD_SET(listenSock,&r); timeval tv{0,100000};
        if(select(0,&r,nullptr,nullptr,&tv)>0) local = accept(listenSock, NULL, NULL);
    }
    closesocket(listenSock);

    if(local!=INVALID_SOCKET){
        setNb(local);
        std::string out, pending, resp; bool havePending=false; unsigned seq=0; int fails=0;
        std::vector<char> buf(262144);
        bool alive=true;
        while(S->run && alive){
            if(!flushOut(local, out)) break;
            if(!havePending){
                pending.clear();
                int r = recv(local, buf.data(), (int)buf.size(), 0);
                if(r>0) pending.assign(buf.data(), (size_t)r);
                else if(r==0) break;
                else if(WSAGetLastError()!=WSAEWOULDBLOCK) break;
                seq++; havePending=true;
            }
            int st=0;
            bool ok = h.request("action=client"+q+"&seq="+std::to_string(seq), pending, resp, st) && st==200;
            if(ok && resp.rfind("ERR|",0)==0) break;     // not_found / auth: the room is gone
            if(!ok){
                if(++fails>20) break;                    // about 30 seconds without a working connection
                h.close(); h.open(url); Sleep(1500); continue;
            }
            fails=0; havePending=false;
            size_t sent = pending.size();
            for(auto& f: parseFrames(resp)){
                if(f.len==-1){ alive=false; break; }
                if(f.len>0) out += f.data;
            }
            if(alive){
                flushOut(local, out);
                if(sent < 16384 && resp.size() < 16384) Sleep(RELAY_POLL_MS);
            }
        }
        // deliver what the host still sends us before closing (e.g. "Server stopped")
        flushOut(local, out);
        closesocket(local);
    }
    std::string r; int st=0;
    h.request("action=leave"+q, "", r, st);
}

} // namespace

// ---------------------------------------------------------------- public API
bool RelayHost::start(u16 localPort, const std::string& url, const std::string& room, std::string& err){
    stop();
    HttpConn h;
    if(!h.open(url)){ err="bad signal URL"; return false; }
    std::string tok;
    if(!registerRoom(h, room, tok, err)) return false;
    h.close();
    auto s = std::make_shared<State>(); st_ = s;
    std::thread(hostLoop, s, url, room, tok, localPort).detach();
    return true;
}
void RelayHost::stop(){
    if(st_){ st_->run = false; st_.reset(); }     // the thread closes its sockets and closes the room by itself
}

bool RelayClient::start(const std::string& url, const std::string& room, u16& outLocalPort, std::string& err){
    stop();
    HttpConn h;
    if(!h.open(url)){ err="bad signal URL"; return false; }
    std::string resp; int st=0;
    if(!h.request("action=join&room="+enc(room), "", resp, st) || st!=200){ err="signal server unreachable"; return false; }
    resp = trim(resp);
    if(resp.rfind("OK|",0)!=0){
        err = resp=="ERR|not_found" ? "Room not found" : resp=="ERR|host_offline" ? "Room host is offline" : resp=="ERR|full" ? "Room is full" : "Signal: "+resp;
        return false;
    }
    size_t bar = resp.find('|', 3); if(bar==std::string::npos){ err="bad answer from signal server"; return false; }
    unsigned cid = (unsigned)strtoul(resp.substr(3, bar-3).c_str(), nullptr, 10);
    std::string tok = resp.substr(bar+1);
    h.close();

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(ls==INVALID_SOCKET){ err="socket() failed"; return false; }
    sockaddr_in a{}; a.sin_family=AF_INET; a.sin_port=0; inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    int alen = sizeof(a);
    if(bind(ls,(sockaddr*)&a,sizeof(a))!=0 || listen(ls,1)!=0 || getsockname(ls,(sockaddr*)&a,&alen)!=0){
        closesocket(ls); err="local bind failed"; return false;
    }
    outLocalPort = ntohs(a.sin_port);
    auto s = std::make_shared<State>(); st_ = s;
    std::thread(clientLoop, s, url, room, cid, tok, ls).detach();
    return true;
}
void RelayClient::stop(){
    if(st_){ st_->run = false; st_.reset(); }
}
