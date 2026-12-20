#pragma once
#include "common.hpp"
#include "world.hpp"

struct Inventory {
    std::array<ItemStack, 36> slots{}; // 0-8 hotbar, 9-35 main
    std::array<ItemStack, 4> armor{};  // helmet,chest,legs,boots
    int selected = 0; // hotbar 0-8

    ItemStack& hotbar(int i){ return slots[clampi(i,0,8)]; }
    bool add(const ItemStack& in);
    int countItem(u16 id) const;
    bool removeItem(u16 id, int n);
};

class Player {
public:
    Vec3 pos{0,70,0};
    Vec3 vel{0,0,0};
    float yaw=0, pitch=0; // degrees
    float eyeHeight = 1.62f;
    bool onGround=false;
    bool flying=false;
    int hp=20;
    int hunger=20;
    float hungerTimer=0;
    float fallDist=0;
    bool thirdPerson=false;
    bool sprint=false;
    float swingTime=0; // reset on click, increases while the arm swings
    Inventory inv;
    IVec3 home{0,70,0};
    bool hasHome=false;
    std::string name="Player";
    Dimension dimension = Dimension::Overworld;

    AABB aabb() const {
        return {pos.x-0.3f, pos.y, pos.z-0.3f, pos.x+0.3f, pos.y+1.8f, pos.z+0.3f};
    }
    Vec3 eyePos() const { return {pos.x, pos.y + eyeHeight, pos.z}; }
    Vec3 lookDir() const;
    void update(World& world, float dt, const struct InputState& in, bool uiCaptured);
    void applyDamage(int dmg);
    void respawn(World& world);
};