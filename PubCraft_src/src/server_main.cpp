#include "common.hpp"
#include "world.hpp"
#include "mob.hpp"
#include "network.hpp"
#include "save.hpp"
#include <atomic>
#include <thread>
#include <iostream>

// Commands: typed in the console ("stop", "restart", "save") or Ctrl+C.
static std::atomic<bool> g_quit{false};
static std::atomic<bool> g_restart{false};
static std::atomic<bool> g_saveNow{false};

static BOOL WINAPI onCtrl(DWORD){ g_quit = true; return TRUE; }

static void consoleThread(){
    std::string line;
    while(!g_quit && std::getline(std::cin, line)){
        while(!line.empty() && (line.back()=='\r' || line.back()==' ')) line.pop_back();
        if(line=="stop" || line=="exit" || line=="quit") g_quit = true;
        else if(line=="restart") g_restart = true;
        else if(line=="save") g_saveNow = true;
        else if(!line.empty()) printf("Commands: stop | restart | save\n");
    }
}

// Runs one server session. Returns true if it should be started again.
static bool runServer(u16 port, const std::string& worldName, const std::string& room, const std::string& signalUrl){
    Network net; net.init();
    // with a room code the server is reachable through the relay (no public IP / port forwarding needed)
    if(!(room.empty() ? net.hostStart(port) : net.hostWithSignal(port, signalUrl, room))){
        printf("Failed to start server: %s\n", net.status.c_str());
        net.shutdown();
        return false;
    }
    const std::string saveDir = "saves/" + worldName;
    World world; world.name = worldName; world.dim = Dimension::Overworld;
    Player dummy; dummy.name = "Server";
    // Reuse the saved world on every start, so stopping and starting again keeps the same map.
    if(SaveSystem::loadWorld(world, dummy, saveDir)){
        world.rediscoverVillages();
        printf("Loaded existing world '%s' (seed %u)\n", worldName.c_str(), world.seed);
    } else {
        world.seed = (u32)time(NULL);
        printf("Created new world '%s' (seed %u)\n", worldName.c_str(), world.seed);
    }
    world.generateAround(0,0,8);
    dummy.pos = {0.5f,(float)world.heightAt(0,0)+2,0.5f};
    MobSystem mobs;
    printf("PubCraftServer running on port %u. Type: stop | restart | save (or Ctrl+C)\n", port);
    if(!room.empty()) printf("Relay: %s\n", net.status.c_str());
    printf("Put server plugins into ./plugins (stub loader).\n");

    auto last = std::chrono::high_resolution_clock::now();
    float saveTimer = 60.0f, spawnTimer = 1.0f;
    while(!g_quit && !g_restart){
        auto now = std::chrono::high_resolution_clock::now();
        float dt = std::chrono::duration<float>(now-last).count(); if(dt>0.1f) dt=0.1f; last=now;
        world.tick(dt);
        mobs.update(world, dummy, dt);
        spawnTimer -= dt; if(spawnTimer<=0){ spawnTimer=5.0f; mobs.spawnNatural(world, dummy); mobs.spawnVillagers(world, dummy); }
        net.update(world, dummy, dt);
        saveTimer -= dt;
        if(saveTimer<=0 || g_saveNow){
            saveTimer=60.0f; g_saveNow=false;
            SaveSystem::saveWorld(world, dummy, saveDir); printf("Saved world.\n");
        }
        Sleep(10);
    }
    bool again = g_restart && !g_quit;
    g_restart = false;
    printf("Stopping server...\n");
    SaveSystem::saveWorld(world, dummy, saveDir); printf("Saved world.\n");
    net.hostStop();   // closes the port, so the next start can bind it again
    net.shutdown();
    return again;
}

int main(int argc, char** argv){
    fs::create_directories("plugins");
    fs::create_directories("saves");
    u16 port = 7777;
    std::string worldName = "ServerWorld";
    if(argc>1) port = (u16)atoi(argv[1]);
    if(argc>2) worldName = argv[2];
    std::string room, signalUrl = "https://pubcraft.gt.tc/index.php";
    if(argc>3) room = argv[3];
    if(argc>4) signalUrl = argv[4];

    SetConsoleCtrlHandler(onCtrl, TRUE);
    std::thread(consoleThread).detach();

    while(runServer(port, worldName, room, signalUrl)){
        printf("Restarting...\n");
        Sleep(500);
    }
    printf("Server stopped.\n");
    return 0;
}
