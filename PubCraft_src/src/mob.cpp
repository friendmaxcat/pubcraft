#include "mob.hpp"
#include "math.hpp"
#include <cstdlib>

static float frand01(){ return (rand()%10000)/10000.0f; }

void MobSystem::spawn(MobType t, const Vec3& pos){
    Mob m; m.id=nextId++; m.type=t; m.pos=pos; m.hp=10; m.yaw=frand01()*360.0f;
    m.walkTime=frand01()*6.0f;
    m.hostile = (t==MobType::Zombie || t==MobType::Skeleton || t==MobType::Enderman || t==MobType::Blaze);
    if(m.hostile) m.hp=20;
    if(t==MobType::Enderman) m.hp=40;
    if(t==MobType::Villager) m.hp=20;
    mobs.push_back(m);
}

void MobSystem::clearFar(const Vec3& center, float dist){
    float d2=dist*dist;
    mobs.erase(std::remove_if(mobs.begin(), mobs.end(), [&](const Mob& m){
        float dx=m.pos.x-center.x, dz=m.pos.z-center.z; return (dx*dx+dz*dz)>d2 || m.dead;
    }), mobs.end());
}

static bool mobOnGround(World& world, Mob& m){
    AABB box{m.pos.x-0.3f, m.pos.y-0.01f, m.pos.z-0.3f, m.pos.x+0.3f, m.pos.y+0.1f, m.pos.z+0.3f};
    auto cols = world.nearbyAABBs(box);
    for(auto &c: cols) if(aabbIntersects(box,c)) return true;
    return false;
}

static void moveMob(World& world, Mob& m, float dx, float dy, float dz){
    AABB box{m.pos.x-0.3f, m.pos.y, m.pos.z-0.3f, m.pos.x+0.3f, m.pos.y+1.8f, m.pos.z+0.3f};
    // X
    box.minx+=dx; box.maxx+=dx;
    auto cols = world.nearbyAABBs(box);
    for(auto &c: cols){ if(aabbIntersects(box,c)){ if(dx>0){ box.maxx=c.minx-0.001f; box.minx=box.maxx-0.6f; } else { box.minx=c.maxx+0.001f; box.maxx=box.minx+0.6f; } }}
    m.pos.x=(box.minx+box.maxx)*0.5f;
    // Z
    box = {m.pos.x-0.3f, m.pos.y, m.pos.z-0.3f, m.pos.x+0.3f, m.pos.y+1.8f, m.pos.z+0.3f};
    box.minz+=dz; box.maxz+=dz; cols = world.nearbyAABBs(box);
    for(auto &c: cols){ if(aabbIntersects(box,c)){ if(dz>0){ box.maxz=c.minz-0.001f; box.minz=box.maxz-0.6f; } else { box.minz=c.maxz+0.001f; box.maxz=box.minz+0.6f; } }}
    m.pos.z=(box.minz+box.maxz)*0.5f;
    // Y
    box = {m.pos.x-0.3f, m.pos.y, m.pos.z-0.3f, m.pos.x+0.3f, m.pos.y+1.8f, m.pos.z+0.3f};
    box.miny+=dy; box.maxy+=dy; cols = world.nearbyAABBs(box);
    for(auto &c: cols){ if(aabbIntersects(box,c)){ if(dy>0){ box.maxy=c.miny-0.001f; box.miny=box.maxy-1.8f; } else { box.miny=c.maxy+0.001f; box.maxy=box.miny+1.8f; } m.vel.y=0; }}
    m.pos.y=box.miny;
}

void MobSystem::update(World& world, Player& player, float dt){
    bool night = (world.timeOfDay > 0.78f || world.timeOfDay < 0.22f);
    for(auto &m: mobs){
        if(m.dead) continue;
        m.thinkTimer -= dt;
        m.attackCooldown = std::max(0.0f, m.attackCooldown-dt);
        m.attackAnim = std::max(0.0f, m.attackAnim-dt);
        m.hurtTime = std::max(0.0f, m.hurtTime-dt);
        if(m.thinkTimer <= 0){
            m.thinkTimer = 1.0f + frand01()*2.0f;
            m.wanderDir = frand01()*360.0f;
        }
        float speed = m.hostile ? (night ? 2.3f : 1.8f) : 1.2f;
        Vec3 dir{0,0,0};
        float dx = player.pos.x - m.pos.x;
        float dz = player.pos.z - m.pos.z;
        float dy = player.pos.y - m.pos.y;
        float dist2 = dx*dx+dz*dz;
        bool chasing = false;
        if(m.hostile && dist2 < 26*26){
            float d = sqrtf(dist2)+0.001f;
            dir.x = dx/d; dir.z = dz/d;
            m.yaw = atan2f(dir.x, dir.z)*180.0f/PI;
            chasing = true;

            // Melee attack: hostile mobs really hurt the player now.
            float attackRange = (m.type==MobType::Enderman) ? 2.3f : 1.9f;
            if(dist2 < attackRange*attackRange && fabsf(dy) < 2.2f && m.attackCooldown<=0){
                int dmg = 2;
                if(m.type==MobType::Zombie) dmg=3;
                else if(m.type==MobType::Enderman) dmg=4;
                else if(m.type==MobType::Blaze) dmg=3;
                player.applyDamage(dmg);
                m.attackCooldown = 1.0f;
                m.attackAnim = 0.35f;
                hitEvents++;
                const char* who = "A mob";
                if(m.type==MobType::Zombie) who="Zombie";
                else if(m.type==MobType::Skeleton) who="Skeleton";
                else if(m.type==MobType::Enderman) who="Enderman";
                else if(m.type==MobType::Blaze) who="Blaze";
                lastHitMessage = std::string(who) + " hit you (-" + std::to_string(dmg) + " HP)";
            }
        } else {
            float a = deg2rad(m.wanderDir);
            dir.x = sinf(a); dir.z = cosf(a); m.yaw = m.wanderDir;
            if(frand01()<0.2f) speed*=0.2f;
        }
        m.vel.x = dir.x*speed;
        m.vel.z = dir.z*speed;
        m.vel.y -= 20.0f*dt;
        if(mobOnGround(world,m) && frand01()<0.01f) m.vel.y = 6.5f;

        Vec3 before = m.pos;
        moveMob(world, m, m.vel.x*dt, 0, 0);
        moveMob(world, m, 0, 0, m.vel.z*dt);
        moveMob(world, m, 0, m.vel.y*dt, 0);
        if(mobOnGround(world,m) && (fabsf(m.pos.x-before.x)+fabsf(m.pos.z-before.z) < 0.001f) && (dir.x!=0||dir.z!=0)){
            m.vel.y = 6.5f;
        }
        m.moving = (fabsf(m.pos.x-before.x)+fabsf(m.pos.z-before.z)) > 0.001f;
        if(m.moving) m.walkTime += dt*(chasing?9.0f:5.0f);
        if(m.pos.y < -20) m.dead=true;
    }
    clearFar(player.pos, 140.0f);
}

void MobSystem::spawnNatural(World& world, const Player& player){
    if(mobs.size() > 40) return;
    if(world.dim==Dimension::Nether){
        for(int i=0;i<4;i++){
            float ang=frand01()*2*PI, dist=12+frand01()*30;
            int x=(int)floorf(player.pos.x+cosf(ang)*dist);
            int z=(int)floorf(player.pos.z+sinf(ang)*dist);
            int y=world.heightAt(x,z)+1;
            if(y<4||y>=CHUNK_H-3) continue;
            if(!world.isSolid(x,y-1,z) || world.get(x,y,z)!=B_AIR || world.get(x,y+1,z)!=B_AIR) continue;
            float r=frand01();
            MobType t = (r<0.45f?MobType::Enderman:(r<0.80f?MobType::Blaze:MobType::Zombie));
            spawn(t,{(float)x+0.5f,(float)y,(float)z+0.5f});
        }
        return;
    }
    bool night = (world.timeOfDay > 0.78f || world.timeOfDay < 0.22f);
    for(int i=0;i<6;i++){
        float ang = frand01()*2*PI;
        float dist = 16 + frand01()*40;
        int x = (int)floorf(player.pos.x + cosf(ang)*dist);
        int z = (int)floorf(player.pos.z + sinf(ang)*dist);
        int y = world.heightAt(x,z)+1;
        if(y < 5 || y >= CHUNK_H-3) continue;
        // only spawn on dry solid ground with free space above (not in water/trees)
        if(!world.isSolid(x,y-1,z)) continue;
        if(world.get(x,y,z)!=B_AIR || world.get(x,y+1,z)!=B_AIR) continue;
        if(night){
            if(frand01()<0.7f) spawn(MobType::Zombie, {(float)x+0.5f,(float)y,(float)z+0.5f});
            else spawn(MobType::Skeleton, {(float)x+0.5f,(float)y,(float)z+0.5f});
        } else {
            float r=frand01();
            MobType t = (r<0.33f?MobType::Cow:(r<0.66f?MobType::Pig:MobType::Sheep));
            spawn(t, {(float)x+0.5f,(float)y,(float)z+0.5f});
        }
    }
}

void MobSystem::spawnVillagers(World& world, const Player& player){
    for(auto &v : world.villages){
        float ddx=(float)v.x-player.pos.x, ddz=(float)v.z-player.pos.z;
        if(ddx*ddx+ddz*ddz > 90.0f*90.0f) continue;
        int alive=0;
        for(auto &m : mobs){
            if(m.dead || m.type!=MobType::Villager) continue;
            float mx=m.pos.x-v.x, mz=m.pos.z-v.z;
            if(mx*mx+mz*mz < 22.0f*22.0f) alive++;
        }
        if(alive>0) continue;
        u32 h=hash32((u32)v.x*31u ^ (u32)v.z*17u ^ world.seed);
        int count=3+(int)(h%3u);
        for(int i=0;i<count;i++){
            h=hash32(h+0x9e3779b9u);
            int dir=(i + (int)(h%4u))%4;
            int step=6 + (int)((h>>8)%4u);
            int dx=dir==1?1:(dir==3?-1:0);
            int dz=dir==0?-1:(dir==2?1:0);
            int x=v.x+dx*step, z=v.z+dz*step;
            int y=v.height;
            if(!world.isSolid(x,y-1,z) || world.get(x,y,z)!=B_AIR) continue;
            spawn(MobType::Villager,{(float)x+0.5f,(float)y,(float)z+0.5f});
        }
    }
}
