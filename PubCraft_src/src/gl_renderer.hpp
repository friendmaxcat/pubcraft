#pragma once
#include "common.hpp"
#include "math.hpp"
#include "world.hpp"
#include <gl/GL.h>
#include <gl/GLU.h>
#include "voxel_mesh.hpp"

struct Texture {
    GLuint id = 0;
    int w=0,h=0;
};

// One textured box from a Minecraft-style entity skin.  Positions are in
// block units; u/v/w/h/d are pixel rectangles in the skin texture.
struct SkinBox {
    Vec3 origin{0,0,0};
    Vec3 size{1,1,1};
    Vec3 pivot{0,0,0};   // local point used for limb swing
    float pitch=0;       // radians, around local X
    int u=0, v=0;        // texture offset (top-left pixels)
    int w=8, h=8, d=8;   // pixel dimensions, used for the six UV rectangles
};

class Renderer {
public:
    bool init();
    void shutdown();
    void resize(int w,int h);
    void beginFrame(float skyR,float skyG,float skyB);
    void set3D(const Vec3& camPos, float yaw, float pitch, float fov, bool thirdPerson);
    void set2D(int w,int h);
    void drawWorld(World& world, Dimension dim, const Vec3& camPos, int radius = 6);
    void clearWorldCache();
    void drawBlockHighlight(const IVec3& b, const Vec3& camPos);
    void drawBlockBreak(const IVec3& b, int stage); // stage 0..9, Minecraft-style crack overlay
    void drawCube(float x,float y,float z,float s, GLuint tex, bool alpha=false);
    void drawSkinBox(GLuint tex, const Vec3& worldPos, float yaw, const SkinBox& box,
                     int texW=64, int texH=64, float red=1, float green=1, float blue=1);
    void drawBillboard(const Vec3& pos, float w, float h, GLuint tex, const Vec3& camPos);
    void drawText(float x,float y, const std::string& text, unsigned char r=255,unsigned char g=255,unsigned char b=255,unsigned char a=255, float scale=2.0f);
    void drawRect(float x,float y,float w,float h, float r,float g,float b,float a);
    void drawTexRect(float x,float y,float w,float h, GLuint tex, float u0=0,float v0=0,float u1=1,float v1=1, float r=1,float g=1,float b=1,float a=1);
    GLuint texture(const std::string& name); // block/item/gui name without path/ext
    GLuint textureFromPath(const std::string& path);
    void drawItemIcon(u16 itemId, float x,float y,float s);

    int viewW=1280, viewH=720;
    float fogDist = 140.0f;
    bool fancyLeaves = true;
private:
    struct ChunkMesh {
        GLuint opaqueList = 0;
        GLuint transparentList = 0;
        bool valid = false;
        int cx = 0, cz = 0;
    };
    struct FrustumPlane { float x=0, y=0, z=0, d=0; };
    FrustumPlane m_frustum[6];
    void updateFrustum();
    bool chunkInFrustum(int cx, int cz) const;
    std::unordered_map<i64, ChunkMesh> m_chunkMeshes;
    void buildChunkMesh(World& world, Chunk& c, ChunkMesh& mesh);
    std::unordered_map<std::string, Texture> m_tex;
    GLuint loadTextureFile(const std::string& path, bool nearest=true, bool clamp=false);
    GLuint whiteTex = 0;
    std::string m_root;
};
