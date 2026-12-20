#pragma once
#include "common.hpp"
#include "world.hpp"
#include "player.hpp"

enum class MobType : u8 { Cow, Pig, Sheep, Zombie, Skeleton, Villager, Enderman, Blaze };

struct Mob {
    u32 id=0;
    MobType type=MobType::Cow;
    Vec3 pos;
    Vec3 vel;
    float yaw=0;
    float hp=10;
    bool dead=false;
    float thinkTimer=0;
    float wanderDir=0;
    bool hostile=false;
    // Animation / combat feedback used by the 3D mob models.
    float walkTime=0;
    bool moving=false;
    float attackCooldown=0;
    float attackAnim=0;
    float hurtTime=0;
};

class MobSystem {
public:
    std::vector<Mob> mobs;
    u32 nextId=1;
    u32 hitEvents=0;               // consumed by main.cpp for HUD feedback
    std::string lastHitMessage;
    void update(World& world, Player& player, float dt);
    void spawnNatural(World& world, const Player& player);
    void spawnVillagers(World& world, const Player& player);
    void spawn(MobType t, const Vec3& pos);
    void clearFar(const Vec3& center, float dist);
};
