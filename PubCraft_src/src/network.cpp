#include "network.hpp"
#include <iostream>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winhttp.lib")

static bool setNonBlocking(SOCKET s, bool nb){
    u_long mode = nb ? 1 : 0;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
}

static constexpr size_t CHUNK_BYTES = (size_t)CHUNK_SIZE*CHUNK_H*CHUNK_SIZE;

// Chest slots travel as "id,count,dmg;..." so no pipe/newline can appear.
static std::string encodeChestSlots(const std::array<ItemStack,9>& slots){
    std::string out;
    for(const auto& s : slots){
        if(!out.empty()) out.push_back(';');
        out += std::to_string(s.id) + "," + std::to_string((int)s.count) + "," + std::to_string(s.dmg);
    }
    return out;
}
static bool decodeChestSlots(const std::string& in, std::array<ItemStack,9>& out){
    out = {};
    size_t pos=0; int idx=0;
    while(pos<in.size() && idx<9){
        size_t semi=in.find(';',pos);
        std::string tok = in.substr(pos, semi==std::string::npos ? std::string::npos : semi-pos);
        size_t a=tok.find(','), b=(a==std::string::npos)?std::string::npos:tok.find(',',a+1);
        if(a!=std::string::npos && b!=std::string::npos){
            out[idx].id = (u16)strtoul(tok.substr(0,a).c_str(),nullptr,10);
            out[idx].count = (u8)clampi(atoi(tok.substr(a+1,b-a-1).c_str()),0,64);
            out[idx].dmg = (u16)strtoul(tok.substr(b+1).c_str(),nullptr,10);
        }
        idx++;
        if(semi==std::string::npos) break;
        pos=semi+1;
    }
    return idx==9;
}

// Run-length text encoding of a chunk: "len:value,len:value,..." (no '|' or newline, so it fits our line protocol).
static std::string rleEncode(const std::array<u8, CHUNK_SIZE*CHUNK_H*CHUNK_SIZE>& b){
    std::string o; o.reserve(4096);
    size_t i=0;
    while(i<b.size()){
        u8 v=b[i]; size_t j=i;
        while(j<b.size() && b[j]==v) j++;
        o += std::to_string(j-i); o.push_back(':'); o += std::to_string((int)v); o.push_back(',');
        i=j;
    }
    return o;
}
static bool rleDecode(const std::string& s, std::vector<u8>& out){
    out.clear(); out.reserve(CHUNK_BYTES);
    size_t pos=0;
    while(pos<s.size()){
        size_t colon=s.find(':',pos), comma=s.find(',',pos);
        if(colon==std::string::npos || comma==std::string::npos || colon>comma) return false;
        size_t len=(size_t)strtoul(s.substr(pos,colon-pos).c_str(),nullptr,10);
        int v=atoi(s.substr(colon+1,comma-colon-1).c_str());
        if(len==0 || out.size()+len>CHUNK_BYTES) return false;
        out.insert(out.end(), len, (u8)v);
        pos=comma+1;
    }
    return out.size()==CHUNK_BYTES;
}

bool Network::init(){
    if(wsaStarted) return true;
    WSADATA wsa{};
    if(WSAStartup(MAKEWORD(2,2), &wsa) != 0) { status="WSAStartup failed"; return false; }
    wsaStarted=true;
    return true;
}
void Network::shutdown(){
    disconnect();
    hostStop();
    if(wsaStarted){ WSACleanup(); wsaStarted=false; }
}

// ---------------- outgoing buffers ----------------
void Network::flushSock(SOCKET s){
    auto it = outbuf.find(s);
    if(it==outbuf.end()) return;
    std::string& b = it->second;
    while(!b.empty()){
        int n = send(s, b.data(), (int)std::min<size_t>(b.size(), 65536), 0);
        if(n>0){ b.erase(0,(size_t)n); continue; }
        if(WSAGetLastError()==WSAEWOULDBLOCK) return;   // try again next frame
        b.clear(); return;                               // dead socket: recv side will notice and clean up
    }
}
void Network::flushAll(){
    for(auto &kv: outbuf) if(!kv.second.empty()) flushSock(kv.first);
}
void Network::sendLine(SOCKET s, const std::string& line){
    if(s==INVALID_SOCKET) return;
    outbuf[s] += line; outbuf[s].push_back('\n');
    flushSock(s);
}
void Network::broadcast(const std::string& line, SOCKET except){
    for(auto &c: clients) if(c.joined && c.sock!=except) sendLine(c.sock, line);
}

// ---------------- hosting ----------------
bool Network::hostStart(u16 p){
    init();
    hostStop();
    listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(listenSock==INVALID_SOCKET){ status="socket() failed"; return false; }
    BOOL yes=TRUE; setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
    sockaddr_in addr{}; addr.sin_family=AF_INET; addr.sin_port=htons(p); addr.sin_addr.s_addr=INADDR_ANY;
    if(bind(listenSock,(sockaddr*)&addr,sizeof(addr))!=0){ status="bind() failed (port busy?)"; closesocket(listenSock); listenSock=INVALID_SOCKET; return false; }
    if(listen(listenSock, 8)!=0){ status="listen() failed"; closesocket(listenSock); listenSock=INVALID_SOCKET; return false; }
    setNonBlocking(listenSock,true);
    // fresh state for every (re)start
    clients.clear(); remotePlayers.clear(); nextClientId=2; heartbeatTimer=0; timeSyncTimer=0;
    mode = NetMode::Host; port=p; status="Server hosting on port " + std::to_string(p);
    logLine(status);
    return true;
}
void Network::hostStop(){
    bool wasHosting = (mode==NetMode::Host) || listenSock!=INVALID_SOCKET || !clients.empty();
    for(auto &c: clients){
        if(c.sock!=INVALID_SOCKET){
            sendLine(c.sock, "CHAT|* Server stopped");
            flushSock(c.sock);
            ::shutdown(c.sock, SD_BOTH);
            closesocket(c.sock);
            outbuf.erase(c.sock);
        }
    }
    clients.clear();
    if(listenSock!=INVALID_SOCKET){ closesocket(listenSock); listenSock=INVALID_SOCKET; }
    if(mode==NetMode::Host){ mode=NetMode::None; remotePlayers.clear(); }
    relayHost.stop();
    sigUrl.clear(); sigRoom.clear(); heartbeatTimer=0;
    if(wasHosting){ status="Server stopped. You can start it again."; logLine(status); }
}

bool Network::hostWithSignal(u16 p, const std::string& signalBaseUrl, const std::string& room){
    if(!hostStart(p)) return false;
    std::string err;
    // players reach this PC through the relay: the tunnel only makes outgoing HTTPS requests
    if(relayHost.start(p, signalBaseUrl, room, err)){
        status = "Server hosting on port " + std::to_string(p) + " | room: " + room;
    } else {
        // server still runs locally (LAN / same PC); just report the relay problem
        status += " | " + err;
    }
    return true;
}

// ---------------- client ----------------
bool Network::connectTo(const std::string& host, u16 p, const std::string& playerName){
    init(); disconnect();
    addrinfo hints{}; hints.ai_family=AF_UNSPEC; hints.ai_socktype=SOCK_STREAM; hints.ai_protocol=IPPROTO_TCP;
    addrinfo* res=nullptr; std::string portStr=std::to_string(p);
    if(getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res)!=0){ status="Resolve failed"; return false; }
    SOCKET s=INVALID_SOCKET;
    for(auto ptr=res; ptr; ptr=ptr->ai_next){
        SOCKET t = socket(ptr->ai_family, ptr->ai_socktype, ptr->ai_protocol);
        if(t==INVALID_SOCKET) continue;
        // non-blocking connect with a 5 second timeout, so an unreachable host never freezes the game
        setNonBlocking(t,true);
        bool ok=false;
        if(connect(t, ptr->ai_addr, (int)ptr->ai_addrlen)==0) ok=true;
        else if(WSAGetLastError()==WSAEWOULDBLOCK){
            fd_set w,e; FD_ZERO(&w); FD_ZERO(&e); FD_SET(t,&w); FD_SET(t,&e);
            timeval tv{5,0};
            if(select(0,nullptr,&w,&e,&tv)>0 && FD_ISSET(t,&w)){
                int err=0, len=sizeof(err);
                getsockopt(t,SOL_SOCKET,SO_ERROR,(char*)&err,&len);
                ok=(err==0);
            }
        }
        if(ok){ s=t; break; }
        closesocket(t);
    }
    freeaddrinfo(res);
    if(s==INVALID_SOCKET){ status="Connect failed (host unreachable or port closed)"; return false; }
    clientSock=s; clientBuf.clear();
    mode=NetMode::Client; connected=true; status="Connected to "+host+":"+portStr+" - waiting for the host...";
    sendLine(clientSock, "HELLO|" + playerName);
    return true;
}
bool Network::joinViaRelay(const std::string& signalBaseUrl, const std::string& room, const std::string& playerName){
    init(); disconnect();
    u16 lp=0; std::string err;
    // This runs on the game thread and performs blocking HTTPS round trips to the
    // signal server (action=join). Report what we are doing so the UI never looks frozen.
    status = "Contacting relay server (" + room + ")...";
    logLine(status);
    if(!relayClient.start(signalBaseUrl, room, lp, err)){ status = err; logLine("Relay join failed: "+err); return false; }
    keepRelay = true;
    bool ok = connectTo("127.0.0.1", lp, playerName);
    keepRelay = false;
    if(!ok){ relayClient.stop(); return false; }
    status = "Connected through relay, room " + room + " - waiting for the host...";
    logLine(status);
    return true;
}
void Network::disconnect(){
    if(!keepRelay) relayClient.stop();
    if(clientSock!=INVALID_SOCKET){ flushSock(clientSock); closesocket(clientSock); outbuf.erase(clientSock); clientSock=INVALID_SOCKET; }
    clientBuf.clear(); remotePlayers.clear(); connected=false;
    joinReady=false; worldAttached=false; joinChunkTotal=0; joinChunkGot=0;
    pendingChunks.clear(); pendingBlocks.clear();
    if(mode==NetMode::Client) mode=NetMode::None;
}

static std::vector<std::string> splitPipe(const std::string& s){
    std::vector<std::string> out; std::string cur;
    for(char c: s){ if(c=='|'){ out.push_back(cur); cur.clear(); } else cur.push_back(c); }
    out.push_back(cur); return out;
}

void Network::acceptClients(){
    if(listenSock==INVALID_SOCKET) return;
    while(true){
        SOCKET s = accept(listenSock, NULL, NULL);
        if(s==INVALID_SOCKET) break;
        setNonBlocking(s,true);
        BOOL nd=TRUE; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nd, sizeof(nd));
        ClientConn c; c.sock=s; c.id=nextClientId++; c.name="Player"+std::to_string(c.id);
        clients.push_back(c);
        logLine("Client connected id=" + std::to_string(c.id));
    }
}

void Network::sendChat(const std::string& msg){
    if(mode==NetMode::Host){
        chatLog.push_back(msg);
        broadcast("CHAT|" + msg);
    } else if(mode==NetMode::Client && clientSock!=INVALID_SOCKET){
        sendLine(clientSock, "CHAT|" + msg);
    }
}

void Network::sendBlockSet(int x,int y,int z,u8 id){
    std::string line = "BLOCK|" + std::to_string(x)+"|"+std::to_string(y)+"|"+std::to_string(z)+"|"+std::to_string((int)id);
    if(mode==NetMode::Host) broadcast(line);
    else if(mode==NetMode::Client && worldAttached) sendLine(clientSock, line);
}

void Network::sendChestRequest(int x,int y,int z){
    if(mode==NetMode::Client && clientSock!=INVALID_SOCKET)
        sendLine(clientSock, "CHESTGET|"+std::to_string(x)+"|"+std::to_string(y)+"|"+std::to_string(z));
}

void Network::sendChestSet(int x,int y,int z,const std::array<ItemStack,9>& slots){
    if(mode==NetMode::Client && clientSock!=INVALID_SOCKET)
        sendLine(clientSock, "CHESTSET|"+std::to_string(x)+"|"+std::to_string(y)+"|"+std::to_string(z)+"|"+encodeChestSlots(slots));
}

void Network::broadcastStateHost(const World& world){
    broadcast("TIME|" + std::to_string(world.timeOfDay) + "|" + std::to_string(world.weatherRain));
}

void Network::handleLineHost(ClientConn& c, const std::string& line, World& world, Player& local){
    auto p = splitPipe(line);
    if(p.empty()) return;
    if(p[0]=="HELLO" && p.size()>=2){
        if(c.joined) return;
        std::string nm = p[1]; if(nm.empty()) nm = "Player"+std::to_string(c.id);
        if(nm.size()>16) nm.resize(16);
        c.name = nm;
        // 1) tell the client the seed and how many changed chunks follow
        std::vector<const Chunk*> mod;
        for(auto &kv: world.chunks){
            const Chunk& ch = kv.second;
            if(ch.generated && ch.modified && ch.dim==Dimension::Overworld) mod.push_back(&ch);
        }
        sendLine(c.sock, "WELCOME|" + std::to_string(c.id) + "|" + std::to_string(world.seed) + "|" + std::to_string(world.timeOfDay)
                         + "|" + std::to_string(world.weatherRain) + "|" + std::to_string(mod.size()) + "|" + world.name);
        // 2) every chunk that differs from freshly generated terrain (edits, builds)
        for(auto *ch: mod) sendLine(c.sock, "CHUNK|" + std::to_string(ch->cx) + "|" + std::to_string(ch->cz) + "|" + rleEncode(ch->blocks));
        // 3) everything is queued; changes made from now on follow in order
        sendLine(c.sock, "READY");
        c.joined = true;
        // let the newcomer see the host and anyone already online
        sendLine(c.sock, "PLAYER|1|" + local.name + "|" + std::to_string(local.pos.x)+"|"+std::to_string(local.pos.y)+"|"+std::to_string(local.pos.z)+"|0|0|0");
        for(auto &o: clients) if(o.joined && o.sock!=c.sock)
            sendLine(c.sock, "PLAYER|" + std::to_string(o.id) + "|" + o.name + "|" + std::to_string(o.pos.x)+"|"+std::to_string(o.pos.y)+"|"+std::to_string(o.pos.z)+"|"+std::to_string(o.yaw)+"|"+std::to_string(o.pitch)+"|"+std::to_string((int)o.dim));
        std::string msg = "* " + c.name + " joined the game";
        chatLog.push_back(msg);
        broadcast("CHAT|" + msg, c.sock);
        return;
    }
    if(!c.joined) return;
    if(p[0]=="CHAT" && line.size()>5){
        std::string msg = line.substr(5);
        if(msg.size()>200) msg.resize(200);
        // Guests never get to run commands on the host.  /sethome is handled
        // locally by each client, so it never needs to travel over the wire.
        if(!msg.empty() && msg[0]=='/'){
            sendLine(c.sock, "CHAT|Only the server admin can use commands.");
            return;
        }
        chatLog.push_back(msg);
        broadcast("CHAT|" + msg);
    }
    else if(p[0]=="POS" && p.size()>=7){
        c.pos.x=(float)atof(p[1].c_str()); c.pos.y=(float)atof(p[2].c_str()); c.pos.z=(float)atof(p[3].c_str());
        c.yaw=(float)atof(p[4].c_str()); c.pitch=(float)atof(p[5].c_str()); c.dim=(Dimension)atoi(p[6].c_str());
        // host keeps its own list of remote players (for drawing)
        NetPlayer* np=nullptr; for(auto &r: remotePlayers) if(r.id==c.id){ np=&r; break; }
        if(!np){ remotePlayers.push_back({}); np=&remotePlayers.back(); np->id=c.id; }
        np->name=c.name; np->pos=c.pos; np->yaw=c.yaw; np->pitch=c.pitch; np->dim=c.dim;
        // relay to others
        std::string relay = "PLAYER|"+std::to_string(c.id)+"|"+c.name+"|"+p[1]+"|"+p[2]+"|"+p[3]+"|"+p[4]+"|"+p[5]+"|"+p[6];
        broadcast(relay, c.sock);
    }
    else if(p[0]=="BLOCK" && p.size()>=5){
        int x=atoi(p[1].c_str()), y=atoi(p[2].c_str()), z=atoi(p[3].c_str()); u8 id=(u8)atoi(p[4].c_str());
        world.set(x,y,z,id);
        broadcast(line, c.sock);
    }
    else if(p[0]=="CHESTGET" && p.size()>=4){
        int x=atoi(p[1].c_str()), y=atoi(p[2].c_str()), z=atoi(p[3].c_str());
        const auto& slots = world.chestSlots(x,y,z);
        sendLine(c.sock, "CHEST|"+std::to_string(x)+"|"+std::to_string(y)+"|"+std::to_string(z)+"|"+encodeChestSlots(slots));
    }
    else if(p[0]=="CHESTSET" && p.size()>=5){
        int x=atoi(p[1].c_str()), y=atoi(p[2].c_str()), z=atoi(p[3].c_str());
        std::array<ItemStack,9> slots;
        if(decodeChestSlots(p[4],slots)) world.chestSlots(x,y,z) = slots;
    }
}

void Network::attachWorld(World& world){
    // downloaded chunks replace the locally generated ones
    for(auto &pc : pendingChunks){
        Chunk& ch = world.ensureChunk(pc.cx, pc.cz);
        if(pc.blocks.size()==CHUNK_BYTES) std::copy(pc.blocks.begin(), pc.blocks.end(), ch.blocks.begin());
        ch.generated = true; ch.dirty = true; ch.modified = true;
        if(Chunk* n=world.getChunk(pc.cx-1,pc.cz)) n->dirty=true;
        if(Chunk* n=world.getChunk(pc.cx+1,pc.cz)) n->dirty=true;
        if(Chunk* n=world.getChunk(pc.cx,pc.cz-1)) n->dirty=true;
        if(Chunk* n=world.getChunk(pc.cx,pc.cz+1)) n->dirty=true;
    }
    pendingChunks.clear();
    for(auto &b : pendingBlocks) world.set(b[0],b[1],b[2],(u8)b[3]);
    pendingBlocks.clear();
    world.timeOfDay = joinTime; world.weatherRain = joinRain; world.weatherTarget = joinRain;
    worldAttached = true;
}

void Network::handleLineClient(const std::string& line, World& world, Player& /*local*/){
    auto p = splitPipe(line); if(p.empty()) return;
    if(p[0]=="WELCOME" && p.size()>=7){
        joinSeed = (u32)strtoul(p[2].c_str(),nullptr,10);
        joinTime = (float)atof(p[3].c_str()); joinRain = (float)atof(p[4].c_str());
        joinChunkTotal = atoi(p[5].c_str()); joinChunkGot = 0;
        joinWorldName = p[6]; for(size_t i=7;i<p.size();i++) joinWorldName += "|" + p[i];
        pendingChunks.clear(); pendingBlocks.clear();
        status = "Downloading world 0/" + std::to_string(joinChunkTotal);
    }
    else if(p[0]=="CHUNK" && p.size()>=4){
        PendingChunk pc; pc.cx=atoi(p[1].c_str()); pc.cz=atoi(p[2].c_str());
        if(rleDecode(p[3], pc.blocks)) pendingChunks.push_back(std::move(pc));
        joinChunkGot++;
        status = "Downloading world " + std::to_string(joinChunkGot) + "/" + std::to_string(joinChunkTotal);
    }
    else if(p[0]=="READY"){ joinReady = true; status = "World downloaded - joining..."; }
    else if(p[0]=="CHAT" && line.size()>5){ chatLog.push_back(line.substr(5)); }
    else if(p[0]=="BLOCK" && p.size()>=5){
        int x=atoi(p[1].c_str()), y=atoi(p[2].c_str()), z=atoi(p[3].c_str()), id=atoi(p[4].c_str());
        if(worldAttached) world.set(x,y,z,(u8)id);
        else pendingBlocks.push_back({x,y,z,id});
    }
    else if(p[0]=="TIME" && p.size()>=3){
        if(worldAttached){ world.timeOfDay=(float)atof(p[1].c_str()); world.weatherTarget=(float)atof(p[2].c_str()); }
        else { joinTime=(float)atof(p[1].c_str()); joinRain=(float)atof(p[2].c_str()); }
    }
    else if(p[0]=="PLAYER" && p.size()>=9){
        u32 id=(u32)strtoul(p[1].c_str(),nullptr,10);
        NetPlayer* np=nullptr; for(auto &r: remotePlayers) if(r.id==id){np=&r;break;}
        if(!np){ remotePlayers.push_back({}); np=&remotePlayers.back(); np->id=id; }
        np->name=p[2]; np->pos.x=(float)atof(p[3].c_str()); np->pos.y=(float)atof(p[4].c_str()); np->pos.z=(float)atof(p[5].c_str());
        np->yaw=(float)atof(p[6].c_str()); np->pitch=(float)atof(p[7].c_str()); np->dim=(Dimension)atoi(p[8].c_str());
    }
    else if(p[0]=="LEAVE" && p.size()>=2){
        u32 id=(u32)strtoul(p[1].c_str(),nullptr,10);
        remotePlayers.erase(std::remove_if(remotePlayers.begin(), remotePlayers.end(), [&](const NetPlayer& r){ return r.id==id; }), remotePlayers.end());
    }
}

void Network::pollHost(World& world, Player& local, float dt){
    acceptClients();
    for(size_t i=0;i<clients.size();){
        auto &c = clients[i];
        char buf[16384];
        bool dead=false;
        while(true){
            int r = recv(c.sock, buf, sizeof(buf), 0);
            if(r>0){ c.buf.append(buf, buf+r); }
            else if(r==0){ dead=true; break; }
            else { int e=WSAGetLastError(); if(e==WSAEWOULDBLOCK) break; dead=true; break; }
        }
        size_t pos;
        while((pos=c.buf.find('\n'))!=std::string::npos){
            std::string line = c.buf.substr(0,pos);
            if(!line.empty() && line.back()=='\r') line.pop_back();
            c.buf.erase(0,pos+1);
            handleLineHost(c,line,world,local);
        }
        if(dead){
            if(c.joined){
                std::string msg = "* "+c.name+" left the game";
                chatLog.push_back(msg);
                broadcast("CHAT|"+msg, c.sock);
                broadcast("LEAVE|"+std::to_string(c.id), c.sock);
            }
            u32 id=c.id;
            remotePlayers.erase(std::remove_if(remotePlayers.begin(), remotePlayers.end(), [&](const NetPlayer& r){ return r.id==id; }), remotePlayers.end());
            closesocket(c.sock); outbuf.erase(c.sock);
            clients.erase(clients.begin()+i); continue;
        }
        i++;
    }
    // broadcast host player pos to clients
    static float accum=0; accum+=0.05f;
    if(accum>0.05f){ accum=0;
        std::string me = "PLAYER|1|"+local.name+"|"+std::to_string(local.pos.x)+"|"+std::to_string(local.pos.y)+"|"+std::to_string(local.pos.z)+"|"+std::to_string(local.yaw)+"|"+std::to_string(local.pitch)+"|"+std::to_string((int)local.dimension);
        broadcast(me);
    }
    // keep day/night and weather in sync
    timeSyncTimer += dt;
    if(timeSyncTimer >= 5.0f){ timeSyncTimer = 0; broadcastStateHost(world); }
}

void Network::pollClient(World& world, Player& local){
    if(clientSock==INVALID_SOCKET) return;
    char buf[16384];
    while(true){
        int r = recv(clientSock, buf, sizeof(buf), 0);
        if(r>0){ clientBuf.append(buf,buf+r); }
        else if(r==0){ status="Disconnected"; disconnect(); return; }
        else { int e=WSAGetLastError(); if(e==WSAEWOULDBLOCK) break; status="Connection lost"; disconnect(); return; }
    }
    size_t pos;
    while((pos=clientBuf.find('\n'))!=std::string::npos){
        std::string line = clientBuf.substr(0,pos);
        if(!line.empty() && line.back()=='\r') line.pop_back();
        clientBuf.erase(0,pos+1);
        handleLineClient(line,world,local);
    }
    static float accum=0; accum+=0.05f;
    if(accum>0.05f && connected && worldAttached){ accum=0;
        sendLine(clientSock, "POS|"+std::to_string(local.pos.x)+"|"+std::to_string(local.pos.y)+"|"+std::to_string(local.pos.z)+"|"+std::to_string(local.yaw)+"|"+std::to_string(local.pitch)+"|"+std::to_string((int)local.dimension));
    }
}

void Network::update(World& world, Player& local, float dt){
    if(mode==NetMode::Host && !sigUrl.empty()){
        heartbeatTimer += dt;
        if(heartbeatTimer >= 30.0f){
            heartbeatTimer = 0;
            std::string err;
            if(!signalHeartbeat(sigUrl, sigRoom, err)){
                // room may have expired on the signal server - register it again
                signalRegister(sigUrl, sigRoom, std::to_string(port), err);
            }
        }
    }
    if(mode==NetMode::Host) pollHost(world,local,dt);
    else if(mode==NetMode::Client) pollClient(world,local);
    flushAll();
}

// -------- Signaling (WinHTTP GET) --------
std::string Network::httpGet(const std::string& url, int& outStatus){
    outStatus=0;
    std::wstring wurl = toWide(url);
    URL_COMPONENTS uc{}; uc.dwStructSize=sizeof(uc);
    wchar_t host[256]{}; wchar_t path[2048]{};
    uc.lpszHostName=host; uc.dwHostNameLength=256;
    uc.lpszUrlPath=path; uc.dwUrlPathLength=2048;
    if(!WinHttpCrackUrl(wurl.c_str(), (DWORD)wurl.size(), 0, &uc)) return "";
    std::wstring hostName(host, uc.dwHostNameLength);
    std::wstring urlPath(path, uc.dwUrlPathLength);
    bool secure = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    HINTERNET hSession = WinHttpOpen(L"PubCraft/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if(!hSession) return "";
    WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 3000);
    HINTERNET hConnect = WinHttpConnect(hSession, hostName.c_str(), uc.nPort, 0);
    if(!hConnect){ WinHttpCloseHandle(hSession); return ""; }
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", urlPath.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure?WINHTTP_FLAG_SECURE:0);
    if(!hRequest){ WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return ""; }
    std::string result;
    if(WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(hRequest, NULL)){
        DWORD status=0, sz=sizeof(status);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        outStatus=(int)status;
        DWORD avail=0;
        do{
            avail=0; if(!WinHttpQueryDataAvailable(hRequest,&avail) || avail==0) break;
            std::string buf; buf.resize(avail);
            DWORD read=0; if(WinHttpReadData(hRequest, buf.data(), avail, &read)) result.append(buf.data(), read);
        }while(avail>0);
    }
    WinHttpCloseHandle(hRequest); WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession);
    return result;
}

static std::string urlEnc(const std::string& s){
    static const char* hex="0123456789ABCDEF"; std::string o;
    for(unsigned char c: s){ if(isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~') o.push_back(c); else { o.push_back('%'); o.push_back(hex[c>>4]); o.push_back(hex[c&15]); } }
    return o;
}

// Local (LAN) IPv4 address of this PC; no packet is actually sent.
static std::string localIPv4(){
    std::string out;
    SOCKET u = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if(u==INVALID_SOCKET) return out;
    sockaddr_in to{}; to.sin_family=AF_INET; to.sin_port=htons(53); inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);
    if(connect(u,(sockaddr*)&to,sizeof(to))==0){
        sockaddr_in me{}; int len=sizeof(me);
        if(getsockname(u,(sockaddr*)&me,&len)==0){ char buf[64]{}; inet_ntop(AF_INET,&me.sin_addr,buf,sizeof(buf)); out=buf; }
    }
    closesocket(u);
    return out;
}

bool Network::signalRegister(const std::string& signalBaseUrl, const std::string& room, const std::string& hostPort, std::string& outError){
    int st=0;
    std::string url = signalBaseUrl + "?action=register&room=" + urlEnc(room) + "&port=" + urlEnc(hostPort) + "&lan=" + urlEnc(localIPv4());
    std::string resp = httpGet(url, st);
    if(st==200 && resp.find("OK")!=std::string::npos){ status="Registered room on signal server"; return true; }
    outError = "Signal register failed ("+std::to_string(st)+"): "+resp; return false;
}
bool Network::signalLookup(const std::string& signalBaseUrl, const std::string& room, std::string& outHost, std::string& outPort, std::string& outError){
    int st=0;
    std::string url = signalBaseUrl + "?action=lookup&room=" + urlEnc(room);
    std::string resp = httpGet(url, st);
    if(st!=200){ outError="Signal lookup failed: "+std::to_string(st); return false; }
    // expected: OK|ip|port
    auto p = splitPipe(resp);
    if(p.size()>=3 && p[0].find("OK")!=std::string::npos){ outHost=p[1]; outPort=p[2]; while(!outPort.empty()&&(outPort.back()=='\n'||outPort.back()=='\r'||outPort.back()==' ')) outPort.pop_back(); return true; }
    outError = "Room not found: " + resp; return false;
}
bool Network::signalHeartbeat(const std::string& signalBaseUrl, const std::string& room, std::string& outError){
    int st=0;
    std::string url = signalBaseUrl + "?action=heartbeat&room=" + urlEnc(room);
    std::string resp = httpGet(url, st);
    if(st==200) return true;
    outError=resp;
    return false;
}
