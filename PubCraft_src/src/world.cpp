#include "world.hpp"

static inline float fade(float t){ return t*t*t*(t*(t*6-15)+10); }
static inline float grad(int hash, float x,float y,float z){
    int h = hash & 15;
    float u = h<8?x:y;
    float v = h<4?y:(h==12||h==14?x:z);
    return (((h&1)?-u:u) + (((h&2)?-v:v)));
}
static int pperm(int i, u32 seed){
    uint32_t n = hash32((uint32_t)i ^ seed);
    return n & 255;
}
static float noise3(float x,float y,float z, u32 seed){
    int X = (int)floorf(x) & 255;
    int Y = (int)floorf(y) & 255;
    int Z = (int)floorf(z) & 255;
    x -= floorf(x); y -= floorf(y); z -= floorf(z);
    float u=fade(x), v=fade(y), w=fade(z);
    auto P=[&](int idx){ return pperm(idx, seed); };
    int A = P(X)+Y, AA=P(A)+Z, AB=P(A+1)+Z;
    int B = P(X+1)+Y, BA=P(B)+Z, BB=P(B+1)+Z;
    float res = lerp(
        lerp(lerp(grad(P(AA), x, y, z),     grad(P(BA), x-1, y, z), u),
             lerp(grad(P(AB), x, y-1, z),   grad(P(BB), x-1, y-1, z), u), v),
        lerp(lerp(grad(P(AA+1), x, y, z-1), grad(P(BA+1), x-1, y, z-1), u),
             lerp(grad(P(AB+1), x, y-1, z-1), grad(P(BB+1), x-1, y-1, z-1), u), v), w);
    return (res + 1.0f) * 0.5f; // 0..1
}
static float fbm2(float x,float z, u32 seed, int oct=4, float lac=2.0f, float gain=0.5f){
    float amp=1, freq=1, sum=0, norm=0;
    for(int i=0;i<oct;i++){ sum += amp * noise3(x*freq, 0.123f*i, z*freq, seed+i*101); norm += amp; amp*=gain; freq*=lac; }
    return sum / (norm>0?norm:1);
}

static int floorDiv(int a,int b){ int q=a/b; if(a%b<0) --q; return q; }

// The pure terrain height (the y coordinate of the first air block above the
// surface).  Villages use the same function to pick a sensible site before
// any chunk has been generated.
static int naturalHeightAt(int wx,int wz,u32 seed){
    float h = fbm2(wx*0.01f, wz*0.01f, seed, 5, 2.0f, 0.5f);
    float m = fbm2(wx*0.003f + 100, wz*0.003f + 100, seed^0x55aa, 3);
    int height = 35 + (int)(h*35.0f + m*18.0f);
    if(height < 20) height = 20;
    if(height > CHUNK_H-10) height = CHUNK_H-10;
    return height;
}

// ---------------------------------------------------------------------------
// Biomes.  Temperature/humidity are smooth per-world noise fields; height has
// the final say for mountains so mountain ranges cut across every climate.
// ---------------------------------------------------------------------------
enum class Biome : u8 {
    Plains, Forest, BirchForest, Taiga, SnowyTundra,
    Desert, Savanna, Swamp, Badlands, Mountains
};

static float stretched(float v){ return clampf((v-0.5f)*1.9f + 0.5f, 0.0f, 1.0f); }

static Biome biomeAt(int wx,int wz,int height,u32 seed){
    float temp = stretched(fbm2(wx*0.0022f+11.0f, wz*0.0022f-7.0f, seed^0xB10C5u, 4));
    float humid = stretched(fbm2(wx*0.0026f-31.0f, wz*0.0026f+19.0f, seed^0x51A4Du, 4));
    float var = stretched(fbm2(wx*0.0017f+73.0f, wz*0.0017f+41.0f, seed^0xC0FFu, 3));
    if(height > 82) return Biome::Mountains;
    if(temp < 0.24f) return Biome::SnowyTundra;
    if(temp < 0.39f) return Biome::Taiga;
    if(temp > 0.66f && humid < 0.36f) return Biome::Desert;
    if(temp > 0.62f && humid < 0.55f) return (var > 0.62f) ? Biome::Badlands : Biome::Savanna;
    if(var > 0.70f && humid < 0.45f) return Biome::Badlands;
    if(humid > 0.68f && temp > 0.42f) return Biome::Swamp;
    if(humid > 0.53f) return (var > 0.56f) ? Biome::BirchForest : Biome::Forest;
    return Biome::Plains;
}

static const char* biomeName(Biome b){
    switch(b){
    case Biome::Forest: return "Forest";
    case Biome::BirchForest: return "Birch Forest";
    case Biome::Taiga: return "Taiga";
    case Biome::SnowyTundra: return "Snowy Tundra";
    case Biome::Desert: return "Desert";
    case Biome::Savanna: return "Savanna";
    case Biome::Swamp: return "Swamp";
    case Biome::Badlands: return "Badlands";
    case Biome::Mountains: return "Mountains";
    default: return "Plains";
    }
}

static u8 badlandsBlock(int y){
    int band = ((y%18)+18)%18;
    if(band < 4) return (u8)B_ORANGE_TERRACOTTA;
    if(band < 8) return (u8)B_RED_TERRACOTTA;
    if(band < 12) return (u8)B_YELLOW_TERRACOTTA;
    return (u8)B_RED_TERRACOTTA;
}

const char* World::biomeNameAt(int x,int z) const {
    if(dim==Dimension::Nether) return "Nether";
    if(dim==Dimension::End) return "The End";
    return biomeName(biomeAt(x,z,naturalHeightAt(x,z,seed),seed));
}

static const int VILLAGE_REGION_CHUNKS = 12;
static const int VILLAGE_WATER_LEVEL = 48;
static const int VILLAGE_CORE_RADIUS = 34;
static const int VILLAGE_RADIUS = 58;

bool World::villageForRegion(int rx,int rz,Village& out) const {
    u32 h = hash32((u32)rx*73856093u ^ (u32)rz*19349663u ^ seed ^ 0x56A11A6Eu);
    if((h % 3u) != 0u) return false;
    // Keep the whole village away from the region border so a chunk only has
    // to consult its own region (and houses are never cut by region edges).
    int ocx = rx*VILLAGE_REGION_CHUNKS + 4 + (int)((h>>8) % 4u);
    int ocz = rz*VILLAGE_REGION_CHUNKS + 4 + (int)((h>>16) % 4u);
    int cx = ocx*CHUNK_SIZE + CHUNK_SIZE/2;
    int cz = ocz*CHUNK_SIZE + CHUNK_SIZE/2;
    int ground = naturalHeightAt(cx,cz,seed);
    if(ground < VILLAGE_WATER_LEVEL+2 || ground > 86) return false;
    // Require dry, not-too-steep land around the site.  The samples use the
    // pure noise height, so this decision is independent of loaded chunks.
    int mn = 1000, mx = 0;
    for(int i=0;i<8;i++){
        float a = (float)i * (PI/4.0f);
        int hh = naturalHeightAt(cx + (int)(cosf(a)*18.0f), cz + (int)(sinf(a)*18.0f), seed);
        mn = std::min(mn,hh); mx = std::max(mx,hh);
    }
    if(mn <= VILLAGE_WATER_LEVEL+1) return false;
    if(mx - mn > 24) return false;
    out.x = cx; out.z = cz; out.radius = VILLAGE_RADIUS; out.height = ground;
    return true;
}

void World::rediscoverVillages(){
    villages.clear();
    for(auto &kv : chunks){
        const Chunk& ch = kv.second;
        if(!ch.generated || ch.dim != Dimension::Overworld) continue;
        int rx = floorDiv(ch.cx, VILLAGE_REGION_CHUNKS);
        int rz = floorDiv(ch.cz, VILLAGE_REGION_CHUNKS);
        Village v;
        if(!villageForRegion(rx,rz,v)) continue;
        bool known = false;
        for(auto &old : villages) if(old.x==v.x && old.z==v.z){ known=true; break; }
        if(!known) villages.push_back(v);
    }
}

Chunk& World::ensureChunk(int cx,int cz){
    i64 k = key(cx,cz,dim);
    auto it = chunks.find(k);
    if(it==chunks.end()){
        Chunk c; c.cx=cx; c.cz=cz; c.dim=dim;
        auto [it2,ok] = chunks.emplace(k, std::move(c));
        return it2->second;
    }
    return it->second;
}
Chunk* World::getChunk(int cx,int cz){
    auto it = chunks.find(key(cx,cz,dim));
    if(it==chunks.end()) return nullptr;
    return &it->second;
}
const Chunk* World::getChunk(int cx,int cz) const {
    auto it = chunks.find(key(cx,cz,dim));
    if(it==chunks.end()) return nullptr;
    return &it->second;
}
bool World::inBounds(int, int y, int) const { return y>=0 && y<CHUNK_H; }

u8 World::get(int x,int y,int z) const {
    if(y<0 || y>=CHUNK_H) return B_AIR;
    int cx = (x>=0 ? x/CHUNK_SIZE : (x - (CHUNK_SIZE-1))/CHUNK_SIZE);
    int cz = (z>=0 ? z/CHUNK_SIZE : (z - (CHUNK_SIZE-1))/CHUNK_SIZE);
    const Chunk* c = getChunk(cx,cz);
    if(!c || !c->generated) return B_AIR;
    int lx = x - cx*CHUNK_SIZE;
    int lz = z - cz*CHUNK_SIZE;
    if(lx<0||lx>=CHUNK_SIZE||lz<0||lz>=CHUNK_SIZE) return B_AIR;
    return c->at(lx,y,lz);
}
void World::set(int x,int y,int z, u8 id){
    if(y<0 || y>=CHUNK_H) return;
    int cx = (x>=0 ? x/CHUNK_SIZE : (x - (CHUNK_SIZE-1))/CHUNK_SIZE);
    int cz = (z>=0 ? z/CHUNK_SIZE : (z - (CHUNK_SIZE-1))/CHUNK_SIZE);
    Chunk& c = ensureChunk(cx,cz);
    if(!c.generated) generateChunk(c);
    int lx = x - cx*CHUNK_SIZE;
    int lz = z - cz*CHUNK_SIZE;
    if(lx<0||lx>=CHUNK_SIZE||lz<0||lz>=CHUNK_SIZE) return;
    c.at(lx,y,lz)=id;
    c.dirty=true;
    c.modified=true;
    // Border blocks are culled against the neighbouring chunk, so its cached
    // mesh became stale as well.
    if(lx==0){ Chunk* n=getChunk(cx-1,cz); if(n) n->dirty=true; }
    if(lx==CHUNK_SIZE-1){ Chunk* n=getChunk(cx+1,cz); if(n) n->dirty=true; }
    if(lz==0){ Chunk* n=getChunk(cx,cz-1); if(n) n->dirty=true; }
    if(lz==CHUNK_SIZE-1){ Chunk* n=getChunk(cx,cz+1); if(n) n->dirty=true; }
}

int World::heightAt(int x,int z) const {
    for(int y=CHUNK_H-2;y>0;y--){
        u8 b=get(x,y,z);
        if(b==B_AIR || b==B_WATER || b==B_LAVA || b==B_TORCH) continue;
        if(blockInfo((BlockId)b).foliage) continue;
        return y;
    }
    return 40;
}

static bool isOreSpot(int x,int y,int z,u32 seed,u32 salt,int chance){
    uint32_t h = hash32((uint32_t)x*73856093u ^ (uint32_t)y*19349663u ^ (uint32_t)z*83492791u ^ seed ^ salt);
    return (h % chance) == 0;
}

// ---------------------------------------------------------------------------
// Chest loot.  A chest's contents are derived from its coordinates once and
// then kept in World::chests, so opening/closing and reloading never rerolls
// the same container.
// ---------------------------------------------------------------------------
static std::array<ItemStack,9> makeChestLoot(u32 seed,int x,int y,int z){
    std::array<ItemStack,9> out{};
    u32 h = hash32((u32)x*73856093u ^ (u32)y*19349663u ^ (u32)z*83492791u ^ seed ^ 0xC1057u);
    auto place=[&](u16 id,int count,int hint){
        int max = std::max(1,itemInfo(id).maxStack);
        count = clampi(count,1,max);
        if(id==I_NONE || count<=0) return;
        int start = ((hint%9)+9)%9;
        for(int k=0;k<9;k++){
            ItemStack& s = out[(start+k)%9];
            if(s.id==I_NONE){ s={id,(u8)count,0}; return; }
            if(s.id==id){ s.count=(u8)std::min(max,(int)s.count+count); return; }
        }
    };
    place(I_BREAD,       1+(int)(h%3),            (int)(h>>3));
    place(I_APPLE,       1+(int)((h>>5)&1),       (int)(h>>7));
    place(I_TORCH,       3+(int)((h>>9)&7),       (int)(h>>11));
    place(I_COAL,        1+(int)((h>>13)&7),      (int)(h>>17));
    place((h&1u)?I_RAW_MEAT:I_PORKCHOP, 1+(int)((h>>19)&3), (int)(h>>21));
    if(((h>>23)&3u)!=0u) place(I_IRON_INGOT, 1+(int)((h>>25)&3), (int)(h>>27));
    if(((h>>28)&3u)==0u) place(I_GOLD_INGOT, 1+(int)((h>>13)&1), (int)(h>>6));
    if(((h>>30)&3u)==0u) place(I_DIAMOND,   1, (int)(h>>2));
    if(((h>>17)&7u)==0u) place(I_ENDER_PEARL,1, (int)(h>>9));
    if(((h>>21)&3u)==0u) place(I_LEATHER,   1+(int)((h>>27)&1), (int)(h>>4));
    if(((h>>11)&15u)==0u) place(I_IRON_SWORD,1, (int)(h>>15));
    return out;
}

std::array<ItemStack,9>& World::chestSlots(int x,int y,int z){
    i64 k = chestKey(x,y,z);
    auto it = chests.find(k);
    if(it!=chests.end()) return it->second.slots;
    ChestData data; data.slots = makeChestLoot(seed,x,y,z);
    return chests.emplace(k,std::move(data)).first->second.slots;
}

const std::array<ItemStack,9>* World::findChest(int x,int y,int z) const{
    auto it = chests.find(chestKey(x,y,z));
    return it==chests.end() ? nullptr : &it->second.slots;
}

// ---------------------------------------------------------------------------
// Deterministic village and dungeon generation
// ---------------------------------------------------------------------------

static int villageTerrainHeightAt(const World::Village& v,int wx,int wz,u32 seed){
    float dx=(float)(wx-v.x), dz=(float)(wz-v.z);
    float d=sqrtf(dx*dx+dz*dz);
    if(d <= (float)VILLAGE_CORE_RADIUS) return v.height;
    float w=1.0f-clampf((d-(float)VILLAGE_CORE_RADIUS)/(float)(VILLAGE_RADIUS-VILLAGE_CORE_RADIUS),0.0f,1.0f);
    w=w*w*(3.0f-2.0f*w);
    int natural=naturalHeightAt(wx,wz,seed);
    return (int)floorf((float)natural*(1.0f-w)+(float)v.height*w+0.5f);
}

template<class Put>
static void villageSupportRect(Put& put,const World::Village& v,int x0,int z0,int x1,int z1,int gy,u32 seed){
    for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++){
        int ground=std::max(1,villageTerrainHeightAt(v,x,z,seed));
        for(int y=ground;y<gy;y++) put(x,y,z,B_COBBLE);
    }
}

template<class Put>
static void villageRoad(Put& put,const World::Village& v,int x0,int z0,int x1,int z1,int gy,u32 seed){
    int steps=std::max(abs(x1-x0),abs(z1-z0));
    for(int i=0;i<=steps;i++){
        float t=steps?(float)i/(float)steps:0.0f;
        int x=(int)lroundf(lerp((float)x0,(float)x1,t));
        int z=(int)lroundf(lerp((float)z0,(float)z1,t));
        bool alongX=abs(x1-x0)>=abs(z1-z0);
        for(int w=-1;w<=1;w++){
            int px=x+(alongX?0:w), pz=z+(alongX?w:0);
            int ground=std::max(1,villageTerrainHeightAt(v,px,pz,seed));
            for(int y=ground;y<gy;y++) put(px,y,pz,B_COBBLE);
            put(px,gy-1,pz,(w==0?B_GRAVEL:B_COBBLE));
            put(px,gy,pz,B_AIR); put(px,gy+1,pz,B_AIR); put(px,gy+2,pz,B_AIR);
        }
    }
}

template<class Put>
static void villageHouse(Put& put,int hx,int hz,int halfW,int halfD,int gy,int doorSide,u32 style){
    int x0=hx-halfW,x1=hx+halfW,z0=hz-halfD,z1=hz+halfD;
    for(int y=gy;y<gy+12;y++) for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++) put(x,y,z,B_AIR);
    for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++) put(x,gy-1,z,(x==x0||x==x1||z==z0||z==z1)?B_COBBLE:B_OAK_PLANKS);
    u8 wall=(style%3u==0)?B_OAK_PLANKS:((style%3u==1)?B_COBBLE:B_BRICKS);
    for(int y=gy;y<gy+3;y++) for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++){
        if(x!=x0&&x!=x1&&z!=z0&&z!=z1) continue;
        put(x,y,z,(x==x0||x==x1)&&(z==z0||z==z1)?B_OAK_LOG:wall);
    }
    put(hx-2,gy+1,z0,B_GLASS); put(hx+2,gy+1,z0,B_GLASS);
    put(hx-2,gy+1,z1,B_GLASS); put(hx+2,gy+1,z1,B_GLASS);
    put(x0,gy+1,hz-2,B_GLASS); put(x0,gy+1,hz+2,B_GLASS);
    put(x1,gy+1,hz-2,B_GLASS); put(x1,gy+1,hz+2,B_GLASS);
    if(doorSide==0){put(hx,gy,z0,B_AIR);put(hx,gy+1,z0,B_AIR);}
    else if(doorSide==1){put(x1,gy,hz,B_AIR);put(x1,gy+1,hz,B_AIR);}
    else if(doorSide==2){put(hx,gy,z1,B_AIR);put(hx,gy+1,z1,B_AIR);}
    else {put(x0,gy,hz,B_AIR);put(x0,gy+1,hz,B_AIR);}
    put(hx,gy,z0+1,B_CHEST);
    switch(style%6u){
        case 0: put(x0+1,gy,z0+1,B_CRAFTING_TABLE); put(x1-1,gy,z1-1,B_CHEST); break;
        case 1: put(x0+1,gy,z0+1,B_FURNACE); put(x1-1,gy,z0+1,B_CRAFTING_TABLE); put(x1-1,gy,z1-1,B_CHEST); break;
        case 2: put(x0+1,gy,z1-1,B_BOOKSHELF); put(x1-1,gy,z1-1,B_BOOKSHELF); put(hx,gy,z0+1,B_CHEST); break;
        case 3: put(x0+1,gy,z0+1,B_CRAFTING_TABLE); put(x0+1,gy,z1-1,B_FURNACE); put(x1-1,gy,z0+1,B_BOOKSHELF); break;
        case 4: put(x1-1,gy,z0+1,B_FURNACE); put(x0+1,gy,z1-1,B_CHEST); put(x1-1,gy,z1-1,B_BOOKSHELF); break;
        default: put(x0+1,gy,z0+1,B_CHEST); put(x1-1,gy,z0+1,B_CRAFTING_TABLE); put(hx,gy,z1-1,B_FURNACE); break;
    }
    put(hx,gy+2,hz,B_TORCH);
    u8 roof=(style%3u==0)?B_OAK_PLANKS:((style%3u==1)?B_COBBLE:B_BRICKS);

    // A real pitched roof: the ridge runs along Z and both sides slope down
    // over X.  The old stepped solid slab looked like a misplaced stack of
    // blocks, especially on the wider houses.
    const int overhang=1;
    for(int x=x0-overhang; x<=x1+overhang; x++){
        int rise = halfW + overhang - abs(x-hx);
        if(rise<0) continue;
        int ry = gy+3+rise;
        for(int z=z0-overhang; z<=z1+overhang; z++){
            put(x,ry,z,roof);
            put(x,ry-1,z,roof);
        }
    }
    // Triangular gable walls under the slopes.
    for(int x=x0; x<=x1; x++){
        int rise = halfW + overhang - abs(x-hx);
        for(int y=gy+3; y<gy+3+rise; y++){
            put(x,y,z0,wall);
            put(x,y,z1,wall);
        }
    }
    // A small chimney so the houses read as homes rather than boxes.
    int chimX = (style&1u) ? x0+2 : x1-2;
    for(int y=gy+3; y<=gy+4+halfW/2; y++) put(chimX,y,hz,B_BRICKS);
}

template<class Put>
static void villageWorkshop(Put& put,int cx,int cz,int gy){
    int x0=cx-5,x1=cx+5,z0=cz-4,z1=cz+4;
    for(int y=gy;y<gy+8;y++) for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++) put(x,y,z,B_AIR);
    for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++) put(x,gy-1,z,B_COBBLE);
    for(int y=gy;y<gy+3;y++) for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++) if(x==x0||x==x1||z==z0||z==z1) put(x,y,z,(x==x0||x==x1)&&(z==z0||z==z1)?B_OAK_LOG:B_BRICKS);
    put(x0+1,gy+1,z0,B_GLASS); put(x1-1,gy+1,z0,B_GLASS);
    put(x0,gy+1,cz,B_GLASS); put(x1,gy+1,cz,B_GLASS);
    put(cx,gy,z1,B_AIR); put(cx,gy+1,z1,B_AIR);
    put(x0+1,gy,cz-1,B_CRAFTING_TABLE); put(cx,gy,cz-1,B_FURNACE);
    put(x1-1,gy,cz-1,B_CHEST); put(x0+1,gy,cz+2,B_BOOKSHELF); put(x1-1,gy,cz+2,B_BOOKSHELF);
    for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++) put(x,gy+3,z,B_OAK_PLANKS);
}

template<class Put>
static void villageFarm(Put& put,int fx,int fz,int gy,u32 style){
    const int hw=3,hd=3;
    for(int z=fz-hd;z<=fz+hd;z++) for(int x=fx-hw;x<=fx+hw;x++) put(x,gy,z,B_AIR);
    for(int dz=-hd;dz<=hd;dz++) for(int dx=-hw;dx<=hw;dx++){
        int x=fx+dx,z=fz+dz; bool border=dx==-hw||dx==hw||dz==-hd||dz==hd;
        if(border){put(x,gy-1,z,B_DIRT); if((abs(dx)==hw&&abs(dz)==hd)||(dx==0&&abs(dz)==hd)) put(x,gy,z,B_OAK_LOG);}
        else if(((dz+hd)%3)==1){put(x,gy-1,z,B_WATER);put(x,gy,z,B_AIR);}
        else {put(x,gy-1,z,B_DIRT);u32 r=hash32((u32)x*374761393u^(u32)z*668265263u^style);put(x,gy,z,(u8)(B_WHEAT0+(r>>4)%4u));}
    }
}

template<class Put>
static void villageWell(Put& put,int cx,int cz,int gy){
    for(int dz=-2;dz<=2;dz++) for(int dx=-2;dx<=2;dx++){
        int x=cx+dx,z=cz+dz;
        if(abs(dx)<=1&&abs(dz)<=1){put(x,gy-1,z,B_WATER);put(x,gy,z,B_AIR);put(x,gy+1,z,B_AIR);put(x,gy+2,z,B_AIR);}
        else {put(x,gy-1,z,B_COBBLE);put(x,gy,z,B_COBBLE);if(abs(dx)==2&&abs(dz)==2){put(x,gy+1,z,B_OAK_LOG);put(x,gy+2,z,B_OAK_LOG);}}
    }
    for(int dz=-2;dz<=2;dz++) for(int dx=-2;dx<=2;dx++) put(cx+dx,gy+3,cz+dz,B_OAK_PLANKS);
    for(int dz=-1;dz<=1;dz++) for(int dx=-1;dx<=1;dx++) put(cx+dx,gy+4,cz+dz,B_OAK_PLANKS);
}

struct VillagePlan { u32 houseStyle[6]{}; u32 farmStyle=0; };
static u32 nextVillageRand(u32& s){s=hash32(s+0x9e3779b9u);return s;}
static VillagePlan makeVillagePlan(const World::Village& v,u32 seed){
    VillagePlan p; u32 s=hash32((u32)v.x*374761393u^(u32)v.z*668265263u^seed^0x56A11A6Eu);
    for(int i=0;i<6;i++) p.houseStyle[i]=nextVillageRand(s)%6u;
    p.farmStyle=nextVillageRand(s); return p;
}

template<class Put>
static void buildVillage(Put& put,const World::Village& v,const VillagePlan& p,u32 seed){
    int cx=v.x,cz=v.z,gy=v.height;
    villageSupportRect(put,v,cx-7,cz-7,cx+7,cz+7,gy,seed);
    villageSupportRect(put,v,cx-28,cz-32,cx+28,cz+32,gy,seed);
    for(int dz=-5;dz<=5;dz++) for(int dx=-5;dx<=5;dx++) if(dx*dx+dz*dz<=25){
        int x=cx+dx,z=cz+dz; put(x,gy-1,z,abs(dx)<=2&&abs(dz)<=2?B_COBBLE:(((dx+dz)&1)?B_GRAVEL:B_COBBLE)); put(x,gy,z,B_AIR);
    }
    villageWell(put,cx,cz,gy);
    const int hx[6]={0,22,22,0,-22,-22};
    const int hz[6]={-27,-13,13,27,13,-13};
    const int hw[6]={5,4,4,5,4,4};
    const int hd[6]={4,4,4,4,4,4};
    const int side[6]={2,3,3,0,1,1};
    for(int i=0;i<6;i++){
        int doorX=cx+hx[i],doorZ=cz+hz[i];
        if(side[i]==0) doorZ-=hd[i]; else if(side[i]==1) doorX+=hw[i]; else if(side[i]==2) doorZ+=hd[i]; else doorX-=hw[i];
        villageRoad(put,v,cx,cz,doorX,doorZ,gy,seed);
    }
    villageRoad(put,v,cx,cz,cx+10,cz+4,gy,seed);
    villageSupportRect(put,v,cx+5,cz-5,cx+15,cz+5,gy,seed); villageWorkshop(put,cx+10,cz,gy);
    villageRoad(put,v,cx,cz,cx-11,cz-9,gy,seed);
    villageSupportRect(put,v,cx-15,cz-13,cx-7,cz-5,gy,seed); villageFarm(put,cx-11,cz-9,gy,p.farmStyle);
    villageRoad(put,v,cx,cz,cx-11,cz+9,gy,seed);
    villageSupportRect(put,v,cx-15,cz+5,cx-7,cz+13,gy,seed); villageFarm(put,cx-11,cz+9,gy,p.farmStyle^0x1234567u);
    for(int i=0;i<6;i++) villageHouse(put,cx+hx[i],cz+hz[i],hw[i],hd[i],gy,side[i],p.houseStyle[i]);
    const int lx[4]={6,6,-6,-6},lz[4]={-4,4,-4,4};
    for(int i=0;i<4;i++){int x=cx+lx[i],z=cz+lz[i];put(x,gy,z,B_OAK_LOG);put(x,gy+1,z,B_OAK_LOG);put(x,gy+2,z,B_OAK_LOG);put(x,gy+3,z,B_TORCH);}
}

struct DungeonPlan { bool valid=false; int cx=0,cz=0,floorY=0,surfaceY=0,minX=0,maxX=0,minZ=0,maxZ=0; };
static const int DUNGEON_REGION_CHUNKS=12;
static bool makeDungeonPlan(const World& world,int rx,int rz,DungeonPlan& d){
    u32 h=hash32((u32)rx*1234567u^(u32)rz*7654321u^world.seed^0xD06E0u);
    if(h%6u!=0u) return false;
    World::Village v; if(world.villageForRegion(rx,rz,v)) return false;
    d.cx=rx*DUNGEON_REGION_CHUNKS*CHUNK_SIZE+96; d.cz=rz*DUNGEON_REGION_CHUNKS*CHUNK_SIZE+96;
    int ex=d.cx-46; d.surfaceY=naturalHeightAt(ex,d.cz,world.seed);
    if(d.surfaceY<42||d.surfaceY>70) return false;
    d.floorY=std::max(20,d.surfaceY-22); d.minX=d.cx-48; d.maxX=d.cx+31; d.minZ=d.cz-29; d.maxZ=d.cz+29; d.valid=true; return true;
}

template<class Put>
static void dungeonRoom(Put& put,int cx,int cz,int y,bool chest){
    int x0=cx-5,x1=cx+5,z0=cz-4,z1=cz+4;
    for(int yy=y-1;yy<=y+3;yy++) for(int z=z0;z<=z1;z++) for(int x=x0;x<=x1;x++){
        bool edge=x==x0||x==x1||z==z0||z==z1;
        if(yy==y-1||yy==y+3) put(x,yy,z,B_COBBLE);
        else if(edge) put(x,yy,z,(x==x0||x==x1)&&(z==z0||z==z1)?B_BRICKS:B_COBBLE);
        else put(x,yy,z,B_AIR);
    }
    put(cx,y+1,z0+1,B_TORCH); if(chest) put(cx,y,cz,B_CHEST);
}

template<class Put>
static void dungeonCorridor(Put& put,int x0,int z0,int x1,int z1,int y){
    int x=x0,z=z0,stepX=x1>=x0?1:-1,stepZ=z1>=z0?1:-1;
    auto segment=[&](int px,int pz,bool horiz){
        for(int w=-2;w<=2;w++) for(int yy=y;yy<=y+2;yy++){
            int sx=px+(horiz?0:w),sz=pz+(horiz?w:0);
            put(sx,yy,sz,(abs(w)==2)?B_BRICKS:B_AIR);
        }
        for(int w=-1;w<=1;w++){int sx=px+(horiz?0:w),sz=pz+(horiz?w:0);put(sx,y-1,sz,B_COBBLE);put(sx,y+3,sz,B_COBBLE);}
    };
    int n=0;
    while(x!=x1){segment(x,z,true);x+=stepX;if((++n%5)==0){put(x,y,z-2,B_BRICKS);put(x,y+1,z-2,B_BRICKS);put(x,y+2,z-2,B_BRICKS);}}
    while(z!=z1){segment(x,z,false);z+=stepZ;if((++n%5)==0){put(x-2,y,z,B_BRICKS);put(x-2,y+1,z,B_BRICKS);put(x-2,y+2,z,B_BRICKS);}}
    segment(x1,z1,true);
}

template<class Put>
static void dungeonStairs(Put& put,const DungeonPlan& d){
    int steps=d.surfaceY-d.floorY,start=d.cx-46;
    for(int i=0;i<=steps;i++){
        int x=start+i,floor=d.surfaceY-i;
        for(int z=d.cz-1;z<=d.cz+1;z++){put(x,floor-1,z,B_COBBLE);put(x,floor,z,B_AIR);put(x,floor+1,z,B_AIR);put(x,floor+2,z,B_AIR);}
        if((i%6)==3) put(x,floor+1,d.cz-1,B_TORCH);
    }
}

template<class Put>
static void buildDungeon(Put& put,const DungeonPlan& d){
    const int y=d.floorY;
    const int rx[5]={-22,0,22,0,0},rz[5]={0,0,0,-19,19};
    for(int i=0;i<5;i++) dungeonRoom(put,d.cx+rx[i],d.cz+rz[i],y,i==1||i==4);
    dungeonCorridor(put,d.cx-22,d.cz,d.cx,d.cz,y); dungeonCorridor(put,d.cx,d.cz,d.cx+22,d.cz,y);
    dungeonCorridor(put,d.cx,d.cz-19,d.cx,d.cz,y); dungeonCorridor(put,d.cx,d.cz,d.cx,d.cz+19,y);
    put(d.cx+3,y,d.cz+2,B_CHEST);
    put(d.cx+3,y,d.cz+21,B_CHEST);
    dungeonStairs(put,d);
    dungeonCorridor(put,d.cx-46+(d.surfaceY-y),d.cz,d.cx-22,d.cz,y);
}

// Desert temples are placed in warm, dry regions; ice vaults in cold ones.
// Like villages, each structure lives entirely inside one 12x12-chunk region.
struct DesertTemplePlan { bool valid=false; int cx=0,cz=0,gy=0; };
struct IceVaultPlan { bool valid=false; int cx=0,cz=0,floorY=0,surfaceY=0,minX=0,maxX=0; };

static bool makeDesertTemplePlan(const World& world,int rx,int rz,DesertTemplePlan& t){
    u32 h = hash32((u32)rx*2246822519u ^ (u32)rz*3266489917u ^ world.seed ^ 0x7EEDu);
    if(h % 4u != 0u) return false;
    World::Village v; if(world.villageForRegion(rx,rz,v)) return false;
    int cx = rx*VILLAGE_REGION_CHUNKS*CHUNK_SIZE + 160;
    int cz = rz*VILLAGE_REGION_CHUNKS*CHUNK_SIZE + 96;
    int gy = naturalHeightAt(cx,cz,world.seed);
    Biome b = biomeAt(cx,cz,gy,world.seed);
    if(b != Biome::Desert && !(b == Biome::Badlands && (h&1u))) return false;
    t.cx=cx; t.cz=cz; t.gy=gy; t.valid=true;
    return true;
}

template<class Put>
static void buildDesertTemple(Put& put,const DesertTemplePlan& t){
    // Foundation and a stepped chiseled-sandstone pyramid.
    for(int z=-8;z<=8;z++) for(int x=-8;x<=8;x++)
        for(int y=t.gy-3;y<t.gy;y++) put(t.cx+x,y,t.cz+z,(u8)B_SANDSTONE);
    for(int layer=0;layer<5;layer++){
        int r=7-layer, y=t.gy+layer;
        for(int z=-r;z<=r;z++) for(int x=-r;x<=r;x++){
            bool trim = (layer==0 && (abs(x)==r || abs(z)==r)) ||
                        (layer==2 && abs(x)<=1 && abs(z)<=1);
            put(t.cx+x,y,t.cz+z,(u8)(trim?B_CHISELED_SANDSTONE:B_SANDSTONE));
        }
    }
    // Treasure chamber, entrance tunnel and a couple of traps/lights.
    for(int y=t.gy;y<=t.gy+2;y++) for(int z=-2;z<=2;z++) for(int x=-2;x<=2;x++) put(t.cx+x,y,t.cz+z,(u8)B_AIR);
    for(int y=t.gy;y<=t.gy+2;y++) for(int z=2;z<=8;z++) for(int x=-1;x<=1;x++) put(t.cx+x,y,t.cz+z,(u8)B_AIR);
    for(int z=2;z<=8;z++) put(t.cx,z==8?t.gy+3:t.gy,t.cz+z,(u8)B_TORCH);
    put(t.cx-1,t.gy,t.cz-1,(u8)B_CHEST);
    put(t.cx+1,t.gy,t.cz-1,(u8)B_CHEST);
    put(t.cx,t.gy,t.cz+1,(u8)B_CHEST);
}

static bool makeIceVaultPlan(const World& world,int rx,int rz,IceVaultPlan& v){
    u32 h = hash32((u32)rx*668265263u ^ (u32)rz*374761393u ^ world.seed ^ 0x1CEu);
    if(h % 5u != 0u) return false;
    World::Village village; if(world.villageForRegion(rx,rz,village)) return false;
    int cx = rx*VILLAGE_REGION_CHUNKS*CHUNK_SIZE + 40;
    int cz = rz*VILLAGE_REGION_CHUNKS*CHUNK_SIZE + 96;
    int surface = naturalHeightAt(cx,cz,world.seed);
    Biome b = biomeAt(cx,cz,surface,world.seed);
    if(b != Biome::Taiga && b != Biome::SnowyTundra && b != Biome::Mountains) return false;
    v.cx=cx; v.cz=cz; v.surfaceY=surface;
    v.floorY=std::max(18,surface-17);
    v.minX=cx-8-(v.surfaceY-v.floorY); v.maxX=cx+8;
    v.valid=true;
    return true;
}

template<class Put>
static void buildIceVault(Put& put,const IceVaultPlan& v){
    const int y=v.floorY;
    for(int z=-6;z<=6;z++) for(int x=-7;x<=7;x++){
        bool edge = abs(x)==7 || abs(z)==6;
        for(int yy=y-1;yy<=y+4;yy++){
            u8 b = (u8)B_AIR;
            if(yy==y-1 || yy==y+4) b=(u8)B_PACKED_ICE;
            else if(edge) b=((yy==y+1 || yy==y+2) ? (u8)B_ICE : (u8)B_PACKED_ICE);
            put(v.cx+x,yy,v.cz+z,b);
        }
    }
    put(v.cx-2,y,v.cz,B_CHEST); put(v.cx+2,y,v.cz,B_CHEST);
    put(v.cx,y+1,v.cz-5,(u8)B_TORCH); put(v.cx,y+1,v.cz+5,(u8)B_TORCH);

    // Descending entrance from the snow above down to the frozen vault.
    int steps=v.surfaceY-y;
    for(int i=0;i<=steps;i++){
        int x=v.cx-7-i, fy=v.surfaceY-i;
        for(int z=-1;z<=1;z++){
            put(x,fy-1,v.cz+z,(u8)B_PACKED_ICE);
            put(x,fy,v.cz+z,(u8)B_AIR);
            put(x,fy+1,v.cz+z,(u8)B_AIR);
            put(x,fy+2,v.cz+z,(u8)B_AIR);
        }
        put(x-1,fy,v.cz,(u8)B_ICE); put(x+1,fy,v.cz,(u8)B_ICE);
        if(i%6==3) put(x,fy+1,v.cz-1,(u8)B_TORCH);
    }
}

// A Nether shrine holding an inactive End portal.  Ender eyes mined from
// Endermen (with Blaze rods from Blazes) activate the four frames.
struct EndShrinePlan { bool valid=false; int cx=0,cz=0,gy=0; };

static bool makeEndShrinePlan(const World& world,int rx,int rz,EndShrinePlan& s){
    u32 h = hash32((u32)rx*2654435761u ^ (u32)rz*2246822519u ^ world.seed ^ 0xE1Du);
    if(h % 3u != 0u) return false;
    s.cx = rx*DUNGEON_REGION_CHUNKS*CHUNK_SIZE + 80;
    s.cz = rz*DUNGEON_REGION_CHUNKS*CHUNK_SIZE + 80;
    s.gy = 32;
    s.valid = true;
    return true;
}

template<class Put>
static void buildEndShrine(Put& put,const EndShrinePlan& s){
    // Carve a chamber and lay a stone-brick platform.
    for(int z=-5;z<=5;z++) for(int x=-5;x<=5;x++){
        for(int y=s.gy-1;y<=s.gy+4;y++) put(s.cx+x,y,s.cz+z,(u8)B_AIR);
        put(s.cx+x,s.gy-1,s.cz+z,(u8)B_STONE_BRICKS);
    }
    // Obsidian ring, four empty frames and the portal centre.
    for(int x=-2;x<=2;x++) for(int z=-2;z<=2;z++){
        if(abs(x)==2 || abs(z)==2) put(s.cx+x,s.gy,s.cz+z,(u8)B_OBSIDIAN);
    }
    for(int i=0;i<4;i++){
        int dx = (i==0?-1:(i==1?1:0));
        int dz = (i==2?-1:(i==3?1:0));
        put(s.cx+dx,s.gy,s.cz+dz,(u8)B_END_PORTAL_FRAME);
        put(s.cx+dx,s.gy+1,s.cz+dz,(u8)B_TORCH);
    }
    put(s.cx,s.gy,s.cz,(u8)B_AIR); // filled with B_END_PORTAL when all eyes are inserted
    // A couple of brick pillars and a loot chest.
    for(int x=-4;x<=4;x+=8) for(int z=-4;z<=4;z+=8){
        for(int y=s.gy;y<=s.gy+3;y++) put(s.cx+x,y,s.cz+z,(u8)B_STONE_BRICKS);
    }
    put(s.cx+3,s.gy,s.cz,(u8)B_CHEST);
}

// Abandoned ore mine: a mined tunnel complex with rails, timber supports,
// wall veins and loot chests.  It lives in its own corner of a region so it
// never overlaps the village, dungeon, temple or ice vault.
struct OreMinePlan {
    bool valid=false;
    int cx=0,cz=0,floorY=0,surfaceY=0,minX=0,maxX=0,minZ=0,maxZ=0;
};

static bool makeOreMinePlan(const World& world,int rx,int rz,OreMinePlan& m){
    u32 h=hash32((u32)rx*2246822519u ^ (u32)rz*3266489917u ^ world.seed ^ 0x11Eu);
    if(h%4u!=0u) return false;
    World::Village v; if(world.villageForRegion(rx,rz,v)) return false;
    m.cx=rx*DUNGEON_REGION_CHUNKS*CHUNK_SIZE+160;
    m.cz=rz*DUNGEON_REGION_CHUNKS*CHUNK_SIZE+32;
    int surface=naturalHeightAt(m.cx,m.cz,world.seed);
    if(surface<38||surface>82) return false;
    m.surfaceY=surface;
    m.floorY=std::max(10,surface-24);
    int stairStart=m.cx-12;
    m.minX=stairStart-2; m.maxX=m.cx+40;
    m.minZ=m.cz-12;     m.maxZ=m.cz+12;
    m.valid=true;
    return true;
}

template<class Put>
static void mineTunnel(Put& put,int x0,int z0,int x1,int z1,int y,u32 seed){
    bool alongX = (z0==z1);
    auto step=[&](int px,int pz){
        for(int w=-2;w<=2;w++) for(int yy=y;yy<=y+3;yy++){
            int sx=px+(alongX?0:w), sz=pz+(alongX?w:0);
            put(sx,yy,sz,B_AIR);
        }
        for(int w=-2;w<=2;w++){
            int sx=px+(alongX?0:w), sz=pz+(alongX?w:0);
            put(sx,y-1,sz,B_COBBLE);
        }
        put(px,y-1,pz,B_RAIL);
        u32 h=hash32((u32)px*73856093u ^ (u32)pz*19349663u ^ (u32)y*83492791u ^ seed);
        // Timber frame and a torch every few blocks.
        if((h&3u)==0u){
            int ax=px+(alongX?0:2), az=pz+(alongX?2:0);
            int bx=px-(alongX?0:2), bz=pz-(alongX?2:0);
            put(ax,y,az,B_OAK_LOG); put(ax,y+3,az,B_OAK_LOG);
            put(bx,y,bz,B_OAK_LOG); put(bx,y+3,bz,B_OAK_LOG);
            put(px,y+3,pz,B_OAK_LOG);
        }
        if((h&7u)==3u) put(px,y+2,pz+(alongX?-2:0),B_TORCH);
        // Ore seams embedded in the solid wall beside the tunnel.
        if((h%11u)==0u){
            u8 ore = (h%5u==0u)?B_DIAMOND_ORE:((h%3u==0u)?B_GOLD_ORE:((h&1u)?B_IRON_ORE:B_COAL_ORE));
            int wx=px+(alongX?2:3), wz=pz+(alongX?3:2);
            put(wx,y+1,wz,ore);
            put(wx,y+2,wz,ore);
        }
    };
    if(alongX){
        int s=x0<x1?1:-1;
        for(int x=x0;;x+=s){ step(x,z0); if(x==x1) break; }
    }else{
        int s=z0<z1?1:-1;
        for(int z=z0;;z+=s){ step(x0,z); if(z==z1) break; }
    }
}

template<class Put>
static void buildOreMine(Put& put,const OreMinePlan& m,u32 seed){
    int steps=m.surfaceY-m.floorY;
    int start=m.cx-12;
    // Descending entrance from the surface.
    for(int i=0;i<=steps;i++){
        int x=start+i, fy=m.surfaceY-i;
        for(int z=m.cz-1;z<=m.cz+1;z++){
            put(x,fy-1,z,B_COBBLE);
            put(x,fy,z,B_AIR); put(x,fy+1,z,B_AIR); put(x,fy+2,z,B_AIR);
        }
        put(x-1,fy,m.cz,B_OAK_LOG); put(x+1,fy,m.cz,B_OAK_LOG);
        if(i%6==3) put(x,fy+1,m.cz-1,B_TORCH);
    }
    int tunnelStart=start+steps;
    int tunnelEnd=m.cx+36;
    mineTunnel(put,tunnelStart,m.cz,tunnelEnd,m.cz,m.floorY,seed);
    // Two side galleries with their own rails and treasure.
    int bx1=m.cx+18, bx2=m.cx+30;
    mineTunnel(put,bx1,m.cz,bx1,m.cz-10,m.floorY,seed^0xA1u);
    mineTunnel(put,bx2,m.cz,bx2,m.cz+10,m.floorY,seed^0xB2u);
    put(tunnelEnd-1,m.floorY,m.cz,B_CHEST);
    put(bx1,m.floorY,m.cz-9,B_CHEST);
    put(bx2,m.floorY,m.cz+9,B_CHEST);
    put(tunnelStart,m.floorY,m.cz,B_TORCH);
}

// Mossy forest ruins: a collapsed stone-brick complex with pillars, an open
// courtyard and several loot chests.  This adds a fifth dungeon type without
// touching the IDs of any existing structure.
struct ForestRuinPlan {
    bool valid=false;
    int cx=0,cz=0,gy=0,minX=0,maxX=0,minZ=0,maxZ=0;
};

static bool makeForestRuinPlan(const World& world,int rx,int rz,ForestRuinPlan& r){
    u32 h=hash32((u32)rx*668265263u ^ (u32)rz*374761393u ^ world.seed ^ 0x221Eu);
    if(h%5u!=0u) return false;
    World::Village v; if(world.villageForRegion(rx,rz,v)) return false;
    r.cx=rx*VILLAGE_REGION_CHUNKS*CHUNK_SIZE+32;
    r.cz=rz*VILLAGE_REGION_CHUNKS*CHUNK_SIZE+160;
    int gy=naturalHeightAt(r.cx,r.cz,world.seed);
    if(gy<44||gy>86) return false;
    r.gy=gy; r.minX=r.cx-10; r.maxX=r.cx+10; r.minZ=r.cz-8; r.maxZ=r.cz+8;
    r.valid=true;
    return true;
}

template<class Put>
static void buildForestRuin(Put& put,const ForestRuinPlan& r,u32 seed){
    const int y=r.gy;
    for(int z=-6;z<=6;z++) for(int x=-8;x<=8;x++) put(r.cx+x,y-1,r.cz+z,B_COBBLE);
    // Outer walls with deliberate gaps so the ruin looks collapsed.
    for(int z=-6;z<=6;z++) for(int x=-8;x<=8;x++){
        bool edge=abs(x)==8||abs(z)==6;
        if(!edge) continue;
        u32 h=hash32((u32)(r.cx+x)*73856093u ^ (u32)(r.cz+z)*83492791u ^ seed);
        if(h%9u==0u) continue;
        int top=y+2+(int)(h%4u);
        for(int yy=y;yy<=top;yy++)
            put(r.cx+x,yy,r.cz+z, ((h>>5)&1u)?B_MOSSY_STONE_BRICKS:B_STONE_BRICKS);
    }
    // Pillars and fallen roof beams.
    const int px[4]={-5,5,-5,5}, pz[4]={-3,-3,3,3};
    for(int i=0;i<4;i++){
        for(int yy=y;yy<=y+4;yy++) put(r.cx+px[i],yy,r.cz+pz[i],B_STONE_BRICKS);
        put(r.cx+px[i],y+5,r.cz+pz[i],B_MOSSY_STONE_BRICKS);
    }
    for(int x=-5;x<=5;x++){
        put(r.cx+x,y+5,r.cz-3,B_STONE_BRICKS);
        put(r.cx+x,y+5,r.cz+3,B_STONE_BRICKS);
    }
    // Entrance arch and lights.
    put(r.cx,y,r.cz+6,B_AIR); put(r.cx,y+1,r.cz+6,B_AIR); put(r.cx,y+2,r.cz+6,B_AIR);
    put(r.cx-1,y+3,r.cz+6,B_STONE_BRICKS); put(r.cx+1,y+3,r.cz+6,B_STONE_BRICKS);
    put(r.cx-6,y+1,r.cz,B_TORCH); put(r.cx+6,y+1,r.cz,B_TORCH);
    put(r.cx,y,r.cz,B_CHEST);
    put(r.cx-6,y,r.cz-4,B_CHEST);
    put(r.cx+6,y,r.cz+4,B_CHEST);
}

void World::generateChunk(Chunk& c){
    if(c.generated) return;
    c.blocks.fill(B_AIR);
    int baseX = c.cx * CHUNK_SIZE;
    int baseZ = c.cz * CHUNK_SIZE;

    if(dim == Dimension::Overworld){
        // A village belongs to a 12x12-chunk region.  Its centre is kept far
        // enough from the region border that only this region has to be
        // consulted while generating each chunk.
        Village vil; bool hasVillage=false;
        {
            int vrx = floorDiv(c.cx, VILLAGE_REGION_CHUNKS);
            int vrz = floorDiv(c.cz, VILLAGE_REGION_CHUNKS);
            hasVillage = villageForRegion(vrx,vrz,vil);
        }
        for(int z=0; z<CHUNK_SIZE; z++){
            for(int x=0; x<CHUNK_SIZE; x++){
                int wx = baseX + x;
                int wz = baseZ + z;
                int natural = naturalHeightAt(wx,wz,seed);
                int height = natural;
                int waterLevel = VILLAGE_WATER_LEVEL;
                bool inVillage = hasVillage && ((wx-vil.x)*(wx-vil.x)+(wz-vil.z)*(wz-vil.z) <= vil.radius*vil.radius);
                if(inVillage) height = villageTerrainHeightAt(vil,wx,wz,seed);
                Biome biome = biomeAt(wx,wz,natural,seed);
                u8 top=(u8)B_GRASS, sub=(u8)B_DIRT, deep=(u8)B_STONE;
                bool frozenWater=false;
                u32 surfaceRand=hash32((u32)wx*374761393u ^ (u32)wz*668265263u ^ seed);
                switch(biome){
                case Biome::Desert:
                    top=(u8)B_SAND; sub=(u8)B_SAND; deep=(u8)B_SANDSTONE; break;
                case Biome::Badlands:
                    top=badlandsBlock(height-1); sub=badlandsBlock(height-2); deep=badlandsBlock(height-5); break;
                case Biome::Mountains:
                    top=(u8)(height>84 ? B_SNOW : (height>74 ? B_STONE : B_GRASS));
                    sub=(u8)B_STONE; deep=(u8)B_STONE; frozenWater=(height>76); break;
                case Biome::SnowyTundra:
                    top=(u8)B_SNOW; sub=(u8)B_DIRT; frozenWater=true; break;
                case Biome::Taiga:
                    top=(u8)((surfaceRand%3u==0u) ? B_SNOW : B_PODZOL);
                    sub=(u8)B_DIRT; frozenWater=true; break;
                case Biome::Swamp:
                    top=(u8)((surfaceRand%4u==0u) ? B_DIRT : B_MYCELIUM);
                    sub=(u8)B_DIRT; break;
                case Biome::Savanna:
                    top=(u8)B_GRASS; sub=(u8)B_DIRT; deep=(u8)((surfaceRand%3u==0u)?B_GRANITE:B_STONE); break;
                case Biome::BirchForest:
                    top=(u8)B_GRASS; sub=(u8)B_DIRT; break;
                default: break;
                }
                for(int y=0;y<CHUNK_H;y++){
                    u8 b = B_AIR;
                    if(y==0) b = B_BEDROCK;
                    else if(biome==Biome::Badlands && y<height) b = badlandsBlock(y);
                    else if(y < height-4) b = deep;
                    else if(y < height-1) b = sub;
                    else if(y < height) b = (height < waterLevel+1 ? (u8)B_SAND : top);
                    else if(y <= waterLevel && y>=height) b = (u8)(frozenWater && y==height ? B_ICE : B_WATER);
                    c.at(x,y,z) = b;
                }
                // caves / mineshafts
                for(int y=6; y<height-2; y++){
                    float cave = noise3(wx*0.07f, y*0.09f, wz*0.07f, seed^0xCAFEu);
                    float cave2 = noise3(wx*0.035f, y*0.04f, wz*0.035f, seed^0xC0FEu);
                    if(cave > 0.72f && cave2 > 0.55f) c.at(x,y,z)=B_AIR;
                    // mineshaft corridors
                    if(y>18 && y<45 && ((wx%24==0 && (wz/4)%2==0) || (wz%24==0 && (wx/4)%2==0)) && cave2>0.42f && cave2<0.58f) {
                        if(c.at(x,y,z)!=B_WATER) c.at(x,y,z)=B_AIR;
                    }
                }
                // ores
                for(int y=1; y<height-2; y++){
                    if(c.at(x,y,z)!=B_STONE) continue;
                    if(y<80 && isOreSpot(wx,y,wz,seed,1,90)) c.at(x,y,z)=B_COAL_ORE;
                    if(y<70 && isOreSpot(wx,y,wz,seed,2,140)) c.at(x,y,z)=B_COPPER_ORE;
                    if(y<60 && isOreSpot(wx,y,wz,seed,3,170)) c.at(x,y,z)=B_IRON_ORE;
                    if(y<32 && isOreSpot(wx,y,wz,seed,4,260)) c.at(x,y,z)=B_GOLD_ORE;
                    if(y<30 && isOreSpot(wx,y,wz,seed,5,700)) c.at(x,y,z)=B_EMERALD_ORE;
                    if(y<16 && isOreSpot(wx,y,wz,seed,6,900)) c.at(x,y,z)=B_DIAMOND_ORE;
                    if(y<26 && isOreSpot(wx,y,wz,seed,7,620)) c.at(x,y,z)=B_OBSIDIAN;
                    if(y<10 && c.at(x,y,z)==B_AIR && hash32((u32)wx*13u^(u32)wz*29u^(u32)y^seed)%55u==0u) c.at(x,y,z)=B_LAVA;
                }
                // Vegetation is placed after all base terrain columns below.
            }
        }
        // Trees are generated after every terrain column, so later columns can
        // never erase leaves.  Each tree is owned by its trunk column; leaves
        // are clipped to this chunk to keep generation order independent.
        for(int ownerZ=-2;ownerZ<CHUNK_SIZE+2;ownerZ++) for(int ownerX=-2;ownerX<CHUNK_SIZE+2;ownerX++){
            int wx=baseX+ownerX,wz=baseZ+ownerZ;
            int top=naturalHeightAt(wx,wz,seed);
            bool ownerInVillage=hasVillage && ((wx-vil.x)*(wx-vil.x)+(wz-vil.z)*(wz-vil.z)<=vil.radius*vil.radius);
            if(ownerInVillage||top<=VILLAGE_WATER_LEVEL||top>=CHUNK_H-8) continue;
            Biome ob=biomeAt(wx,wz,top,seed);
            u32 r=hash32((u32)wx*374761393u^(u32)wz*668265263u^seed);

            // Dry biomes grow cacti instead of trees.
            if(ob==Biome::Desert || ob==Biome::Badlands){
                if(ownerX>=0&&ownerX<CHUNK_SIZE&&ownerZ>=0&&ownerZ<CHUNK_SIZE && (r%90u)==0u){
                    int h=2+(int)(r%3u);
                    for(int i=0;i<h && top+i<CHUNK_H-1;i++)
                        if(c.at(ownerX,top+i,ownerZ)==B_AIR) c.at(ownerX,top+i,ownerZ)=(u8)B_CACTUS;
                }
                continue;
            }
            if(ob==Biome::Mountains) continue;

            u8 log=(u8)B_OAK_LOG, leaves=(u8)B_OAK_LEAVES;
            int density=140;
            switch(ob){
            case Biome::Forest: density=46; break;
            case Biome::BirchForest: density=52; log=(u8)B_BIRCH_LOG; leaves=(u8)B_BIRCH_LEAVES; break;
            case Biome::Taiga: density=64; log=(u8)B_SPRUCE_LOG; leaves=(u8)B_SPRUCE_LEAVES; break;
            case Biome::SnowyTundra: density=110; log=(u8)B_SPRUCE_LOG; leaves=(u8)B_SPRUCE_LEAVES; break;
            case Biome::Savanna: density=86; log=(u8)B_ACACIA_LOG; leaves=(u8)B_ACACIA_LEAVES; break;
            case Biome::Swamp: density=80; break;
            default: break;
            }
            if((r%(u32)density)>=3u) continue;
            int trunk=4+(int)(r%3u),ly=top+trunk-2;
            for(int dx=-2;dx<=2;dx++) for(int dz=-2;dz<=2;dz++) for(int dy=0;dy<3;dy++){
                if(abs(dx)==2&&abs(dz)==2&&dy!=1) continue;
                int tx=ownerX+dx,tz=ownerZ+dz,yy=ly+dy;
                if(tx<0||tx>=CHUNK_SIZE||tz<0||tz>=CHUNK_SIZE||yy>=CHUNK_H-1) continue;
                if(c.at(tx,yy,tz)==B_AIR) c.at(tx,yy,tz)=leaves;
            }
            if(ownerX>=0&&ownerX<CHUNK_SIZE&&ownerZ>=0&&ownerZ<CHUNK_SIZE){
                for(int ty=0;ty<trunk&&top+ty<CHUNK_H-2;ty++) c.at(ownerX,top+ty,ownerZ)=log;
                if(top+trunk<CHUNK_H-1) c.at(ownerX,top+trunk,ownerZ)=leaves;
            }
        }
        for(int z=0;z<CHUNK_SIZE;z++) for(int x=0;x<CHUNK_SIZE;x++){
            int wx=baseX+x,wz=baseZ+z,top=naturalHeightAt(wx,wz,seed);
            bool inVillage=hasVillage && ((wx-vil.x)*(wx-vil.x)+(wz-vil.z)*(wz-vil.z)<=vil.radius*vil.radius);
            if(!inVillage&&top>78&&top<CHUNK_H-1&&c.at(x,top-1,z)==B_GRASS) c.at(x,top,z)=B_SNOW;
        }
        if(hasVillage){
            auto put=[&](int wx,int wy,int wz,u8 id){
                if(wy<0 || wy>=CHUNK_H) return;
                int lx=wx-baseX, lz=wz-baseZ;
                if(lx<0||lx>=CHUNK_SIZE||lz<0||lz>=CHUNK_SIZE) return;
                c.at(lx,wy,lz)=id;
            };
            VillagePlan plan = makeVillagePlan(vil,seed);
            buildVillage(put,vil,plan,seed);
        }
        DungeonPlan dungeon;
        int drx=floorDiv(c.cx,DUNGEON_REGION_CHUNKS), drz=floorDiv(c.cz,DUNGEON_REGION_CHUNKS);
        if(makeDungeonPlan(*this,drx,drz,dungeon) &&
           !(dungeon.maxX < baseX || dungeon.minX >= baseX+CHUNK_SIZE || dungeon.maxZ < baseZ || dungeon.minZ >= baseZ+CHUNK_SIZE)){
            auto putDungeon=[&](int wx,int wy,int wz,u8 id){
                if(wy<0||wy>=CHUNK_H||wx<baseX||wx>=baseX+CHUNK_SIZE||wz<baseZ||wz>=baseZ+CHUNK_SIZE) return;
                c.at(wx-baseX,wy,wz-baseZ)=id;
            };
            buildDungeon(putDungeon,dungeon);
        }
        DesertTemplePlan temple;
        if(makeDesertTemplePlan(*this,drx,drz,temple) &&
           !(temple.cx+8 < baseX || temple.cx-8 >= baseX+CHUNK_SIZE || temple.cz+8 < baseZ || temple.cz-8 >= baseZ+CHUNK_SIZE)){
            auto putTemple=[&](int wx,int wy,int wz,u8 id){
                if(wy<0||wy>=CHUNK_H||wx<baseX||wx>=baseX+CHUNK_SIZE||wz<baseZ||wz>=baseZ+CHUNK_SIZE) return;
                c.at(wx-baseX,wy,wz-baseZ)=id;
            };
            buildDesertTemple(putTemple,temple);
        }
        IceVaultPlan vault;
        if(makeIceVaultPlan(*this,drx,drz,vault) &&
           !(vault.maxX < baseX || vault.minX >= baseX+CHUNK_SIZE || vault.cz+6 < baseZ || vault.cz-6 >= baseZ+CHUNK_SIZE)){
            auto putVault=[&](int wx,int wy,int wz,u8 id){
                if(wy<0||wy>=CHUNK_H||wx<baseX||wx>=baseX+CHUNK_SIZE||wz<baseZ||wz>=baseZ+CHUNK_SIZE) return;
                c.at(wx-baseX,wy,wz-baseZ)=id;
            };
            buildIceVault(putVault,vault);
        }
        OreMinePlan mine;
        if(makeOreMinePlan(*this,drx,drz,mine) &&
           !(mine.maxX < baseX || mine.minX >= baseX+CHUNK_SIZE || mine.maxZ < baseZ || mine.minZ >= baseZ+CHUNK_SIZE)){
            auto putMine=[&](int wx,int wy,int wz,u8 id){
                if(wy<0||wy>=CHUNK_H||wx<baseX||wx>=baseX+CHUNK_SIZE||wz<baseZ||wz>=baseZ+CHUNK_SIZE) return;
                c.at(wx-baseX,wy,wz-baseZ)=id;
            };
            buildOreMine(putMine,mine,seed);
        }
        ForestRuinPlan ruin;
        if(makeForestRuinPlan(*this,drx,drz,ruin) &&
           !(ruin.maxX < baseX || ruin.minX >= baseX+CHUNK_SIZE || ruin.maxZ < baseZ || ruin.minZ >= baseZ+CHUNK_SIZE)){
            auto putRuin=[&](int wx,int wy,int wz,u8 id){
                if(wy<0||wy>=CHUNK_H||wx<baseX||wx>=baseX+CHUNK_SIZE||wz<baseZ||wz>=baseZ+CHUNK_SIZE) return;
                c.at(wx-baseX,wy,wz-baseZ)=id;
            };
            buildForestRuin(putRuin,ruin,seed);
        }
    }
    else if(dim == Dimension::Nether){
        for(int z=0; z<CHUNK_SIZE; z++) for(int x=0; x<CHUNK_SIZE; x++){
            int wx=baseX+x, wz=baseZ+z;
            float floorNoise=fbm2(wx*0.03f,wz*0.03f,seed^0xBEEF,4);
            float ceilNoise=fbm2(wx*0.02f+50,wz*0.02f+50,seed^0xFACE,3);
            int floor=20+(int)(floorNoise*10);
            int ceil=100-(int)(ceilNoise*15);
            for(int y=0;y<CHUNK_H;y++){
                u8 b=B_AIR;
                if(y==0||y==CHUNK_H-1) b=B_BEDROCK;
                else if(y < floor || y > ceil) b=B_NETHERRACK;
                else if(y==floor) b=(hash32(wx*33^wz*91^seed)%10==0)?B_SOUL_SAND:B_NETHERRACK;
                else {
                    float caven = noise3(wx*0.06f,y*0.08f,wz*0.06f, seed^0xAA);
                    if(caven > 0.62f) b=B_AIR; else b=B_AIR; // open caves
                }
                // solid fill baseline except carved
                if(b==B_AIR && (y<floor || y>ceil)) b=B_NETHERRACK;
                if(y>0 && y<CHUNK_H-1 && y>=floor && y<=ceil) {
                    float carve = noise3(wx*0.05f,y*0.07f,wz*0.05f, seed^0x77);
                    b = (carve > 0.58f) ? B_AIR : B_NETHERRACK;
                    if(b==B_NETHERRACK && y<35 && isOreSpot(wx,y,wz,seed,77,1200)) b=B_OBSIDIAN; // ancient debris placeholder
                    if(b==B_NETHERRACK && isOreSpot(wx,y,wz,seed,8,180)) b=B_QUARTZ_ORE;
                    if(b==B_AIR && y<25) b = (hash32(wx^y*3^wz^seed)%12==0)?B_LAVA:B_AIR;
                }
                c.at(x,y,z)=b;
            }
        }
        EndShrinePlan shrine;
        int srx=floorDiv(c.cx,DUNGEON_REGION_CHUNKS), srz=floorDiv(c.cz,DUNGEON_REGION_CHUNKS);
        if(makeEndShrinePlan(*this,srx,srz,shrine) &&
           !(shrine.cx+5 < baseX || shrine.cx-5 >= baseX+CHUNK_SIZE || shrine.cz+5 < baseZ || shrine.cz-5 >= baseZ+CHUNK_SIZE)){
            auto putShrine=[&](int wx,int wy,int wz,u8 id){
                if(wy<0||wy>=CHUNK_H||wx<baseX||wx>=baseX+CHUNK_SIZE||wz<baseZ||wz>=baseZ+CHUNK_SIZE) return;
                c.at(wx-baseX,wy,wz-baseZ)=id;
            };
            buildEndShrine(putShrine,shrine);
        }
    }
    else { // End
        for(int z=0; z<CHUNK_SIZE; z++) for(int x=0; x<CHUNK_SIZE; x++){
            int wx=baseX+x, wz=baseZ+z;
            float d = sqrtf((float)wx*wx + (float)wz*wz);
            int h = 50 + (int)(fbm2(wx*0.02f,wz*0.02f,seed^0xE11D,4)*8) - (int)std::max(0.0f,(d-40)*0.15f);
            for(int y=0;y<CHUNK_H;y++){
                u8 b=B_AIR;
                if(d < 70 && y < h && y > h-6) b=B_END_STONE;
                else if(d < 70 && y <= h-6 && y>h-10) b=B_END_STONE;
                c.at(x,y,z)=b;
            }
        }
    }

    c.generated = true;
    c.dirty = true;
    // Existing neighbours may have cached a border face against this chunk
    // while it was still empty. Let the renderer rebuild them.
    if(Chunk* n=getChunk(c.cx-1,c.cz)) n->dirty=true;
    if(Chunk* n=getChunk(c.cx+1,c.cz)) n->dirty=true;
    if(Chunk* n=getChunk(c.cx,c.cz-1)) n->dirty=true;
    if(Chunk* n=getChunk(c.cx,c.cz+1)) n->dirty=true;
}

void World::generateAround(int px,int pz, int radius){
    int ccx = (px>=0 ? px/CHUNK_SIZE : (px - (CHUNK_SIZE-1))/CHUNK_SIZE);
    int ccz = (pz>=0 ? pz/CHUNK_SIZE : (pz - (CHUNK_SIZE-1))/CHUNK_SIZE);
    for(int dz=-radius; dz<=radius; dz++){
        for(int dx=-radius; dx<=radius; dx++){
            Chunk& c = ensureChunk(ccx+dx, ccz+dz);
            if(!c.generated) generateChunk(c);
        }
    }
}

bool World::isSolid(int x,int y,int z) const {
    u8 b = get(x,y,z);
    if(b==B_AIR) return false;
    const auto& info = blockInfo((BlockId)b);
    return info.solid && b!=B_WATER && b!=B_LAVA && b!=B_TORCH;
}

std::vector<AABB> World::nearbyAABBs(const AABB& box) const {
    std::vector<AABB> out;
    int minx=(int)floorf(box.minx)-1, maxx=(int)floorf(box.maxx)+1;
    int miny=(int)floorf(box.miny)-1, maxy=(int)floorf(box.maxy)+1;
    int minz=(int)floorf(box.minz)-1, maxz=(int)floorf(box.maxz)+1;
    for(int y=miny;y<=maxy;y++) for(int z=minz;z<=maxz;z++) for(int x=minx;x<=maxx;x++){
        if(isSolid(x,y,z)) out.push_back(blockAABB(x,y,z));
    }
    return out;
}

RayHit World::raycast(const Vec3& origin, const Vec3& dir, float maxDist) const {
    RayHit hit;
    float len = sqrtf(dir.x*dir.x+dir.y*dir.y+dir.z*dir.z);
    if(len < 0.0001f) return hit;
    Vec3 d = {dir.x/len, dir.y/len, dir.z/len};
    int x = (int)floorf(origin.x);
    int y = (int)floorf(origin.y);
    int z = (int)floorf(origin.z);
    int stepX = d.x>0?1:(d.x<0?-1:0);
    int stepY = d.y>0?1:(d.y<0?-1:0);
    int stepZ = d.z>0?1:(d.z<0?-1:0);
    auto intBound = [](float s, float ds){ if(ds>0) return (floorf(s+1)-s)/ds; if(ds<0) return (s-floorf(s))/(-ds); return 1e30f; };
    float tMaxX = intBound(origin.x, d.x);
    float tMaxY = intBound(origin.y, d.y);
    float tMaxZ = intBound(origin.z, d.z);
    float tDeltaX = stepX==0?1e30f:std::abs(1.0f/d.x);
    float tDeltaY = stepY==0?1e30f:std::abs(1.0f/d.y);
    float tDeltaZ = stepZ==0?1e30f:std::abs(1.0f/d.z);
    IVec3 normal{0,0,0};
    float t=0;
    for(int i=0;i<512 && t<=maxDist;i++){
        if(y>=0 && y<CHUNK_H){
            u8 b = get(x,y,z);
            if(b!=B_AIR && b!=B_WATER && b!=B_LAVA){
                hit.hit=true; hit.block={x,y,z}; hit.normal=normal; hit.dist=t; hit.id=b; return hit;
            }
        }
        if(tMaxX < tMaxY){
            if(tMaxX < tMaxZ){ x+=stepX; t=tMaxX; tMaxX+=tDeltaX; normal={-stepX,0,0}; }
            else { z+=stepZ; t=tMaxZ; tMaxZ+=tDeltaZ; normal={0,0,-stepZ}; }
        } else {
            if(tMaxY < tMaxZ){ y+=stepY; t=tMaxY; tMaxY+=tDeltaY; normal={0,-stepY,0}; }
            else { z+=stepZ; t=tMaxZ; tMaxZ+=tDeltaZ; normal={0,0,-stepZ}; }
        }
    }
    return hit;
}

void World::tick(float dt){
    timeOfDay += dt * 0.0025f; // full day ~400s
    if(timeOfDay >= 1.0f) timeOfDay -= 1.0f;
    weatherTimer -= dt;
    if(weatherTimer <= 0){
        weatherTimer = 120.0f + (float)(hash32((u32)(timeOfDay*10000)+seed)%120);
        weatherTarget = (hash32((u32)(weatherTimer*10)^seed)%100 < 30) ? 1.0f : 0.0f;
    }
    weatherRain += (weatherTarget - weatherRain) * clampf(dt*0.05f,0,1);
}
