#pragma once

#include <vector>

namespace voxel_mesh {

enum class Face { PosX, NegX, PosY, NegY, PosZ, NegZ };

struct Vertex {
    float x, y, z;
    float u, v;
};

struct Quad {
    int u = 0;
    int v = 0;
    int width = 0;
    int height = 0;
    int material = -1;
};

inline void appendVertex(std::vector<Vertex>& out, float x, float y, float z, float u, float v){
    out.push_back({x, y, z, u, v});
}

// Coordinates use one block as the unit. UVs deliberately use integer tile
// extents so GL_REPEAT keeps one texture tile per block after merging.
inline void appendFace(std::vector<Vertex>& out, Face face, float x, float y, float z,
                       float width, float height){
    switch(face){
    case Face::PosX:
        appendVertex(out, x+1, y,        z+width, 0,      height);
        appendVertex(out, x+1, y,        z,       width,  height);
        appendVertex(out, x+1, y+height, z,       width,  0);
        appendVertex(out, x+1, y+height, z+width, 0,      0);
        break;
    case Face::NegX:
        appendVertex(out, x, y,        z,       0,      height);
        appendVertex(out, x, y,        z+width, width,  height);
        appendVertex(out, x, y+height, z+width, width,  0);
        appendVertex(out, x, y+height, z,       0,      0);
        break;
    case Face::PosY:
        appendVertex(out, x,        y+1, z+height, 0,      height);
        appendVertex(out, x+width,  y+1, z+height, width,  height);
        appendVertex(out, x+width,  y+1, z,         width,  0);
        appendVertex(out, x,        y+1, z,         0,      0);
        break;
    case Face::NegY:
        appendVertex(out, x,        y, z,         0,      height);
        appendVertex(out, x+width,  y, z,         width,  height);
        appendVertex(out, x+width,  y, z+height, width,  0);
        appendVertex(out, x,        y, z+height, 0,      0);
        break;
    case Face::PosZ:
        appendVertex(out, x,        y,        z+1, 0,      height);
        appendVertex(out, x+width,  y,        z+1, width,  height);
        appendVertex(out, x+width,  y+height, z+1, width,  0);
        appendVertex(out, x,        y+height, z+1, 0,      0);
        break;
    case Face::NegZ:
        appendVertex(out, x+width,  y,        z, 0,      height);
        appendVertex(out, x,        y,        z, width,  height);
        appendVertex(out, x,        y+height, z, width,  0);
        appendVertex(out, x+width,  y+height, z, 0,      0);
        break;
    }
}

inline bool faceVisible(bool currentTransparent, int currentId, bool neighborTransparent, int neighborId){
    if(currentId < 0) return false;
    if(currentTransparent) return neighborId != currentId && (neighborId < 0 || neighborTransparent);
    return neighborId < 0 || neighborTransparent;
}

inline std::vector<Quad> greedyMerge(int width, int height, const std::vector<int>& cells){
    std::vector<Quad> result;
    if(width <= 0 || height <= 0 || cells.size() != static_cast<size_t>(width*height)) return result;

    std::vector<int> work = cells;
    for(int v=0; v<height; ++v){
        for(int u=0; u<width; ++u){
            int material = work[v*width+u];
            if(material < 0) continue;

            int run = 1;
            while(u+run < width && work[v*width+u+run] == material) ++run;

            int span = 1;
            bool canGrow = true;
            while(v+span < height && canGrow){
                for(int du=0; du<run; ++du){
                    if(work[(v+span)*width+u+du] != material){
                        canGrow = false;
                        break;
                    }
                }
                if(canGrow) ++span;
            }

            result.push_back({u, v, run, span, material});
            for(int dv=0; dv<span; ++dv)
                for(int du=0; du<run; ++du)
                    work[(v+dv)*width+u+du] = -2;
        }
    }
    return result;
}

} // namespace voxel_mesh
