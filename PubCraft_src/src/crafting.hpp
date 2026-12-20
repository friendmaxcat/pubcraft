#pragma once

#include "common.hpp"
#include <utility>

// Header-only crafting / smelting data and matching helpers.
namespace crafting {

struct Recipe {
    std::string name;
    std::vector<std::string> pattern; // shaped rows, e.g. {"XX","XX"}; empty for shapeless
    std::unordered_map<char,u16> keys;
    std::vector<std::pair<u16,int>> ingredients; // used when shapeless
    u16 result=I_NONE;
    u8 count=1;
    bool shapeless=false;
};

struct CraftMatch { bool found=false; int recipe=-1; u16 result=I_NONE; u8 count=0; };

namespace detail {

inline u16 cellId(const ItemStack& s){ return s.count>0 ? s.id : (u16)I_NONE; }

inline Recipe shaped(const std::string& name, std::vector<std::string> pattern,
                     std::unordered_map<char,u16> keys, u16 result, u8 count=1){
    Recipe r;
    r.name=name; r.pattern=std::move(pattern); r.keys=std::move(keys);
    r.result=result; r.count=count; r.shapeless=false;
    return r;
}

inline Recipe shapeless(const std::string& name, std::vector<std::pair<u16,int>> ingredients,
                        u16 result, u8 count=1){
    Recipe r;
    r.name=name; r.ingredients=std::move(ingredients);
    r.result=result; r.count=count; r.shapeless=true;
    return r;
}

// Pattern cells not present in 'keys' (e.g. ' ') are treated as empty.
inline char patternChar(const Recipe& r, int x, int y){
    if(y<0 || y>=(int)r.pattern.size()) return ' ';
    const std::string& row = r.pattern[y];
    if(x<0 || x>=(int)row.size()) return ' ';
    return row[x];
}

inline bool patternUsed(const Recipe& r, int x, int y){
    return r.keys.find(patternChar(r,x,y)) != r.keys.end();
}

inline u16 patternId(const Recipe& r, int x, int y){
    auto it = r.keys.find(patternChar(r,x,y));
    return it==r.keys.end() ? (u16)I_NONE : it->second;
}

inline bool patternBounds(const Recipe& r, int& minX,int& minY,int& maxX,int& maxY){
    int w=0;
    for(const std::string& row : r.pattern) w = std::max(w, (int)row.size());
    bool any=false; minX=w; minY=(int)r.pattern.size(); maxX=-1; maxY=-1;
    for(int y=0; y<(int)r.pattern.size(); y++){
        for(int x=0; x<w; x++){
            if(patternUsed(r,x,y)){
                any=true;
                minX=std::min(minX,x); maxX=std::max(maxX,x);
                minY=std::min(minY,y); maxY=std::max(maxY,y);
            }
        }
    }
    return any;
}

inline bool gridBounds(const ItemStack* grid, int gw, int gh, int fullW,
                       int& minX,int& minY,int& maxX,int& maxY){
    bool any=false; minX=gw; minY=gh; maxX=-1; maxY=-1;
    for(int y=0; y<gh; y++){
        for(int x=0; x<gw; x++){
            if(cellId(grid[y*fullW+x])!=I_NONE){
                any=true;
                minX=std::min(minX,x); maxX=std::max(maxX,x);
                minY=std::min(minY,y); maxY=std::max(maxY,y);
            }
        }
    }
    return any;
}

inline bool matchShaped(const Recipe& r, const ItemStack* grid, int gw, int gh, int fullW){
    int gminX,gminY,gmaxX,gmaxY,pminX,pminY,pmaxX,pmaxY;
    if(!gridBounds(grid,gw,gh,fullW,gminX,gminY,gmaxX,gmaxY)) return false;
    if(!patternBounds(r,pminX,pminY,pmaxX,pmaxY)) return false;
    const int w = gmaxX-gminX+1, h = gmaxY-gminY+1;
    const int pw = pmaxX-pminX+1, ph = pmaxY-pminY+1;
    if(w!=pw || h!=ph) return false;
    for(int dy=0; dy<h; dy++){
        for(int dx=0; dx<w; dx++){
            const u16 got  = cellId(grid[(gminY+dy)*fullW + (gminX+dx)]);
            const u16 want = patternId(r,pminX+dx,pminY+dy);
            if(got!=want) return false;
        }
    }
    return true;
}

inline bool matchShapeless(const Recipe& r, const ItemStack* grid, int gw, int gh, int fullW){
    std::unordered_map<u16,int> have;
    for(int y=0; y<gh; y++){
        for(int x=0; x<gw; x++){
            const u16 id = cellId(grid[y*fullW+x]);
            if(id!=I_NONE) have[id]++;
        }
    }
    std::unordered_map<u16,int> need;
    for(const std::pair<u16,int>& in : r.ingredients) need[in.first] += in.second;
    return have==need;
}

inline bool matches(const Recipe& r, const ItemStack* grid, int gw, int gh, int fullW){
    if(r.shapeless) return matchShapeless(r,grid,gw,gh,fullW);
    if(r.pattern.empty()) return false;
    return matchShaped(r,grid,gw,gh,fullW);
}

inline void addTools(std::vector<Recipe>& out, const std::string& mat, u16 head,
                     u16 pick, u16 axe, u16 sword, u16 shovel){
    const std::unordered_map<char,u16> keys{{'M',head},{'S',(u16)I_STICK}};
    out.push_back(shaped(mat+" Pickaxe", {"MMM"," S "," S "}, keys, pick));
    out.push_back(shaped(mat+" Axe",     {"MM","MS"," S"},    keys, axe));
    out.push_back(shaped(mat+" Sword",   {"M","M","S"},       keys, sword));
    out.push_back(shaped(mat+" Shovel",  {"M","S","S"},       keys, shovel));
}

inline std::vector<Recipe> makeRecipes(){
    std::vector<Recipe> r;
    r.reserve(64);

    // One log of any of the four tree types -> four matching planks.
    r.push_back(shapeless("Oak Planks",   {{(u16)B_OAK_LOG,1}},   (u16)B_OAK_PLANKS,   4));
    r.push_back(shapeless("Spruce Planks",{{(u16)B_SPRUCE_LOG,1}},(u16)B_SPRUCE_PLANKS,4));
    r.push_back(shapeless("Birch Planks", {{(u16)B_BIRCH_LOG,1}}, (u16)B_BIRCH_PLANKS, 4));
    r.push_back(shapeless("Acacia Planks",{{(u16)B_ACACIA_LOG,1}},(u16)B_ACACIA_PLANKS,4));

    // Basic shaped recipes.
    r.push_back(shaped("Sticks",         {"P","P"},       {{'P',(u16)B_OAK_PLANKS}}, (u16)I_STICK, 4));
    r.push_back(shaped("Crafting Table", {"PP","PP"},     {{'P',(u16)B_OAK_PLANKS}}, (u16)B_CRAFTING_TABLE));
    r.push_back(shaped("Chest",          {"PPP","P P","PPP"},{{'P',(u16)B_OAK_PLANKS}}, (u16)B_CHEST));
    r.push_back(shaped("Furnace",        {"CCC","C C","CCC"},{{'C',(u16)B_COBBLE}},     (u16)B_FURNACE));

    // Tools, buckets, ladders and other shaped items.
    r.push_back(shaped("Torches",        {"C","S"},       {{'C',(u16)I_COAL},{'S',(u16)I_STICK}}, (u16)I_TORCH, 4));
    r.push_back(shaped("Bucket",         {"I I","III"},   {{'I',(u16)I_IRON_INGOT}}, (u16)I_BUCKET));
    r.push_back(shaped("Flint and Steel",{"F","I"},       {{'F',(u16)I_FLINT},{'I',(u16)I_IRON_INGOT}}, (u16)I_FLINT_AND_STEEL));
    r.push_back(shaped("Ladder",         {"SS","SS","SS"},{{'S',(u16)I_STICK}}, (u16)B_LADDER, 3));
    r.push_back(shaped("Rails",          {"I I","ISI","I I"},{{'I',(u16)I_IRON_INGOT},{'S',(u16)I_STICK}}, (u16)B_RAIL, 16));

    // Nine ingots/gems -> one block, and one block -> nine of its component.
    r.push_back(shaped("Iron Block",   {"III","III","III"},{{'I',(u16)I_IRON_INGOT}}, (u16)B_IRON_BLOCK));
    r.push_back(shapeless("Iron Ingot", {{(u16)B_IRON_BLOCK,1}},    (u16)I_IRON_INGOT, 9));
    r.push_back(shaped("Diamond Block",{"DDD","DDD","DDD"},{{'D',(u16)I_DIAMOND}},    (u16)B_DIAMOND_BLOCK));
    r.push_back(shapeless("Diamond",    {{(u16)B_DIAMOND_BLOCK,1}}, (u16)I_DIAMOND, 9));
    r.push_back(shaped("Gold Block",   {"GGG","GGG","GGG"},{{'G',(u16)I_GOLD_INGOT}}, (u16)B_GOLD_BLOCK));
    r.push_back(shapeless("Gold Ingot", {{(u16)B_GOLD_BLOCK,1}},    (u16)I_GOLD_INGOT, 9));
    r.push_back(shaped("Coal Block",   {"CCC","CCC","CCC"},{{'C',(u16)I_COAL}},      (u16)B_COAL_BLOCK));
    r.push_back(shapeless("Coal",      {{(u16)B_COAL_BLOCK,1}},    (u16)I_COAL, 9));

    // Miscellaneous shapeless recipes.
    r.push_back(shapeless("Glowstone",   {{(u16)I_GLOWSTONE_DUST,4}}, (u16)B_GLOWSTONE));
    r.push_back(shapeless("Nether Brick",{{(u16)B_NETHERRACK,4}},     (u16)B_NETHER_BRICK));
    r.push_back(shapeless("Quartz Block",{{(u16)I_QUARTZ,4}},         (u16)B_QUARTZ_BLOCK));
    r.push_back(shapeless("Bread",       {{(u16)I_WHEAT_ITEM,3}},     (u16)I_BREAD));
    r.push_back(shapeless("Eye of Ender",{{(u16)I_ENDER_PEARL,1},{(u16)I_BLAZE_ROD,1}}, (u16)I_ENDER_EYE));

    // Full tool sets; wood tools use oak planks as the head material.
    addTools(r,"Wood",   (u16)B_OAK_PLANKS,(u16)I_WOOD_PICKAXE,  (u16)I_WOOD_AXE,  (u16)I_WOOD_SWORD,  (u16)I_WOOD_SHOVEL);
    addTools(r,"Stone",  (u16)B_COBBLE,    (u16)I_STONE_PICKAXE, (u16)I_STONE_AXE, (u16)I_STONE_SWORD, (u16)I_STONE_SHOVEL);
    addTools(r,"Iron",   (u16)I_IRON_INGOT,(u16)I_IRON_PICKAXE,  (u16)I_IRON_AXE,  (u16)I_IRON_SWORD,  (u16)I_IRON_SHOVEL);
    addTools(r,"Diamond",(u16)I_DIAMOND,   (u16)I_DIAMOND_PICKAXE,(u16)I_DIAMOND_AXE,(u16)I_DIAMOND_SWORD,(u16)I_DIAMOND_SHOVEL);

    return r;
}

} // namespace detail

inline const std::vector<Recipe>& allRecipes(){
    static const std::vector<Recipe> recipes = detail::makeRecipes();
    return recipes;
}

inline CraftMatch findRecipe(const ItemStack* grid, int gridW, int gridH, bool allow3x3){
    CraftMatch miss;
    if(!grid || gridW<=0 || gridH<=0) return miss;
    const int gw = allow3x3 ? gridW : std::min(gridW,2);
    const int gh = allow3x3 ? gridH : std::min(gridH,2);
    const std::vector<Recipe>& recipes = allRecipes();
    for(int i=0; i<(int)recipes.size(); i++){
        if(detail::matches(recipes[i],grid,gw,gh,gridW)){
            CraftMatch m;
            m.found=true; m.recipe=i; m.result=recipes[i].result; m.count=recipes[i].count;
            return m;
        }
    }
    return miss;
}

inline void consumeRecipe(ItemStack* grid, int gridW, int gridH, const CraftMatch& m){
    if(!grid || !m.found || gridW<=0 || gridH<=0) return;
    const int n = gridW*gridH;
    for(int i=0; i<n; i++){
        ItemStack& s = grid[i];
        if(s.id==I_NONE || s.count==0) continue;
        if(s.count>1) s.count--;
        else { s.id=I_NONE; s.count=0; s.dmg=0; }
    }
}

inline bool smeltResult(u16 input, u16& output, u8& count){
    switch(input){
        case B_COAL_ORE:    output=(u16)I_COAL;         break;
        case B_COPPER_ORE:  output=(u16)I_COPPER_INGOT; break;
        case B_IRON_ORE:    output=(u16)I_IRON_INGOT;   break;
        case B_GOLD_ORE:    output=(u16)I_GOLD_INGOT;   break;
        case B_DIAMOND_ORE: output=(u16)I_DIAMOND;      break;
        case B_EMERALD_ORE: output=(u16)I_EMERALD;      break;
        case B_SAND:        output=(u16)B_GLASS;        break;
        case B_COBBLE:      output=(u16)B_STONE;        break;
        case I_RAW_MEAT:    output=(u16)I_COOKED_MEAT;  break;
        case B_OAK_LOG: case B_SPRUCE_LOG: case B_BIRCH_LOG: case B_ACACIA_LOG:
                        output=(u16)I_CHARCOAL; break;
        case B_NETHERRACK:  output=(u16)B_NETHER_BRICK; break;
        case B_QUARTZ_ORE:  output=(u16)I_QUARTZ;      break;
        case B_GLOWSTONE:   output=(u16)I_GLOWSTONE_DUST; count=4; break;
        default: return false;
    }
    count=1;
    return true;
}

inline float fuelSeconds(u16 id){
    switch(id){
        case I_COAL: case I_CHARCOAL: return 80.0f;
        case B_COAL_BLOCK: return 800.0f;
        case I_STICK: return 5.0f;
        case B_OAK_PLANKS: case B_SPRUCE_PLANKS: case B_BIRCH_PLANKS: case B_ACACIA_PLANKS:
        case B_OAK_LOG: case B_SPRUCE_LOG: case B_BIRCH_LOG: case B_ACACIA_LOG: return 15.0f;
        default: return 0.0f;
    }
}

} // namespace crafting
