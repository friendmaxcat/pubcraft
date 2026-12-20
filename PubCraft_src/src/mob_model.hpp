#pragma once

#include "gl_renderer.hpp"
#include "mob.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

// Minecraft-style textured box models for every mob.  All model coordinates
// are in skin pixels (16 pixels = 1 block), so the UV layout of the vanilla
// entity skins can be reused directly.
namespace mob_model {

constexpr float UNIT = 1.0f / 16.0f;

inline void addBox(std::vector<SkinBox>& out,
                   float ox, float oy, float oz, float w, float h, float d,
                   int u, int v, int pw, int ph, int pd,
                   float pivotX = 0, float pivotY = 0, float pivotZ = 0,
                   float pitch = 0){
    SkinBox b;
    b.origin = {ox*UNIT, oy*UNIT, oz*UNIT};
    b.size   = {w*UNIT,  h*UNIT,  d*UNIT};
    b.pivot  = {pivotX*UNIT, pivotY*UNIT, pivotZ*UNIT};
    b.pitch  = pitch;
    b.u=u; b.v=v; b.w=pw; b.h=ph; b.d=pd;
    out.push_back(b);
}

inline void addHumanoid(std::vector<SkinBox>& out, const Mob& m, bool villager){
    const float swing = m.moving ? sinf(m.walkTime)*0.55f : 0.0f;
    const float attack = m.attackAnim>0 ? std::min(1.0f, m.attackAnim/0.35f) : 0.0f;
    const float armPitch = attack*1.25f;

    addBox(out, -4,24,-4, 8,8,8,   0, 0, 8,8,8);       // head
    addBox(out, -4,12,-2, 8,12,4, 16,16, 8,12,4);      // torso
    // Arms hang from the shoulders; +pitch swings them forward.
    addBox(out,  4,12,-2, 4,12,4, 40,16, 4,12,4,  4,24,-2, armPitch + swing*0.35f);
    addBox(out, -8,12,-2, 4,12,4, 40,16, 4,12,4, -4,24,-2, armPitch - swing*0.35f);
    // Legs swing from the hips in opposite phases.
    addBox(out, -4, 0,-2, 4,12,4,  0,16, 4,12,4, -2,12,-2, -swing);
    addBox(out,  0, 0,-2, 4,12,4,  0,16, 4,12,4,  2,12,-2,  swing);

    if(villager){
        addBox(out, -1,22,-6, 2,4,3, 24,0, 2,4,3);     // long nose
    }
}

inline void addCow(std::vector<SkinBox>& out, const Mob& m){
    const float swing = m.moving ? sinf(m.walkTime)*0.45f : 0.0f;
    addBox(out, -4, 6,-8, 8,8,16, 18, 4, 8,8,16);      // body
    addBox(out, -3,10,-11, 6,6,5,   0, 0, 6,6,5);      // head
    addBox(out, -2, 9,-13, 4,3,2,   0,12, 4,3,2);      // muzzle
    const float leg[4][2] = {{-3,-6},{1,-6},{-3,4},{1,4}};
    for(int i=0;i<4;i++){
        float x=leg[i][0], z=leg[i][1];
        addBox(out, x,0,z, 4,6,4, 0,16, 4,6,4, x+2,6,z+2, (i%2)?swing:-swing);
    }
    addBox(out, -4,16,-11, 2,2,2, 22,0, 2,2,2);       // horns
    addBox(out,  2,16,-11, 2,2,2, 22,0, 2,2,2);
}

inline void addPig(std::vector<SkinBox>& out, const Mob& m){
    const float swing = m.moving ? sinf(m.walkTime)*0.45f : 0.0f;
    addBox(out, -4,6,-8, 8,8,16,  0, 0, 8,8,16);      // body
    addBox(out, -4,8,-13, 8,8,6,   0,16, 8,8,6);      // head
    addBox(out, -2,9,-14, 4,3,2,  24, 0, 4,3,2);      // snout
    const float leg[4][2] = {{-3,-6},{1,-6},{-3,4},{1,4}};
    for(int i=0;i<4;i++){
        float x=leg[i][0], z=leg[i][1];
        addBox(out, x,0,z, 4,6,4, 0,16, 4,6,4, x+2,6,z+2, (i%2)?swing:-swing);
    }
}

inline void addSheep(std::vector<SkinBox>& out, const Mob& m){
    const float swing = m.moving ? sinf(m.walkTime)*0.45f : 0.0f;
    addBox(out, -4,4,-8, 8,12,16, 0, 0, 8,12,16);     // wool body
    addBox(out, -3,14,-11, 6,6,5,  0,16, 6,6,5);      // head
    const float leg[4][2] = {{-3,-6},{1,-6},{-3,4},{1,4}};
    for(int i=0;i<4;i++){
        float x=leg[i][0], z=leg[i][1];
        addBox(out, x,0,z, 4,8,4, 0,16, 4,8,4, x+2,8,z+2, (i%2)?swing:-swing);
    }
}

inline void addBlaze(std::vector<SkinBox>& out, const Mob& m){
    (void)m;
    for(int i=0;i<12;i++){
        float a = (float)i * 3.14159265f / 6.0f;
        float x = cosf(a)*3.2f - 1.0f;
        float z = sinf(a)*3.2f - 1.0f;
        addBox(out, x,7,z, 2,13,2, (i%4)*8, 0, 2,13,2);
    }
    addBox(out, -4,19,-4, 8,8,8, 0,0, 8,8,8);
}

inline std::vector<SkinBox> build(const Mob& m){
    std::vector<SkinBox> out;
    switch(m.type){
    case MobType::Cow:      addCow(out,m); break;
    case MobType::Pig:      addPig(out,m); break;
    case MobType::Sheep:    addSheep(out,m); break;
    case MobType::Villager: addHumanoid(out,m,true); break;
    case MobType::Enderman: addHumanoid(out,m,false); break;
    case MobType::Blaze:    addBlaze(out,m); break;
    default:                addHumanoid(out,m,false); break; // zombie / skeleton
    }
    return out;
}

inline const char* textureName(MobType t){
    switch(t){
    case MobType::Cow:      return "cow/cow_temperate";
    case MobType::Pig:      return "pig/pig_temperate";
    case MobType::Sheep:    return "sheep/sheep";
    case MobType::Villager: return "villager/villager";
    case MobType::Skeleton: return "skeleton/skeleton";
    case MobType::Enderman: return "enderman/enderman";
    case MobType::Blaze:    return "blaze/blaze";
    default:                return "zombie/zombie";
    }
}

inline int skinHeight(MobType t){
    switch(t){
    case MobType::Sheep:
    case MobType::Skeleton:
    case MobType::Enderman:
    case MobType::Blaze: return 32;
    default:             return 64;
    }
}

inline const char* mobName(MobType t){
    switch(t){
    case MobType::Cow:      return "Cow";
    case MobType::Pig:      return "Pig";
    case MobType::Sheep:    return "Sheep";
    case MobType::Zombie:   return "Zombie";
    case MobType::Skeleton: return "Skeleton";
    case MobType::Villager: return "Villager";
    case MobType::Enderman: return "Enderman";
    case MobType::Blaze:    return "Blaze";
    default:                return "Mob";
    }
}

inline void draw(Renderer& r, const Mob& m){
    GLuint tex = r.texture(textureName(m.type));
    std::vector<SkinBox> boxes = build(m);
    float red=1.0f, green=1.0f, blue=1.0f;
    if(m.hurtTime>0){
        float f = std::min(1.0f, m.hurtTime/0.25f);
        green = 1.0f - 0.55f*f;
        blue  = 1.0f - 0.55f*f;
    }
    for(const auto& box : boxes)
        r.drawSkinBox(tex, m.pos, m.yaw, box, 64, skinHeight(m.type), red, green, blue);
}

} // namespace mob_model
