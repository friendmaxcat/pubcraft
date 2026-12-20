#include "common.hpp"
#include "platform.hpp"
#include "gl_renderer.hpp"
#include "world.hpp"
#include "player.hpp"
#include "mob.hpp"
#include "mob_model.hpp"
#include "network.hpp"
#include "save.hpp"
#include "ui.hpp"
#include "audio.hpp"
#include <ctime>
#include <cstring>
#include <cstdlib>

// (reserved for future use)

static void ensureDirs(){
    fs::create_directories("saves");
    fs::create_directories("mods");
    fs::create_directories("plugins");
    fs::create_directories("logs");
}

static void loadModsList(std::vector<std::string>& mods){
    mods.clear();
    try{
        for(auto &e: fs::directory_iterator("mods")){
            if(e.is_regular_file()){
                auto ext = e.path().extension().string();
                std::transform(ext.begin(),ext.end(),ext.begin(),::tolower);
                if(ext==".txt" || ext==".cfg" || ext==".json" || ext==".lua" || ext==".dll") mods.push_back(e.path().filename().string());
            }
        }
    }catch(...){}
}

// New worlds start with an empty inventory: everything must be gathered.
static u16 dropForBlock(u8 id){
    if(id==B_GRASS) return (u16)B_DIRT;
    if(id==B_STONE) return (u16)B_COBBLE;
    if(id==B_ANDESITE || id==B_GRANITE || id==B_DIORITE) return (u16)B_COBBLE;
    if(id==B_COAL_ORE) return (u16)I_COAL;
    if(id==B_DIAMOND_ORE) return (u16)I_DIAMOND;
    if(id==B_EMERALD_ORE) return (u16)I_EMERALD;
    if(id==B_IRON_ORE) return (u16)I_IRON_INGOT;
    if(id==B_COPPER_ORE) return (u16)I_COPPER_INGOT;
    if(id==B_GOLD_ORE) return (u16)I_GOLD_INGOT;
    if(id==B_QUARTZ_ORE) return (u16)I_QUARTZ;
    if(id==B_GLOWSTONE) return (u16)I_GLOWSTONE_DUST;
    if(id==B_OAK_LEAVES || id==B_SPRUCE_LEAVES || id==B_BIRCH_LEAVES || id==B_ACACIA_LEAVES)
        return (u16)I_APPLE;
    return (u16)id;
}

struct DroppedItem {
    Vec3 pos, vel;
    u16 id=I_NONE;
    u8 count=0;
    float age=0;
    Dimension dim=Dimension::Overworld;
    bool dead=false;
};

static void dropItem(std::vector<DroppedItem>& drops, Dimension dim, const Vec3& pos, u16 id, u8 count=1){
    if(id==I_NONE || count<=0) return;
    drops.push_back({pos,{0,1.8f,0},id,count,0,dim,false});
}

static u16 dropForMob(MobType t){
    if(t==MobType::Enderman) return I_ENDER_PEARL;
    if(t==MobType::Blaze) return I_BLAZE_ROD;
    if(t==MobType::Zombie) return I_IRON_INGOT;
    if(t==MobType::Skeleton) return I_BUCKET;
    if(t==MobType::Cow) return I_RAW_MEAT;
    if(t==MobType::Pig) return I_PORKCHOP;
    if(t==MobType::Sheep) return I_MUTTON;
    return I_NONE;
}

static u8 dropCountForMob(MobType t){
    if(t==MobType::Cow) return 2;
    if(t==MobType::Pig || t==MobType::Sheep || t==MobType::Enderman)
        return (u8)(1 + rand()%2);
    return 1;
}

// Ray vs AABB, used so melee hits real 3D mobs instead of only working when
// no block happens to be in front of the crosshair.
static float rayAabbDist(const Vec3& o, const Vec3& d, const AABB& box, float maxDist){
    float tMin=0.0f, tMax=maxDist;
    const float org[3]={o.x,o.y,o.z};
    const float dir[3]={d.x,d.y,d.z};
    const float lo[3]={box.minx,box.miny,box.minz};
    const float hi[3]={box.maxx,box.maxy,box.maxz};
    for(int i=0;i<3;i++){
        if(fabsf(dir[i])<0.00001f){
            if(org[i]<lo[i] || org[i]>hi[i]) return -1.0f;
            continue;
        }
        float inv=1.0f/dir[i];
        float t1=(lo[i]-org[i])*inv, t2=(hi[i]-org[i])*inv;
        if(t1>t2) std::swap(t1,t2);
        tMin=std::max(tMin,t1);
        tMax=std::min(tMax,t2);
        if(tMin>tMax) return -1.0f;
    }
    return tMin;
}

static AABB mobHitbox(const Mob& m){
    if(m.type==MobType::Cow || m.type==MobType::Pig || m.type==MobType::Sheep)
        return {m.pos.x-0.45f, m.pos.y, m.pos.z-0.65f, m.pos.x+0.45f, m.pos.y+1.1f, m.pos.z+0.65f};
    return {m.pos.x-0.35f, m.pos.y, m.pos.z-0.35f, m.pos.x+0.35f, m.pos.y+1.9f, m.pos.z+0.35f};
}

static void updateDrops(World& world, Player& player, std::vector<DroppedItem>& drops, float dt){
    for(auto& d : drops){
        if(d.dim!=player.dimension) continue;
        d.age += dt;
        d.vel.y -= 20.0f*dt;
        if(d.vel.y<-30) d.vel.y=-30;
        int steps=std::max(1,(int)ceilf(std::max(fabsf(d.vel.x),std::max(fabsf(d.vel.y),fabsf(d.vel.z)))*dt/0.3f));
        for(int s=0;s<steps;s++){
            float step=dt/(float)steps;
            float nx=d.pos.x+d.vel.x*step;
            if(!world.isSolid((int)floorf(nx),(int)floorf(d.pos.y),(int)floorf(d.pos.z))) d.pos.x=nx; else d.vel.x=0;
            float nz=d.pos.z+d.vel.z*step;
            if(!world.isSolid((int)floorf(d.pos.x),(int)floorf(d.pos.y),(int)floorf(nz))) d.pos.z=nz; else d.vel.z=0;
            float ny=d.pos.y+d.vel.y*step;
            int by=(int)floorf(ny);
            if(world.isSolid((int)floorf(d.pos.x),by,(int)floorf(d.pos.z)) && d.vel.y<0){
                d.pos.y=(float)(by+1); d.vel.y=0;
            } else d.pos.y=ny;
        }
        if(d.pos.y<-10){ d.dead=true; continue; }
        float dx=d.pos.x-player.pos.x, dy=d.pos.y-player.pos.y, dz=d.pos.z-player.pos.z;
        if(dx*dx+dy*dy+dz*dz < 2.4f && player.inv.add({d.id,d.count,0})) d.dead=true;
    }
    drops.erase(std::remove_if(drops.begin(),drops.end(),[](const DroppedItem& d){return d.dead;}),drops.end());
}

// Lava + water makes obsidian, exactly like the player expects.
static bool coolLavaAt(World& world, Network& net, int x,int y,int z){
    if(world.get(x,y,z)!=B_LAVA) return false;
    static const int off[6][3]={{1,0,0},{-1,0,0},{0,0,1},{0,0,-1},{0,1,0},{0,-1,0}};
    bool wet=false;
    for(auto& o:off) if(world.get(x+o[0],y+o[1],z+o[2])==B_WATER) wet=true;
    if(!wet) return false;
    world.set(x,y,z,B_OBSIDIAN);
    net.sendBlockSet(x,y,z,B_OBSIDIAN);
    return true;
}

static void coolNearbyLava(World& world, Network& net, int x,int y,int z){
    static const int off[6][3]={{1,0,0},{-1,0,0},{0,0,1},{0,0,-1},{0,1,0},{0,-1,0}};
    coolLavaAt(world,net,x,y,z);
    for(auto& o:off) coolLavaAt(world,net,x+o[0],y+o[1],z+o[2]);
}

// Searches around the clicked obsidian for a 2x3 portal frame and fills it.
static bool tryLightPortal(World& world, Network& net, IVec3 origin){
    for(int oy=-3;oy<=3;oy++) for(int ox=-3;ox<=3;ox++) for(int oz=-3;oz<=3;oz++){
        int x=origin.x+ox, y=origin.y+oy, z=origin.z+oz;
        // Portal in the X/Y plane at fixed z.
        bool air=true;
        for(int dy=0;dy<3 && air;dy++) for(int dx=0;dx<2;dx++)
            if(world.get(x+dx,y+dy,z)!=B_AIR) air=false;
        if(air){
            bool frame=true;
            for(int dy=-1;dy<=3 && frame;dy++) for(int dx=-1;dx<=2;dx++){
                bool inside=(dx>=0&&dx<=1&&dy>=0&&dy<=2);
                if(inside) continue;
                if(world.get(x+dx,y+dy,z)!=B_OBSIDIAN) frame=false;
            }
            if(frame){
                for(int dy=0;dy<3;dy++) for(int dx=0;dx<2;dx++){
                    world.set(x+dx,y+dy,z,B_PORTAL);
                    net.sendBlockSet(x+dx,y+dy,z,B_PORTAL);
                }
                return true;
            }
        }
        // Portal in the Z/Y plane at fixed x.
        air=true;
        for(int dy=0;dy<3 && air;dy++) for(int dz=0;dz<2;dz++)
            if(world.get(x,y+dy,z+dz)!=B_AIR) air=false;
        if(air){
            bool frame=true;
            for(int dy=-1;dy<=3 && frame;dy++) for(int dz=-1;dz<=2;dz++){
                bool inside=(dz>=0&&dz<=1&&dy>=0&&dy<=2);
                if(inside) continue;
                if(world.get(x,y+dy,z+dz)!=B_OBSIDIAN) frame=false;
            }
            if(frame){
                for(int dy=0;dy<3;dy++) for(int dz=0;dz<2;dz++){
                    world.set(x,y+dy,z+dz,B_PORTAL);
                    net.sendBlockSet(x,y+dy,z+dz,B_PORTAL);
                }
                return true;
            }
        }
    }
    return false;
}

static bool tryActivateEndEye(World& world, Network& net, IVec3 clicked){
    if(world.get(clicked.x,clicked.y,clicked.z)!=B_END_PORTAL_FRAME) return false;
    world.set(clicked.x,clicked.y,clicked.z,B_END_PORTAL_EYE);
    net.sendBlockSet(clicked.x,clicked.y,clicked.z,B_END_PORTAL_EYE);
    bool complete=false;
    for(int dx=-2;dx<=2 && !complete;dx++) for(int dz=-2;dz<=2 && !complete;dz++){
        int cx=clicked.x+dx, cz=clicked.z+dz, y=clicked.y;
        if(world.get(cx-1,y,cz)==B_END_PORTAL_EYE && world.get(cx+1,y,cz)==B_END_PORTAL_EYE &&
           world.get(cx,y,cz-1)==B_END_PORTAL_EYE && world.get(cx,y,cz+1)==B_END_PORTAL_EYE){
            world.set(cx,y,cz,B_END_PORTAL);
            net.sendBlockSet(cx,y,cz,B_END_PORTAL);
            complete=true;
        }
    }
    return true;
}

static void buildReturnPortal(World& world,int x,int y,int z){
    for(int dy=-1;dy<=3;dy++) for(int dx=-1;dx<=2;dx++){
        bool inside=(dx>=0&&dx<=1&&dy>=0&&dy<=2);
        world.set(x+dx,y+dy,z,inside?(u8)B_PORTAL:(u8)B_OBSIDIAN);
    }
}

static void travelTo(World& world, Player& player, Renderer& renderer, UI& ui,
                     Dimension dim, int x,int z, const char* msg, const char* achievement){
    world.dim=dim;
    player.dimension=dim;
    world.generateAround(x,z,4);
    int y=world.heightAt(x,z)+2;
    if(y<12||y>CHUNK_H-8){ y=40; }
    buildReturnPortal(world,x,y-1,z);
    player.pos={(float)x+0.5f,(float)y,(float)z+0.5f};
    player.vel={0,0,0};
    renderer.clearWorldCache();
    ui.addChat(msg);
    if(achievement) ui.unlock(achievement);
}

static void spawnPlayerOnTerrain(World& world, Player& p){
    int x=0,z=0;
    int y = world.heightAt(x,z) + 2;
    p.pos = {(float)x+0.5f, (float)y, (float)z+0.5f};
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int){
    ensureDirs();
    logLine("PubCraft start");

    if(!g_platform.init(L"PubCraft", 1280, 720)){
        MessageBoxA(NULL, "Failed to init window/OpenGL.", "PubCraft", MB_ICONERROR);
        return 1;
    }

    Renderer renderer;
    renderer.init();

    Audio audio; audio.init(); audio.setVolume(0.7f);

    World world;
    world.seed = (u32)time(NULL);
    world.dim = Dimension::Overworld;

    Player player;
    player.name = "Player";

    MobSystem mobs;
    Network net; net.init();
    UI ui; ui.init();

    std::vector<std::string> mods; loadModsList(mods);
    (void)mods;

    bool worldReady = false;
    bool inRemoteGame = false;   // playing on someone else's server
    bool hostAfterLoad = false;  // 'Host this world' from the Multiplayer page
    std::string currentSaveDir;

    double last = g_platform.timeSeconds();
    float spawnTimer = 2.0f;
    float autosaveTimer = 60.0f;
    // Hold-to-break state: the block only disappear after a tool-dependent delay.
    IVec3 breakBlock{0,0,0};
    bool breaking = false;
    float breakElapsed = 0.0f, breakNeeded = 0.0f;
    int breakStage = 0;
    std::vector<DroppedItem> drops;
    float portalCooldown = 0.0f;
    // Incremental world creation state (see CREATE_WORLD below).
    bool generatingWorld = false;
    int genCenterX = 0, genCenterZ = 0, genRadius = 0;
    int genIndex = 0, genCount = 0;
    // Chunk offsets ordered from the player outwards, used by the endless
    // terrain streamer below.
    std::vector<std::pair<int,int>> streamOffsets;
    for(int dz=-12; dz<=12; dz++) for(int dx=-12; dx<=12; dx++) streamOffsets.push_back({dx,dz});
    std::sort(streamOffsets.begin(), streamOffsets.end(), [](auto&a, auto&b){
        return a.first*a.first+a.second*a.second < b.first*b.first+b.second*b.second;
    });

    while(g_platform.running){
        g_platform.pollEvents();
        double now = g_platform.timeSeconds();
        float dt = (float)(now-last); if(dt>0.1f) dt=0.1f; if(dt<0) dt=0; last=now;

        // F11 works from menus and from gameplay, like other sandbox games.
        if(g_platform.input.keysPressed[VK_F11]){
            g_platform.toggleFullscreen();
            ui.settings.fullscreen = g_platform.fullscreen;
        }

        // handle UI actions triggered by statusLine
        if(ui.statusLine.rfind("HOST_WORLD:",0)==0){
            hostAfterLoad = true;
            ui.statusLine = "LOAD_WORLD:" + ui.statusLine.substr(strlen("HOST_WORLD:"));
        }
        if(ui.statusLine.rfind("CREATE_WORLD:",0)==0){
            std::string name = ui.statusLine.substr(strlen("CREATE_WORLD:"));
            net.disconnect(); net.hostStop(); inRemoteGame=false;
            renderer.clearWorldCache();
            world = World(); world.seed = (u32)time(NULL) ^ (u32)rand();
            world.dim = Dimension::Overworld; world.name = name;
            player = Player(); player.name="Player";
            breaking=false; breakElapsed=0; breakStage=0; drops.clear(); portalCooldown=0; ui.chestOpen=false;
            mobs.mobs.clear();
            spawnTimer = 0.5f; autosaveTimer = 60.0f;
            worldReady = false;
            currentSaveDir = "saves/" + name;
            // Generation is done in small time slices from the main loop, so
            // the window keeps repainting the progress bar instead of freezing.
            genCenterX = 0; genCenterZ = 0; genRadius = WORLD_RADIUS_CHUNKS;
            genIndex = 0; genCount = (2*genRadius+1)*(2*genRadius+1);
            generatingWorld = true;
            ui.generatingWorld = true; ui.genDone = 0; ui.genTotal = genCount;
            ui.screen = Screen::CreateWorld;
            ui.statusLine.clear();
        } else if(ui.statusLine.rfind("LOAD_WORLD:",0)==0){
            std::string name = ui.statusLine.substr(strlen("LOAD_WORLD:"));
            net.disconnect(); net.hostStop(); inRemoteGame=false;
            currentSaveDir = "saves/" + name;
            World nw; Player np; np.name="Player";
            if(SaveSystem::loadWorld(nw, np, currentSaveDir)){
                world = std::move(nw); player = std::move(np);
                breaking=false; breakElapsed=0; breakStage=0; drops.clear(); portalCooldown=0; ui.chestOpen=false;
                renderer.clearWorldCache();
                world.rediscoverVillages();
                world.generateAround((int)player.pos.x,(int)player.pos.z, WORLD_RADIUS_CHUNKS);
                mobs.mobs.clear();
                spawnTimer = 0.5f; autosaveTimer = 60.0f;
                worldReady=true;
                ui.addChat("World loaded: " + name);
                ui.screen = Screen::InGame;
                g_platform.setMouseCapture(true);
                if(hostAfterLoad){
                    hostAfterLoad = false;
                    if(ui.mpRoom.empty()) ui.mpRoom = "pubcraft";
                    if(net.hostWithSignal(7777, ui.mpSignal, ui.mpRoom)) ui.addChat("Server started on port 7777, room: " + ui.mpRoom);
                    else ui.addChat("Server start failed: " + net.status);
                }
            } else {
                hostAfterLoad = false;
                ui.addChat("Failed to load world: " + name);
                ui.screen = Screen::Singleplayer;
            }
            ui.statusLine.clear();
        } else if(ui.statusLine=="SAVE_WORLD"){
            if(worldReady && !currentSaveDir.empty()){
                bool ok = SaveSystem::saveWorld(world, player, currentSaveDir);
                ui.addChat(ok?"World saved.":"Save failed.");
            }
            ui.statusLine.clear();
        } else if(ui.statusLine=="HOST_TOGGLE"){
            if(net.mode==NetMode::Client){ ui.addChat("You are playing on another server. Quit to menu first."); }
            else if(net.isHosting()){ net.hostStop(); ui.addChat("Server stopped."); }
            else if(net.hostWithSignal(7777, ui.mpSignal, ui.mpRoom)) ui.addChat("Server started on port 7777.");
            else ui.addChat("Server start failed: " + net.status);
            ui.statusLine.clear();
        } else if(ui.statusLine=="EXIT_TO_MENU"){
            if(worldReady && !currentSaveDir.empty()) SaveSystem::saveWorld(world, player, currentSaveDir);
            net.disconnect(); net.hostStop(); inRemoteGame=false;
            worldReady=false; ui.screen=Screen::MainMenu; g_platform.setMouseCapture(false);
            ui.statusLine.clear();
        }

        // Joined someone else's server: the host sent seed + changed chunks, build the same world here.
        if(net.mode==NetMode::Client && net.joinReady && !net.worldAttached){
            renderer.clearWorldCache();
            world = World();
            world.seed = net.joinSeed; world.dim = Dimension::Overworld;
            world.name = net.joinWorldName.empty() ? std::string("Remote world") : net.joinWorldName;
            player = Player(); player.name = ui.mpName.empty() ? std::string("Player") : ui.mpName;
            breaking=false; breakElapsed=0; breakStage=0; drops.clear(); portalCooldown=0; ui.chestOpen=false;
            mobs.mobs.clear();
            currentSaveDir.clear();           // never autosave someone else's world over a local one
            world.rediscoverVillages();
            net.attachWorld(world);
            world.generateAround(0,0,3);
            spawnPlayerOnTerrain(world, player);
            spawnTimer = 0.5f; autosaveTimer = 60.0f;
            worldReady = true; inRemoteGame = true;
            net.status = "Playing on " + world.name;
            ui.addChat("Joined server: " + world.name);
            ui.screen = Screen::InGame;
            g_platform.setMouseCapture(true);
        }

        if(generatingWorld){
            int side = 2*genRadius+1;
            double sliceStart = g_platform.timeSeconds();
            do {
                int dx = (genIndex % side) - genRadius;
                int dz = (genIndex / side) - genRadius;
                Chunk& ch = world.ensureChunk(genCenterX + dx, genCenterZ + dz);
                if(!ch.generated) world.generateChunk(ch);
                genIndex++;
            } while(genIndex < genCount && g_platform.timeSeconds() - sliceStart < 0.012);
            ui.genDone = genIndex;
            // Let Windows process paint/close messages during the generation
            // slices; the progress screen ignores clicks and typed characters.
            g_platform.pollEvents();
            if(genIndex >= genCount){
                generatingWorld = false;
                ui.generatingWorld = false;
                spawnPlayerOnTerrain(world, player);
                SaveSystem::saveWorld(world, player, currentSaveDir);
                worldReady = true;
                ui.addChat("World created: " + world.name + " (seed " + std::to_string(world.seed) + ")");
                ui.screen = Screen::InGame;
                g_platform.setMouseCapture(true);
            }
        }

        // keyboard/mouse input for UI
        for(char c: g_platform.input.textInput){ std::string s(1,c); ui.handleChar(s); }
        for(int vk=0; vk<256; vk++){
            if(g_platform.input.keysPressed[vk]) ui.handleKey(vk,true,world,player,net);
        }
        // mouse wheel hotbar
        if(g_platform.input.wheel!=0 && ui.screen==Screen::InGame){
            player.inv.selected -= g_platform.input.wheel;
            while(player.inv.selected<0) player.inv.selected+=9;
            while(player.inv.selected>8) player.inv.selected-=9;
        }

        g_platform.setMouseCapture(worldReady && ui.screen==Screen::InGame);

        // update world/player
        if(worldReady && ui.screen==Screen::InGame){
            // Endless terrain: keep a square of chunks loaded around the
            // player.  Missing outer-ring chunks are generated one at a time
            // within a small per-frame budget, so walking into new territory
            // never turns into a multi-second freeze.
            {
                int pcx = (int)floorf(player.pos.x/(float)CHUNK_SIZE);
                int pcz = (int)floorf(player.pos.z/(float)CHUNK_SIZE);
                int loadR = std::min(12, std::max(1, ui.settings.renderDistance + 2));
                double start = g_platform.timeSeconds();
                bool builtAnyChunk = false;
                for(auto &off : streamOffsets){
                    if(std::abs(off.first)>loadR || std::abs(off.second)>loadR) continue;
                    Chunk* ch = world.getChunk(pcx+off.first, pcz+off.second);
                    if(ch && ch->generated) continue;
                    if(builtAnyChunk && g_platform.timeSeconds()-start >= 0.004) break;
                    Chunk& nc = world.ensureChunk(pcx+off.first, pcz+off.second);
                    if(!nc.generated) world.generateChunk(nc);
                    builtAnyChunk = true;
                }
            }
            world.tick(dt);
            ui.tickFurnace(dt);
            int hpBefore = player.hp;
            player.update(world, dt, g_platform.input, false);
            mobs.update(world, player, dt);
            if(player.hp < hpBefore) ui.damageFlash = 0.5f;
            if(mobs.hitEvents>0){
                ui.damageFlash = 0.6f;
                ui.addChat(mobs.lastHitMessage);
                mobs.hitEvents=0;
                mobs.lastHitMessage.clear();
            }
            portalCooldown=std::max(0.0f,portalCooldown-dt);
            updateDrops(world, player, drops, dt);
            spawnTimer -= dt; if(spawnTimer<=0){ spawnTimer=5.0f; mobs.spawnNatural(world, player); mobs.spawnVillagers(world, player); }
            net.update(world, player, dt);

            // Interaction ray.  Resolve a possible mob target before mining so
            // hitting an animal does not also start breaking the block behind it.
            RayHit hit = world.raycast(player.eyePos(), player.lookDir(), 6.0f);
            Mob* meleeTarget = nullptr;
            if(g_platform.input.mousePressed[0]){
                Vec3 look=player.lookDir(), eye=player.eyePos();
                float best=4.0f;
                for(auto& m: mobs.mobs){
                    if(m.dead) continue;
                    float t=rayAabbDist(eye,look,mobHitbox(m),best);
                    if(t<0) continue;
                    if(hit.hit && t>=hit.dist-0.05f) continue; // wall is closer
                    meleeTarget=&m; best=t;
                }
            }

            // Arm swing: one swing per click, then a slow idle while held.
            if(g_platform.input.mousePressed[0]) player.swingTime=0.0f;
            if(g_platform.input.mouseButtons[0]) player.swingTime += dt;
            else player.swingTime=0.0f;

            // Hold left mouse to break. The crack overlay advances in 10
            // stages; releasing or looking away resets the progress.
            if(g_platform.input.mouseButtons[0] && hit.hit && !meleeTarget){
                bool sameTarget = breaking && breakBlock==hit.block;
                if(!sameTarget){
                    breaking=true;
                    breakBlock=hit.block;
                    breakElapsed=0.0f;
                    u8 id=world.get(hit.block.x,hit.block.y,hit.block.z);
                    if(id==B_BEDROCK){ breaking=false; breakNeeded=1.0f; }
                    else {
                        ItemStack& heldTool=player.inv.hotbar(player.inv.selected);
                        float power=itemInfo(heldTool.id).toolPower;
                        float hardness=std::max(1,blockInfo((BlockId)id).hardness);
                        breakNeeded=clampf(hardness*0.30f/(1.0f+power*0.55f),0.12f,30.0f);
                    }
                }
                if(breaking){
                    breakElapsed += dt;
                    breakStage=clampi((int)(breakElapsed/breakNeeded*10.0f),0,9);
                    if(breakElapsed >= breakNeeded){
                        u8 id=world.get(hit.block.x,hit.block.y,hit.block.z);
                        world.set(hit.block.x,hit.block.y,hit.block.z,B_AIR);
                        audio.playDig();
                        dropItem(drops, player.dimension,
                                 {(float)hit.block.x+0.5f,(float)hit.block.y+0.5f,(float)hit.block.z+0.5f},
                                 dropForBlock(id),1);
                        net.sendBlockSet(hit.block.x,hit.block.y,hit.block.z,B_AIR);
                        breaking=false; breakElapsed=0.0f; breakStage=0;
                    }
                }
            } else {
                breaking=false; breakElapsed=0.0f; breakStage=0;
            }
            ui.mining=breaking;
            ui.mineProgress=breaking ? clampf(breakElapsed/std::max(0.001f,breakNeeded),0.0f,1.0f) : 0.0f;

            // right click: use item / open workstation / place
            if(g_platform.input.mousePressed[1] && hit.hit){
                ItemStack& held = player.inv.hotbar(player.inv.selected);
                ItemInfo info = itemInfo(held.id);
                IVec3 p = {hit.block.x + hit.normal.x, hit.block.y + hit.normal.y, hit.block.z + hit.normal.z};
                bool consumed=false;

                // Buckets first: empty bucket picks up water/lava; filled bucket pours it.
                if(held.id==I_BUCKET && (hit.id==B_WATER || hit.id==B_LAVA)){
                    world.set(hit.block.x,hit.block.y,hit.block.z,B_AIR);
                    net.sendBlockSet(hit.block.x,hit.block.y,hit.block.z,B_AIR);
                    held.id=(hit.id==B_WATER)?I_WATER_BUCKET:I_LAVA_BUCKET;
                    held.dmg=0; held.count=1;
                    audio.playDig();
                    consumed=true;
                } else if(held.id==I_WATER_BUCKET || held.id==I_LAVA_BUCKET){
                    u8 liquid=(held.id==I_WATER_BUCKET)?B_WATER:B_LAVA;
                    if(world.get(p.x,p.y,p.z)==B_AIR){
                        world.set(p.x,p.y,p.z,liquid);
                        net.sendBlockSet(p.x,p.y,p.z,liquid);
                        if(liquid==B_WATER) coolNearbyLava(world,net,p.x,p.y,p.z);
                        else coolLavaAt(world,net,p.x,p.y,p.z);
                        held.id=I_BUCKET; held.dmg=0; held.count=1;
                        audio.playPlace();
                        consumed=true;
                    }
                } else if(held.id==I_FLINT_AND_STEEL){
                    if(tryLightPortal(world,net,hit.block)){
                        audio.playPlace();
                        ui.addChat("Portal lit.");
                        consumed=true;
                    }
                } else if(hit.id==B_END_PORTAL_FRAME && held.id==I_ENDER_EYE){
                    if(tryActivateEndEye(world,net,hit.block)){
                        held.count--; if(held.count<=0){ held.id=I_NONE; held.dmg=0; }
                        audio.playPlace();
                        ui.addChat("Eye of Ender placed.");
                        consumed=true;
                    }
                } else if(hit.id==B_CRAFTING_TABLE){
                    ui.closeWorkstation(player,world);
                    ui.openCrafting(true);
                    g_platform.setMouseCapture(false);
                    consumed=true;
                } else if(hit.id==B_FURNACE){
                    ui.closeWorkstation(player,world);
                    ui.openFurnace();
                    g_platform.setMouseCapture(false);
                    consumed=true;
                } else if(hit.id==B_CHEST){
                    ui.closeWorkstation(player,world);
                    ui.openChest(world,hit.block.x,hit.block.y,hit.block.z);
                    g_platform.setMouseCapture(false);
                    consumed=true;
                }

                if(!consumed && held.id!=I_NONE && held.count>0){
                    if(info.isBlock && info.placeBlock!=B_AIR){
                        // don't place inside player
                        AABB bb = {(float)p.x,(float)p.y,(float)p.z,(float)p.x+1,(float)p.y+1,(float)p.z+1};
                        if(world.get(p.x,p.y,p.z)==B_AIR && !aabbIntersects(bb, player.aabb())){
                            world.set(p.x,p.y,p.z, info.placeBlock);
                            held.count--; if(held.count==0){ held.id=I_NONE; held.dmg=0; }
                            audio.playPlace();
                            net.sendBlockSet(p.x,p.y,p.z,info.placeBlock);
                        }
                    } else if(held.id==I_APPLE || held.id==I_BREAD || held.id==I_COOKED_MEAT){
                        if(player.hunger < 20){ player.hunger = std::min(20, player.hunger + info.food); held.count--; if(held.count==0) held.id=I_NONE; }
                    } else if(held.id==I_WHEAT_SEEDS){
                        u8 below = world.get(p.x,p.y-1,p.z);
                        if((below==B_GRASS||below==B_DIRT||below==B_FARMLAND) && world.get(p.x,p.y,p.z)==B_AIR){
                            world.set(p.x,p.y-1,p.z,B_FARMLAND); world.set(p.x,p.y,p.z,B_WHEAT0);
                            held.count--; if(held.count==0) held.id=I_NONE;
                            net.sendBlockSet(p.x,p.y-1,p.z,B_FARMLAND);
                            net.sendBlockSet(p.x,p.y,p.z,B_WHEAT0);
                        }
                    }
                }
            }

            // Melee: damage the 3D mob picked above.
            if(meleeTarget){
                Mob* target=meleeTarget;
                ItemStack& held=player.inv.hotbar(player.inv.selected);
                int dmg=std::max(1,itemInfo(held.id).attack);
                target->hp-=dmg;
                target->hurtTime=0.25f;
                audio.playDig();
                if(target->hp<=0){
                    target->dead=true;
                    u16 drop=dropForMob(target->type);
                    u8 count=dropCountForMob(target->type);
                    dropItem(drops,player.dimension,{target->pos.x,target->pos.y+0.5f,target->pos.z},drop,count);
                    if(target->type==MobType::Cow)
                        dropItem(drops,player.dimension,{target->pos.x,target->pos.y+0.5f,target->pos.z},
                                 I_LEATHER,(u8)(1+rand()%2));
                    ui.addChat(std::string("Killed ")+mob_model::mobName(target->type)+
                               " - dropped "+(drop==I_NONE?"nothing":itemInfo(drop).name));
                    ui.unlock("first_hunt");
                }
            }

            // Portal travel (Nether, End and the way back).
            if(portalCooldown<=0){
                int px=(int)floorf(player.pos.x), py=(int)floorf(player.pos.y);
                int pz=(int)floorf(player.pos.z);
                u8 inPortal=B_AIR;
                for(int y=py;y<=py+2 && inPortal==B_AIR;y++){
                    u8 b=world.get(px,y,pz);
                    if(b==B_PORTAL || b==B_END_PORTAL) inPortal=b;
                }
                if(inPortal==B_PORTAL){
                    portalCooldown=2.0f;
                    if(world.dim==Dimension::Overworld){
                        travelTo(world,player,renderer,ui,Dimension::Nether,px/8,pz/8,
                                 "Entered the Nether","enter_nether");
                    } else {
                        travelTo(world,player,renderer,ui,Dimension::Overworld,px*8,pz*8,
                                 "Returned to the Overworld",nullptr);
                    }
                    drops.clear();
                } else if(inPortal==B_END_PORTAL){
                    portalCooldown=2.0f;
                    travelTo(world,player,renderer,ui,Dimension::End,0,0,
                             "Entered the End","enter_end");
                    drops.clear();
                }
            }
            // player death
            if(player.hp <= 0){ ui.screen = Screen::Death; g_platform.setMouseCapture(false); }

            // autosave
            autosaveTimer -= dt;
            if(autosaveTimer <= 0 && !currentSaveDir.empty()){ autosaveTimer = 60.0f; SaveSystem::saveWorld(world, player, currentSaveDir); }
        } else {
            // menu background tick
            world.tick(dt*0.2f);
            ui.mining=false; ui.mineProgress=0.0f;
        }

        // Keep the network alive while paused / in menus (handshake, hosting, staying connected).
        if(net.mode!=NetMode::None && !(worldReady && ui.screen==Screen::InGame)) net.update(world, player, dt);
        for(auto &l : net.chatLog) ui.addChat(l);
        net.chatLog.clear();
        if(inRemoteGame && net.mode!=NetMode::Client){
            inRemoteGame = false; worldReady = false;
            ui.addChat("Disconnected from server.");
            ui.screen = Screen::MainMenu; g_platform.setMouseCapture(false);
        }

        // render
        int W=g_platform.width, H=g_platform.height; if(W<=0)W=1; if(H<=0)H=1;
        renderer.resize(W,H);
        // sky color based on time
        float t = world.timeOfDay;
        float day = clampf(1.0f - fabsf(t-0.25f)*3.0f, 0.0f, 1.0f);
        float dusk = clampf(1.0f - fabsf(t-0.75f)*2.0f, 0.0f, 1.0f);
        float skyR = lerp(0.02f, 0.55f, day);
        float skyG = lerp(0.03f, 0.78f, day);
        float skyB = lerp(0.08f, 0.98f, day);
        skyR = lerp(skyR, 0.15f, dusk*0.4f);
        renderer.beginFrame(skyR,skyG,skyB);

        if(worldReady){
            renderer.set3D(player.eyePos(), player.yaw, player.pitch, 75.0f, player.thirdPerson);
            renderer.drawWorld(world, world.dim, player.eyePos(), std::max(2, std::min(12, ui.settings.renderDistance)));
            // draw mobs as real textured 3D box models (no flat sprites)
            for(auto &m : mobs.mobs){
                if(m.dead) continue;
                mob_model::draw(renderer,m);
            }
            // dropped blocks/items lying on the ground
            for(auto& d : drops){
                if(d.dim!=player.dimension) continue;
                float bob=0.10f*sinf(d.age*3.0f);
                GLuint ico=renderer.texture(itemInfo(d.id).tex);
                renderer.drawBillboard({d.pos.x,d.pos.y+0.30f+bob,d.pos.z},0.36f,0.36f,ico,player.eyePos());
            }
            // other players (host and everyone else on the server)
            for(auto &rp : net.remotePlayers){
                if(rp.dim != player.dimension) continue;
                GLuint ptex = renderer.texture("player/wide/steve");
                renderer.drawBillboard({rp.pos.x, rp.pos.y, rp.pos.z}, 0.8f, 1.8f, ptex, player.eyePos());
            }
            // highlight
            if(ui.screen==Screen::InGame){
                if(breaking) renderer.drawBlockBreak(breakBlock,breakStage);
                RayHit hit = world.raycast(player.eyePos(), player.lookDir(), 6.0f);
                if(hit.hit) renderer.drawBlockHighlight(hit.block, player.eyePos());
            }
        }

        // UI
        renderer.set2D(W,H);
        ui.updateAndDraw(renderer, world, player, net, dt);

        g_platform.swap();
        // small sleep to reduce CPU
        g_platform.sleepMs(2);
    }

    if(worldReady && !currentSaveDir.empty()) SaveSystem::saveWorld(world, player, currentSaveDir);
    net.shutdown();
    audio.shutdown();
    renderer.shutdown();
    g_platform.shutdown();
    logLine("PubCraft exit");
    return 0;
}
