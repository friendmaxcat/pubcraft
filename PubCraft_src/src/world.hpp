#pragma once
#include "common.hpp"

struct Chunk {
    int cx=0, cz=0; // chunk coords
    Dimension dim = Dimension::Overworld;
    std::array<u8, CHUNK_SIZE*CHUNK_H*CHUNK_SIZE> blocks{}; // x + z*CS + y*CS*CS
    bool dirty = true;
    bool generated = false;
    bool modified = false; // changed after generation (edited or loaded from a save); sent to joining players
    u8& at(int x,int y,int z){ return blocks[(x) + (z)*CHUNK_SIZE + (y)*CHUNK_SIZE*CHUNK_SIZE]; }
    u8 at(int x,int y,int z) const { return blocks[(x) + (z)*CHUNK_SIZE + (y)*CHUNK_SIZE*CHUNK_SIZE]; }
};

struct RayHit {
    bool hit=false;
    IVec3 block{0,0,0};
    IVec3 normal{0,0,0};
    float dist=0;
    u8 id=0;
};

class World {
public:
    u32 seed = 1337;
    Dimension dim = Dimension::Overworld;
    std::unordered_map<i64, Chunk> chunks;

    static i64 key(int cx,int cz, Dimension d){
        // pack dimension into key
        return ((i64)(u32)cx << 32) ^ (u32)cz ^ ((i64)((u8)d) << 56);
    }
    static void unpackKey(i64, int&,int&,Dimension&);

    Chunk& ensureChunk(int cx,int cz);
    Chunk* getChunk(int cx,int cz);
    const Chunk* getChunk(int cx,int cz) const;
    bool inBounds(int x,int y,int z) const;
    u8 get(int x,int y,int z) const;
    void set(int x,int y,int z, u8 id);
    int heightAt(int x,int z) const;
    const char* biomeNameAt(int x,int z) const;
    void generateChunk(Chunk& c);
    void generateAround(int px,int pz, int radius);
    RayHit raycast(const Vec3& origin, const Vec3& dir, float maxDist) const;
    bool isSolid(int x,int y,int z) const;
    AABB blockAABB(int x,int y,int z) const { return {(float)x,(float)y,(float)z,(float)x+1,(float)y+1,(float)z+1}; }
    std::vector<AABB> nearbyAABBs(const AABB& box) const;
    void tick(float dt);

    float timeOfDay = 0.25f; // 0..1 (0 sunrise, 0.25 day, 0.5 sunset, 0.75 night)
    float weatherRain = 0.0f; // 0..1
    float weatherTarget = 0.0f;
    float weatherTimer = 120.0f;
    std::string name = "New World";

    // Village markers.  radius is the terrain-blend radius in blocks and
    // height is the flattened first-air level at the village centre.
    struct Village { int x=0,z=0; int radius=0; int height=0; };
    std::vector<Village> villages;
    bool villageForRegion(int regionX,int regionZ, Village& out) const;
    void rediscoverVillages();

    // Generated loot for every chest in the world.  The entry is created
    // deterministically from the seed + coordinates the first time it is
    // opened, so two players see the same items and saves keep them.
    struct ChestData { std::array<ItemStack,9> slots{}; };
    std::unordered_map<i64, ChestData> chests;
    static i64 chestKey(int x,int y,int z){
        return ((i64)(u32)x<<40) ^ ((i64)(u32)(y&0xFFFFF)<<20) ^ (i64)(u32)(z&0xFFFFF);
    }
    static int chestKeyX(i64 k){ return (int)(i32)(u32)(k>>40); }
    static int chestKeyY(i64 k){ u32 v=(u32)((k>>20)&0xFFFFF); return ((i32)(v<<12))>>12; }
    static int chestKeyZ(i64 k){ u32 v=(u32)(k&0xFFFFF); return ((i32)(v<<12))>>12; }
    std::array<ItemStack,9>& chestSlots(int x,int y,int z);
    const std::array<ItemStack,9>* findChest(int x,int y,int z) const;
};
