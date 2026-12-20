#include "save.hpp"

static void writeU32(std::ofstream& f, u32 v){ f.write((char*)&v,sizeof(v)); }
static void writeI32(std::ofstream& f, i32 v){ f.write((char*)&v,sizeof(v)); }
static void writeF(std::ofstream& f, float v){ f.write((char*)&v,sizeof(v)); }
static void writeU16(std::ofstream& f, u16 v){ f.write((char*)&v,sizeof(v)); }
static u32 readU32(std::ifstream& f){ u32 v=0; f.read((char*)&v,sizeof(v)); return v; }
static u16 readU16(std::ifstream& f){ u16 v=0; f.read((char*)&v,sizeof(v)); return v; }
static i32 readI32(std::ifstream& f){ i32 v=0; f.read((char*)&v,sizeof(v)); return v; }
static float readF(std::ifstream& f){ float v=0; f.read((char*)&v,sizeof(v)); return v; }
static void writeStack(std::ofstream& f, const ItemStack& s){
    writeU16(f,s.id); f.write((char*)&s.count,sizeof(s.count)); writeU16(f,s.dmg);
}
static ItemStack readStack(std::ifstream& f){
    ItemStack s; s.id=readU16(f); f.read((char*)&s.count,sizeof(s.count)); s.dmg=readU16(f); return s;
}

bool SaveSystem::saveWorld(const World& world, const Player& player, const std::string& dir){
    try{
        fs::create_directories(dir);
        // meta
        {
            std::ofstream f(dir+"/meta.bin", std::ios::binary);
            writeU32(f, 1); // version
            writeU32(f, world.seed);
            writeU32(f, (u32)world.dim);
            writeF(f, world.timeOfDay);
            writeF(f, world.weatherRain);
            writeF(f, player.pos.x); writeF(f, player.pos.y); writeF(f, player.pos.z);
            writeF(f, player.yaw); writeF(f, player.pitch);
            writeI32(f, player.hp); writeI32(f, player.hunger);
            writeI32(f, player.hasHome?1:0); writeI32(f, player.home.x); writeI32(f, player.home.y); writeI32(f, player.home.z);
            writeI32(f, (i32)player.dimension);
            // inventory
            for(auto &s: player.inv.slots){ f.write((char*)&s.id,sizeof(s.id)); f.write((char*)&s.count,sizeof(s.count)); f.write((char*)&s.dmg,sizeof(s.dmg)); }
            for(auto &s: player.inv.armor){ f.write((char*)&s.id,sizeof(s.id)); f.write((char*)&s.count,sizeof(s.count)); f.write((char*)&s.dmg,sizeof(s.dmg)); }
        }
        // chunks
        {
            std::ofstream f(dir+"/chunks.bin", std::ios::binary);
            u32 count=0; for(auto &kv: world.chunks) if(kv.second.generated) count++;
            writeU32(f, count);
            for(auto &kv: world.chunks){
                const Chunk& c = kv.second; if(!c.generated) continue;
                writeI32(f, c.cx); writeI32(f, c.cz); f.write((char*)&c.dim,1);
                f.write((const char*)c.blocks.data(), (std::streamsize)c.blocks.size());
            }
        }
        // Chest contents (new file: old saves simply start with empty caches).
        {
            std::ofstream f(dir+"/chests.bin", std::ios::binary);
            writeU32(f, (u32)world.chests.size());
            for(const auto& kv : world.chests){
                writeI32(f, World::chestKeyX(kv.first));
                writeI32(f, World::chestKeyY(kv.first));
                writeI32(f, World::chestKeyZ(kv.first));
                for(const auto& s : kv.second.slots) writeStack(f,s);
            }
        }
        return true;
    }catch(...){ return false; }
}

bool SaveSystem::loadWorld(World& world, Player& player, const std::string& dir){
    try{
        if(!fs::exists(dir+"/meta.bin")) return false;
        {
            std::ifstream f(dir+"/meta.bin", std::ios::binary);
            u32 ver = readU32(f); (void)ver;
            world.seed = readU32(f);
            world.dim = (Dimension)readU32(f);
            world.timeOfDay = readF(f); world.weatherRain = readF(f); world.weatherTarget = world.weatherRain;
            player.pos.x=readF(f); player.pos.y=readF(f); player.pos.z=readF(f);
            player.yaw=readF(f); player.pitch=readF(f);
            player.hp=readI32(f); player.hunger=readI32(f);
            player.hasHome = readI32(f)!=0; player.home.x=readI32(f); player.home.y=readI32(f); player.home.z=readI32(f);
            player.dimension = (Dimension)readI32(f);
            for(auto &s: player.inv.slots){ f.read((char*)&s.id,sizeof(s.id)); f.read((char*)&s.count,sizeof(s.count)); f.read((char*)&s.dmg,sizeof(s.dmg)); }
            for(auto &s: player.inv.armor){ f.read((char*)&s.id,sizeof(s.id)); f.read((char*)&s.count,sizeof(s.count)); f.read((char*)&s.dmg,sizeof(s.dmg)); }
        }
        world.chunks.clear();
        if(fs::exists(dir+"/chunks.bin")){
            std::ifstream f(dir+"/chunks.bin", std::ios::binary);
            u32 count = readU32(f);
            for(u32 i=0;i<count;i++){
                Chunk c; c.cx=readI32(f); c.cz=readI32(f); f.read((char*)&c.dim,1); c.generated=true; c.dirty=true; c.modified=true;
                f.read((char*)c.blocks.data(), (std::streamsize)c.blocks.size());
                world.chunks[World::key(c.cx,c.cz,c.dim)] = std::move(c);
            }
        }
        world.chests.clear();
        if(fs::exists(dir+"/chests.bin")){
            std::ifstream f(dir+"/chests.bin", std::ios::binary);
            u32 count = readU32(f);
            for(u32 i=0;i<count && f.good();i++){
                int x=readI32(f), y=readI32(f), z=readI32(f);
                World::ChestData data;
                for(auto& s : data.slots) s = readStack(f);
                world.chests[World::chestKey(x,y,z)] = std::move(data);
            }
        }
        world.name = fs::path(dir).filename().string();
        return true;
    }catch(...){ return false; }
}

std::vector<std::string> SaveSystem::listWorlds(const std::string& root){
    std::vector<std::string> out;
    try{
        if(!fs::exists(root)) return out;
        for(auto &e : fs::directory_iterator(root)){
            if(e.is_directory()) out.push_back(e.path().filename().string());
        }
    }catch(...){}
    std::sort(out.begin(), out.end());
    return out;
}
