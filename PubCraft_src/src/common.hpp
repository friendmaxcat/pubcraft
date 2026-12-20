#pragma once
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>
#include <array>
#include <unordered_map>
#include <algorithm>
#include <cstdio>
#include <cstdarg>
#include <fstream>
#include <sstream>
#include <random>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
using i32 = int32_t; using i64 = int64_t;

constexpr float PI = 3.14159265358979323846f;
constexpr int CHUNK_SIZE = 16;
constexpr int CHUNK_H = 128; // vertical size (kept moderate for performance)
constexpr int WORLD_RADIUS_CHUNKS = 8; // default loaded area radius
constexpr int MAX_STACK = 64;

inline float clampf(float v, float a, float b){ return v<a?a:(v>b?b:v); }
inline int clampi(int v,int a,int b){ return v<a?a:(v>b?b:v); }
inline float lerp(float a,float b,float t){ return a + (b-a)*t; }

struct Vec2 { float x=0,y=0; };
struct Vec3 { float x=0,y=0,z=0; Vec3(){} Vec3(float X,float Y,float Z):x(X),y(Y),z(Z){} 
    Vec3 operator+(const Vec3&o)const{return {x+o.x,y+o.y,z+o.z};}
    Vec3 operator-(const Vec3&o)const{return {x-o.x,y-o.y,z-o.z};}
    Vec3 operator*(float s)const{return {x*s,y*s,z*s};}
    Vec3& operator+=(const Vec3&o){x+=o.x;y+=o.y;z+=o.z;return *this;}
};
struct IVec3 { int x=0,y=0,z=0; IVec3(){} IVec3(int X,int Y,int Z):x(X),y(Y),z(Z){} 
    bool operator==(const IVec3&o)const{return x==o.x&&y==o.y&&z==o.z;}
};

inline std::string toUtf8(const std::wstring& w){
    if(w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8,0,w.c_str(),(int)w.size(),nullptr,0,nullptr,nullptr);
    std::string s(n,'\0'); WideCharToMultiByte(CP_UTF8,0,w.c_str(),(int)w.size(),s.data(),n,nullptr,nullptr); return s;
}
inline std::wstring toWide(const std::string& s){
    if(s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),nullptr,0);
    std::wstring w(n,L'\0'); MultiByteToWideChar(CP_UTF8,0,s.c_str(),(int)s.size(),w.data(),n); return w;
}

inline std::string nowString(){
    SYSTEMTIME st; GetLocalTime(&st); char buf[64];
    sprintf_s(buf, "%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

inline void logLine(const std::string& s){
    try {
        fs::create_directories("logs");
        std::ofstream f("logs/pubcraft.log", std::ios::app);
        f << "[" << nowString() << "] " << s << "\n";
    } catch(...) {}
}

inline uint32_t hash32(uint32_t x){
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x;
}
inline float rand01(uint32_t& s){ s = hash32(s); return (s & 0xFFFFFF) / float(0xFFFFFF); }
inline int irand(uint32_t& s, int a, int b){ return a + (int)(rand01(s) * (b-a+1)); }

enum class Dimension : u8 { Overworld=0, Nether=1, End=2 };

enum BlockId : u8 {
    B_AIR=0,
    B_GRASS, B_DIRT, B_STONE, B_COBBLE, B_BEDROCK,
    B_OAK_LOG, B_OAK_PLANKS, B_OAK_LEAVES,
    B_SAND, B_GRAVEL, B_GLASS,
    B_COAL_ORE, B_COPPER_ORE, B_IRON_ORE, B_GOLD_ORE, B_EMERALD_ORE, B_DIAMOND_ORE,
    B_CRAFTING_TABLE, B_FURNACE, B_TORCH,
    B_WATER, B_LAVA,
    B_NETHERRACK, B_SOUL_SAND, B_NETHER_BRICK, B_OBSIDIAN, B_PORTAL, B_END_PORTAL,
    B_END_STONE,
    B_WHEAT0, B_WHEAT1, B_WHEAT2, B_WHEAT3,
    B_BRICKS, B_BOOKSHELF,
    B_CHEST,
    B_SNOW,
    B_ANCIENT_DEBRIS,
    // Biome and dungeon blocks (appended so old saves keep their IDs).
    B_SANDSTONE, B_RED_SANDSTONE, B_CHISELED_SANDSTONE, B_CACTUS,
    B_ICE, B_PACKED_ICE, B_MYCELIUM, B_PODZOL,
    B_SPRUCE_LOG, B_SPRUCE_LEAVES, B_ACACIA_LOG, B_ACACIA_LEAVES,
    B_BIRCH_LOG, B_BIRCH_LEAVES,
    B_STONE_BRICKS, B_MOSSY_STONE_BRICKS,
    B_ANDESITE, B_GRANITE, B_DIORITE,
    B_RED_TERRACOTTA, B_ORANGE_TERRACOTTA, B_YELLOW_TERRACOTTA,
    // Crafting / portal blocks (still appended so old saves keep their IDs).
    B_SPRUCE_PLANKS, B_BIRCH_PLANKS, B_ACACIA_PLANKS,
    B_GLOWSTONE, B_QUARTZ_BLOCK, B_QUARTZ_ORE, B_COAL_BLOCK,
    B_IRON_BLOCK, B_DIAMOND_BLOCK, B_GOLD_BLOCK,
    B_LADDER, B_FARMLAND,
    B_END_PORTAL_FRAME, B_END_PORTAL_EYE,
    B_RAIL, // minecart rails used by the new ore mines (appended)
    B_COUNT
};

struct BlockInfo {
    const char* name;
    const char* texTop;
    const char* texSide;
    const char* texBottom;
    bool solid;
    bool transparent;
    bool foliage;
    bool light;
    u8 lightLevel;
    int hardness; // ticks-ish
};

inline const BlockInfo& blockInfo(BlockId id){
    static BlockInfo infos[B_COUNT] = {
        {"air", "", "", "", false, true, false, false, 0, 0},
        {"grass_block", "grass_block_top", "grass_block_side", "dirt", true, false, false, false, 0, 4},
        {"dirt", "dirt", "dirt", "dirt", true, false, false, false, 0, 3},
        {"stone", "stone", "stone", "stone", true, false, false, false, 0, 8},
        {"cobblestone", "cobblestone", "cobblestone", "cobblestone", true, false, false, false, 0, 8},
        {"bedrock", "bedrock", "bedrock", "bedrock", true, false, false, false, 0, 99999},
        {"oak_log", "oak_log_top", "oak_log", "oak_log_top", true, false, false, false, 0, 6},
        {"oak_planks", "oak_planks", "oak_planks", "oak_planks", true, false, false, false, 0, 5},
        {"oak_leaves", "oak_leaves", "oak_leaves", "oak_leaves", true, true, true, false, 0, 2},
        {"sand", "sand", "sand", "sand", true, false, false, false, 0, 3},
        {"gravel", "gravel", "gravel", "gravel", true, false, false, false, 0, 3},
        {"glass", "glass", "glass", "glass", true, true, false, false, 0, 2},
        {"coal_ore", "coal_ore", "coal_ore", "coal_ore", true, false, false, false, 0, 10},
        {"copper_ore", "copper_ore", "copper_ore", "copper_ore", true, false, false, false, 0, 10},
        {"iron_ore", "iron_ore", "iron_ore", "iron_ore", true, false, false, false, 0, 12},
        {"gold_ore", "gold_ore", "gold_ore", "gold_ore", true, false, false, false, 0, 12},
        {"emerald_ore", "emerald_ore", "emerald_ore", "emerald_ore", true, false, false, false, 0, 14},
        {"diamond_ore", "diamond_ore", "diamond_ore", "diamond_ore", true, false, false, false, 0, 16},
        {"crafting_table", "crafting_table_top", "crafting_table_side", "oak_planks", true, false, false, false, 0, 6},
        {"furnace", "furnace_top", "furnace_front", "furnace_top", true, false, false, false, 0, 8},
        {"torch", "torch", "torch", "torch", false, true, false, true, 14, 0},
        {"water", "water_still", "water_still", "water_still", false, true, false, false, 0, 999},
        {"lava", "lava_still", "lava_still", "lava_still", false, true, false, true, 15, 999},
        {"netherrack", "netherrack", "netherrack", "netherrack", true, false, false, false, 0, 4},
        {"soul_sand", "soul_sand", "soul_sand", "soul_sand", true, false, false, false, 0, 4},
        {"nether_bricks", "nether_bricks", "nether_bricks", "nether_bricks", true, false, false, false, 0, 10},
        {"obsidian", "obsidian", "obsidian", "obsidian", true, false, false, false, 0, 50},
        {"portal", "nether_portal", "nether_portal", "nether_portal", false, true, false, true, 11, 999},
        {"end_portal", "end_portal/end_portal", "end_portal/end_portal", "end_portal/end_portal", false, true, false, true, 15, 999},
        {"end_stone", "end_stone", "end_stone", "end_stone", true, false, false, false, 0, 9},
        {"wheat", "wheat_stage0", "wheat_stage0", "dirt", false, true, true, false, 0, 0},
        {"wheat", "wheat_stage1", "wheat_stage1", "dirt", false, true, true, false, 0, 0},
        {"wheat", "wheat_stage2", "wheat_stage2", "dirt", false, true, true, false, 0, 0},
        {"wheat", "wheat_stage3", "wheat_stage3", "dirt", false, true, true, false, 0, 0},
        {"bricks", "bricks", "bricks", "bricks", true, false, false, false, 0, 8},
        {"bookshelf", "oak_planks", "bookshelf", "oak_planks", true, false, false, false, 0, 4},
        {"chest", "oak_planks", "oak_log", "oak_planks", true, false, false, false, 0, 6},
        {"snow", "snow", "snow", "snow", true, false, false, false, 0, 2},
        {"ancient_debris", "ancient_debris_side", "ancient_debris_side", "ancient_debris_top", true, false, false, false, 0, 30},
        // New biome / dungeon blocks
        {"sandstone", "sandstone_top", "sandstone", "sandstone_bottom", true, false, false, false, 0, 5},
        {"red_sandstone", "red_sandstone_top", "red_sandstone", "red_sandstone_bottom", true, false, false, false, 0, 5},
        {"chiseled_sandstone", "chiseled_sandstone", "chiseled_sandstone", "sandstone_bottom", true, false, false, false, 0, 6},
        {"cactus", "cactus_top", "cactus_side", "cactus_bottom", true, false, false, false, 0, 4},
        {"ice", "ice", "ice", "ice", true, false, false, false, 0, 3},
        {"packed_ice", "packed_ice", "packed_ice", "packed_ice", true, false, false, false, 0, 6},
        {"mycelium", "mycelium_top", "mycelium_side", "dirt", true, false, false, false, 0, 4},
        {"podzol", "podzol_top", "podzol_side", "dirt", true, false, false, false, 0, 4},
        {"spruce_log", "spruce_log_top", "spruce_log", "spruce_log_top", true, false, false, false, 0, 6},
        {"spruce_leaves", "spruce_leaves", "spruce_leaves", "spruce_leaves", true, true, true, false, 0, 2},
        {"acacia_log", "acacia_log_top", "acacia_log", "acacia_log_top", true, false, false, false, 0, 6},
        {"acacia_leaves", "acacia_leaves", "acacia_leaves", "acacia_leaves", true, true, true, false, 0, 2},
        {"birch_log", "birch_log_top", "birch_log", "birch_log_top", true, false, false, false, 0, 6},
        {"birch_leaves", "birch_leaves", "birch_leaves", "birch_leaves", true, true, true, false, 0, 2},
        {"stone_bricks", "stone_bricks", "stone_bricks", "stone_bricks", true, false, false, false, 0, 8},
        {"mossy_stone_bricks", "mossy_stone_bricks", "mossy_stone_bricks", "mossy_stone_bricks", true, false, false, false, 0, 8},
        {"andesite", "andesite", "andesite", "andesite", true, false, false, false, 0, 8},
        {"granite", "granite", "granite", "granite", true, false, false, false, 0, 8},
        {"diorite", "diorite", "diorite", "diorite", true, false, false, false, 0, 8},
        {"red_terracotta", "red_terracotta", "red_terracotta", "red_terracotta", true, false, false, false, 0, 5},
        {"orange_terracotta", "orange_terracotta", "orange_terracotta", "orange_terracotta", true, false, false, false, 0, 5},
        {"yellow_terracotta", "yellow_terracotta", "yellow_terracotta", "yellow_terracotta", true, false, false, false, 0, 5},
        // Crafting / portal blocks
        {"spruce_planks", "spruce_planks", "spruce_planks", "spruce_planks", true, false, false, false, 0, 5},
        {"birch_planks", "birch_planks", "birch_planks", "birch_planks", true, false, false, false, 0, 5},
        {"acacia_planks", "acacia_planks", "acacia_planks", "acacia_planks", true, false, false, false, 0, 5},
        {"glowstone", "glowstone", "glowstone", "glowstone", true, false, false, true, 15, 4},
        {"quartz_block", "quartz_block_top", "quartz_block_side", "quartz_block_bottom", true, false, false, false, 0, 6},
        {"nether_quartz_ore", "nether_quartz_ore", "nether_quartz_ore", "nether_quartz_ore", true, false, false, false, 0, 10},
        {"coal_block", "coal_block", "coal_block", "coal_block", true, false, false, false, 0, 10},
        {"iron_block", "iron_block", "iron_block", "iron_block", true, false, false, false, 0, 12},
        {"diamond_block", "diamond_block", "diamond_block", "diamond_block", true, false, false, false, 0, 15},
        {"gold_block", "gold_block", "gold_block", "gold_block", true, false, false, false, 0, 12},
        {"ladder", "ladder", "ladder", "ladder", false, true, false, false, 0, 2},
        {"farmland", "farmland", "dirt", "dirt", true, false, false, false, 0, 3},
        {"end_portal_frame", "end_portal_frame_top", "end_portal_frame_side", "end_stone", true, false, false, true, 7, 12},
        {"end_portal_frame_eye", "end_portal_frame_eye", "end_portal_frame_side", "end_stone", true, false, false, true, 15, 12},
        {"rail", "rail", "rail", "rail", false, true, false, false, 0, 2},
    };
    if(id >= B_COUNT) return infos[0];
    return infos[id];
}

enum ItemId : u16 {
    I_NONE=0,
    // blocks as items mirror BlockId for simplicity in 1..255
    I_STICK = 300,
    I_COAL, I_COPPER_INGOT, I_IRON_INGOT, I_GOLD_INGOT, I_DIAMOND, I_EMERALD,
    I_WOOD_PICKAXE, I_STONE_PICKAXE, I_IRON_PICKAXE, I_DIAMOND_PICKAXE,
    I_WOOD_AXE, I_STONE_AXE, I_IRON_AXE, I_DIAMOND_AXE,
    I_WOOD_SWORD, I_STONE_SWORD, I_IRON_SWORD, I_DIAMOND_SWORD,
    I_WOOD_SHOVEL, I_STONE_SHOVEL, I_IRON_SHOVEL, I_DIAMOND_SHOVEL,
    I_APPLE, I_BREAD, I_RAW_MEAT, I_COOKED_MEAT, I_WHEAT_SEEDS, I_WHEAT_ITEM,
    I_TORCH,
    I_HELMET_IRON, I_CHEST_IRON, I_LEGS_IRON, I_BOOTS_IRON,
    I_HELMET_DIAMOND, I_CHEST_DIAMOND, I_LEGS_DIAMOND, I_BOOTS_DIAMOND,
    I_NETHERITE_SCRAP, I_NETHERITE_INGOT,
    I_HELMET_NETHERITE, I_CHEST_NETHERITE, I_LEGS_NETHERITE, I_BOOTS_NETHERITE,
    // Portals, tools and Nether/End loot (appended).
    I_FLINT, I_BUCKET, I_WATER_BUCKET, I_LAVA_BUCKET, I_FLINT_AND_STEEL,
    I_ENDER_PEARL, I_ENDER_EYE, I_BLAZE_ROD, I_BLAZE_POWDER,
    I_NETHER_WART, I_GLOWSTONE_DUST, I_QUARTZ, I_CHARCOAL,
    // Animal loot (appended, keeps existing item IDs stable).
    I_PORKCHOP, I_MUTTON, I_LEATHER,
    I_COUNT
};

struct ItemStack { u16 id = I_NONE; u8 count = 0; u16 dmg = 0; };

struct ItemInfo { const char* name; const char* tex; int maxStack; bool isBlock; u8 placeBlock; int food=0; int attack=1; int toolPower=0; };
inline ItemInfo itemInfo(u16 id){
    if(id > 0 && id < B_COUNT) {
        const auto& b = blockInfo((BlockId)id);
        return {b.name, b.texSide[0]?b.texSide:b.texTop, 64, true, (u8)id, 0, 1, 0};
    }
    static std::unordered_map<u16, ItemInfo> m;
    if(m.empty()){
        m[I_STICK]={"stick","stick",64,false,0};
        m[I_COAL]={"coal","coal",64,false,0};
        m[I_COPPER_INGOT]={"copper_ingot","copper_ingot",64,false,0};
        m[I_IRON_INGOT]={"iron_ingot","iron_ingot",64,false,0};
        m[I_GOLD_INGOT]={"gold_ingot","gold_ingot",64,false,0};
        m[I_DIAMOND]={"diamond","diamond",64,false,0};
        m[I_EMERALD]={"emerald","emerald",64,false,0};
        m[I_WOOD_PICKAXE]={"wooden_pickaxe","wooden_pickaxe",1,false,0,0,2,2};
        m[I_STONE_PICKAXE]={"stone_pickaxe","stone_pickaxe",1,false,0,0,3,3};
        m[I_IRON_PICKAXE]={"iron_pickaxe","iron_pickaxe",1,false,0,0,4,4};
        m[I_DIAMOND_PICKAXE]={"diamond_pickaxe","diamond_pickaxe",1,false,0,0,5,5};
        m[I_WOOD_AXE]={"wooden_axe","wooden_axe",1,false,0,0,3,2};
        m[I_STONE_AXE]={"stone_axe","stone_axe",1,false,0,0,4,3};
        m[I_IRON_AXE]={"iron_axe","iron_axe",1,false,0,0,5,4};
        m[I_DIAMOND_AXE]={"diamond_axe","diamond_axe",1,false,0,0,6,5};
        m[I_WOOD_SWORD]={"wooden_sword","wooden_sword",1,false,0,0,4,1};
        m[I_STONE_SWORD]={"stone_sword","stone_sword",1,false,0,0,5,1};
        m[I_IRON_SWORD]={"iron_sword","iron_sword",1,false,0,0,6,1};
        m[I_DIAMOND_SWORD]={"diamond_sword","diamond_sword",1,false,0,0,7,1};
        m[I_WOOD_SHOVEL]={"wooden_shovel","wooden_shovel",1,false,0,0,2,2};
        m[I_STONE_SHOVEL]={"stone_shovel","stone_shovel",1,false,0,0,3,3};
        m[I_IRON_SHOVEL]={"iron_shovel","iron_shovel",1,false,0,0,4,4};
        m[I_DIAMOND_SHOVEL]={"diamond_shovel","diamond_shovel",1,false,0,0,5,5};
        m[I_APPLE]={"apple","apple",64,false,0,4,1,0};
        m[I_BREAD]={"bread","bread",64,false,0,5,1,0};
        m[I_RAW_MEAT]={"beef","beef",64,false,0,3,1,0};
        m[I_COOKED_MEAT]={"cooked_beef","cooked_beef",64,false,0,8,1,0};
        m[I_WHEAT_SEEDS]={"wheat_seeds","wheat_seeds",64,false,B_WHEAT0,0,1,0};
        m[I_WHEAT_ITEM]={"wheat","wheat",64,false,0};
        m[I_TORCH]={"torch","torch",64,true,B_TORCH};
        m[I_HELMET_IRON]={"iron_helmet","iron_helmet",1,false,0};
        m[I_CHEST_IRON]={"iron_chestplate","iron_chestplate",1,false,0};
        m[I_LEGS_IRON]={"iron_leggings","iron_leggings",1,false,0};
        m[I_BOOTS_IRON]={"iron_boots","iron_boots",1,false,0};
        m[I_HELMET_DIAMOND]={"diamond_helmet","diamond_helmet",1,false,0};
        m[I_CHEST_DIAMOND]={"diamond_chestplate","diamond_chestplate",1,false,0};
        m[I_LEGS_DIAMOND]={"diamond_leggings","diamond_leggings",1,false,0};
        m[I_BOOTS_DIAMOND]={"diamond_boots","diamond_boots",1,false,0};
        m[I_NETHERITE_SCRAP]={"netherite_scrap","netherite_scrap",64,false,0};
        m[I_NETHERITE_INGOT]={"netherite_ingot","netherite_ingot",64,false,0};
        m[I_HELMET_NETHERITE]={"netherite_helmet","netherite_helmet",1,false,0};
        m[I_CHEST_NETHERITE]={"netherite_chestplate","netherite_chestplate",1,false,0};
        m[I_LEGS_NETHERITE]={"netherite_leggings","netherite_leggings",1,false,0};
        m[I_BOOTS_NETHERITE]={"netherite_boots","netherite_boots",1,false,0};
        m[I_FLINT]={"flint","flint",64,false,0};
        m[I_BUCKET]={"bucket","bucket",16,false,0};
        m[I_WATER_BUCKET]={"water_bucket","water_bucket",1,false,0};
        m[I_LAVA_BUCKET]={"lava_bucket","lava_bucket",1,false,0};
        m[I_FLINT_AND_STEEL]={"flint_and_steel","flint_and_steel",1,false,0};
        m[I_ENDER_PEARL]={"ender_pearl","ender_pearl",16,false,0};
        m[I_ENDER_EYE]={"ender_eye","ender_eye",16,false,0};
        m[I_BLAZE_ROD]={"blaze_rod","blaze_rod",16,false,0};
        m[I_BLAZE_POWDER]={"blaze_powder","blaze_powder",64,false,0};
        m[I_NETHER_WART]={"nether_wart","nether_wart",64,false,0};
        m[I_GLOWSTONE_DUST]={"glowstone_dust","glowstone_dust",64,false,0};
        m[I_QUARTZ]={"quartz","quartz",64,false,0};
        m[I_CHARCOAL]={"charcoal","charcoal",64,false,0};
        m[I_PORKCHOP]={"porkchop","porkchop",64,false,0,3,1,0};
        m[I_MUTTON]={"mutton","mutton",64,false,0,3,1,0};
        m[I_LEATHER]={"leather","leather",64,false,0};
    }
    auto it=m.find(id); if(it!=m.end()) return it->second;
    static ItemInfo unk{"unknown","barrier",64,false,0}; return unk;
}

struct AABB { float minx,miny,minz,maxx,maxy,maxz; };

inline bool aabbIntersects(const AABB&a,const AABB&b){
    return (a.minx < b.maxx && a.maxx > b.minx && a.miny < b.maxy && a.maxy > b.miny && a.minz < b.maxz && a.maxz > b.minz);
}