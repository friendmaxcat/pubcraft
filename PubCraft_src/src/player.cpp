#include "player.hpp"
#include "platform.hpp"
#include "math.hpp"

static bool isKey(const InputState& in, int vk){ return vk>=0 && vk<256 && in.keys[vk]; }

Vec3 Player::lookDir() const {
    float cy = cosf(deg2rad(yaw)), sy=sinf(deg2rad(yaw));
    float cp = cosf(deg2rad(pitch)), sp=sinf(deg2rad(pitch));
    return { sy*cp, -sp, -cy*cp };
}

bool Inventory::add(const ItemStack& in){
    if(in.id==I_NONE || in.count==0) return false;
    ItemInfo info = itemInfo(in.id);
    int left = in.count;
    // stack into existing
    for(auto &s: slots){
        if(left<=0) break;
        if(s.id==in.id && s.count < info.maxStack){
            int can = info.maxStack - s.count;
            int take = std::min(can,left);
            s.count += (u8)take; left -= take;
        }
    }
    // empty slots
    for(auto &s: slots){
        if(left<=0) break;
        if(s.id==I_NONE || s.count==0){
            int take = std::min((int)info.maxStack,left);
            s.id = in.id; s.count=(u8)take; s.dmg=in.dmg; left-=take;
        }
    }
    return left==0;
}
int Inventory::countItem(u16 id) const {
    int n=0; for(auto &s: slots) if(s.id==id) n+=s.count; return n;
}
bool Inventory::removeItem(u16 id, int n){
    if(countItem(id) < n) return false;
    for(auto &s: slots){
        if(n<=0) break;
        if(s.id==id){ int take=std::min((int)s.count,n); s.count-= (u8)take; n-=take; if(s.count==0){s.id=I_NONE; s.dmg=0;} }
    }
    return true;
}

static void moveAxis(World& world, Player& p, float dx, float dy, float dz){
    const float EPS = 0.001f;
    const float HW = 0.3f, HEIGHT = 1.8f;
    // Each axis is resolved separately: move first, then push the player out of
    // every block that now overlaps along that axis only.
    if(dx!=0){
        p.pos.x += dx;
        AABB box = p.aabb();
        auto cols = world.nearbyAABBs(box);
        for(auto &c: cols){
            box = p.aabb();
            if(!aabbIntersects(box,c)) continue;
            if(dx>0) p.pos.x = c.minx - HW - EPS;
            else     p.pos.x = c.maxx + HW + EPS;
        }
    }
    if(dz!=0){
        p.pos.z += dz;
        AABB box = p.aabb();
        auto cols = world.nearbyAABBs(box);
        for(auto &c: cols){
            box = p.aabb();
            if(!aabbIntersects(box,c)) continue;
            if(dz>0) p.pos.z = c.minz - HW - EPS;
            else     p.pos.z = c.maxz + HW + EPS;
        }
    }
    if(dy!=0){
        p.pos.y += dy;
        AABB box = p.aabb();
        auto cols = world.nearbyAABBs(box);
        bool hit=false;
        for(auto &c: cols){
            box = p.aabb();
            if(!aabbIntersects(box,c)) continue;
            hit=true;
            if(dy>0) p.pos.y = c.miny - HEIGHT - EPS;   // head hits the ceiling
            else { p.pos.y = c.maxy + EPS; p.onGround = true; } // feet land on the floor
        }
        if(dy<0 && !hit) p.onGround=false;
        if(hit) p.vel.y = 0;
    }
}

void Player::update(World& world, float dt, const InputState& in, bool uiCaptured){
    // mouse look
    if(!uiCaptured){
        yaw += in.mouseDX * 0.12f;
        pitch += in.mouseDY * 0.12f;
        pitch = clampf(pitch, -89.0f, 89.0f);
    }

    float speed = 4.3f;
    if(isKey(in, VK_CONTROL)) sprint=true; else sprint=false;
    if(sprint) speed = 6.0f;
    if(flying) speed = 10.0f;

    float cy = cosf(deg2rad(yaw)), sy=sinf(deg2rad(yaw));
    Vec3 forward = {sy,0,-cy};
    Vec3 right = {cy,0,sy};
    Vec3 wish{0,0,0};
    if(!uiCaptured){
        if(isKey(in,'W')) wish += forward;
        if(isKey(in,'S')) wish = wish - forward;
        if(isKey(in,'D')) wish += right;
        if(isKey(in,'A')) wish = wish - right;
        if(flying){
            if(isKey(in,VK_SPACE)) wish.y += 1;
            if(isKey(in,VK_SHIFT)) wish.y -= 1;
        }
    }
    float wl = sqrtf(wish.x*wish.x + wish.y*wish.y + wish.z*wish.z);
    if(wl>0.0001f){ wish.x/=wl; wish.y/=wl; wish.z/=wl; }
    vel.x = wish.x * speed;
    vel.z = wish.z * speed;
    if(flying){
        vel.y = wish.y * speed;
        onGround=false;
    } else {
        vel.y -= 20.0f * dt; // gravity
        if(vel.y < -50) vel.y = -50;
        if(onGround && !uiCaptured && isKey(in,VK_SPACE)){
            vel.y = 7.8f; onGround=false;
        }
    }

    // hunger drain
    hungerTimer += dt;
    if(hungerTimer > 20.0f){ hungerTimer=0; if(hunger>0) hunger--; else if(hp>1) { hp--; } }
    if(hunger>16 && hp<20) { /* slow regen handled simply */ if(((int)(hungerTimer*100))%200==0) hp = std::min(20,hp+1); }

    float oldY = pos.y;
    float dx = vel.x*dt, dy = vel.y*dt, dz = vel.z*dt;
    // Split large moves into short sub-steps so a long frame cannot tunnel
    // through a block (the player is 1.8 blocks tall and blocks are 1 high).
    float maxStep = std::max(std::max(fabsf(dx), fabsf(dy)), fabsf(dz));
    int steps = std::max(1, (int)ceilf(maxStep / 0.35f));
    for(int i=0;i<steps;i++){
        moveAxis(world, *this, dx/(float)steps, 0, 0);
        moveAxis(world, *this, 0, 0, dz/(float)steps);
        moveAxis(world, *this, 0, dy/(float)steps, 0);
    }

    if(!onGround){
        if(pos.y < oldY) fallDist += (oldY-pos.y);
    } else {
        if(fallDist > 3.5f){ int dmg = (int)(fallDist - 3.5f); if(dmg>0) applyDamage(dmg); }
        fallDist = 0;
    }

    // void / lava damage simple
    if(pos.y < -10){ applyDamage(2); if(hp<=0) respawn(world); }
}

void Player::applyDamage(int dmg){
    if(dmg<=0) return;
    hp -= dmg;
    if(hp < 0) hp = 0;
}

void Player::respawn(World& world){
    if(hasHome){ pos = Vec3((float)home.x+0.5f, (float)home.y+1.0f, (float)home.z+0.5f); }
    else {
        int sx=0, sz=0; int sy = world.heightAt(sx,sz)+2;
        pos = {(float)sx+0.5f,(float)sy,(float)sz+0.5f};
    }
    vel = {0,0,0}; hp=20; hunger=20; fallDist=0;
}
