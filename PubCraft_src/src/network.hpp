#pragma once
#include "common.hpp"
#include "world.hpp"
#include "player.hpp"
#include "relay.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
#include <unordered_map>

enum class NetMode { None, Host, Client };

struct NetPlayer {
    u32 id=0;
    std::string name;
    Vec3 pos; float yaw=0,pitch=0;
    Dimension dim=Dimension::Overworld;
};

struct NetMessage {
    std::string type;
    std::string data;
};

class Network {
public:
    bool init();
    void shutdown();
    // hosting
    bool hostStart(u16 port);
    void hostStop();
    int playerCount() const { return (int)clients.size(); }
    bool isHosting() const { return mode==NetMode::Host && listenSock!=INVALID_SOCKET; }
    // start hosting and (re)register the room on the signal server; can be called again after hostStop()
    bool hostWithSignal(u16 port, const std::string& signalBaseUrl, const std::string& room);
    // join a room through the relay (no public IP needed on either side): the player and the hosting PC
    // both only connect OUT to the signal/relay server (index.php)
    bool joinViaRelay(const std::string& signalBaseUrl, const std::string& room, const std::string& playerName);
    // client
    bool connectTo(const std::string& host, u16 port, const std::string& playerName);
    void disconnect();
    void update(World& world, Player& local, float dt);

    // signaling (HTTP)
    bool signalRegister(const std::string& signalBaseUrl, const std::string& room, const std::string& hostPort, std::string& outError);
    bool signalLookup(const std::string& signalBaseUrl, const std::string& room, std::string& outHost, std::string& outPort, std::string& outError);
    bool signalHeartbeat(const std::string& signalBaseUrl, const std::string& room, std::string& outError);

    // simple messaging
    void sendChat(const std::string& msg);
    void sendBlockSet(int x,int y,int z,u8 id);
    void sendChestRequest(int x,int y,int z);
    void sendChestSet(int x,int y,int z,const std::array<ItemStack,9>& slots);
    void broadcastStateHost(const World& world);

    // Chest contents received from the host; UI consumes these on the next frame.
    struct ChestUpdate { int x=0,y=0,z=0; std::array<ItemStack,9> slots{}; };
    std::vector<ChestUpdate> chestUpdates;

    // ---- joining someone else's server ----
    // The host sends seed + every changed chunk; the client regenerates the rest from the seed.
    // joinReady becomes true once everything has arrived; the game then builds the world and calls attachWorld().
    bool joinReady = false;
    u32 joinSeed = 0;
    float joinTime = 0.25f, joinRain = 0.0f;
    std::string joinWorldName;
    int joinChunkTotal = 0, joinChunkGot = 0;
    bool worldAttached = false;
    void attachWorld(World& world); // apply the downloaded chunks/edits and start applying live changes

    NetMode mode = NetMode::None;
    u16 port = 7777;
    std::string status;
    std::vector<std::string> chatLog;   // new chat lines; the game drains this every frame
    std::vector<NetPlayer> remotePlayers;
    bool connected=false;

private:
    bool wsaStarted=false;
    SOCKET listenSock = INVALID_SOCKET;
    struct ClientConn { SOCKET sock=INVALID_SOCKET; std::string name; Vec3 pos; float yaw=0,pitch=0; Dimension dim=Dimension::Overworld; std::string buf; u32 id=0; bool joined=false; };
    std::vector<ClientConn> clients;
    SOCKET clientSock = INVALID_SOCKET;
    std::string clientBuf;
    u32 nextClientId=2;
    float heartbeatTimer=0;
    float timeSyncTimer=0;
    std::string sigUrl, sigRoom;
    RelayHost relayHost;
    RelayClient relayClient;
    bool keepRelay=false;

    struct PendingChunk { int cx=0, cz=0; std::vector<u8> blocks; };
    std::vector<PendingChunk> pendingChunks;
    std::vector<std::array<int,4>> pendingBlocks;

    // Every outgoing line goes through a per-socket buffer, so a full send buffer never truncates a message.
    std::unordered_map<SOCKET, std::string> outbuf;
    void flushSock(SOCKET s);
    void flushAll();
    void broadcast(const std::string& line, SOCKET except=INVALID_SOCKET);

    void acceptClients();
    void pollHost(World& world, Player& local, float dt);
    void pollClient(World& world, Player& local);
    void sendLine(SOCKET s, const std::string& line);
    void handleLineHost(ClientConn& c, const std::string& line, World& world, Player& local);
    void handleLineClient(const std::string& line, World& world, Player& local);
    std::string httpGet(const std::string& url, int& outStatus);
};
