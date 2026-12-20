#pragma once
#include "common.hpp"
#include <cstring>

struct Mat4 {
    float m[16];
    static Mat4 identity(){ Mat4 r{}; r.m[0]=r.m[5]=r.m[10]=r.m[15]=1; return r; }
    static Mat4 perspective(float fovyDeg, float aspect, float zn, float zf){
        float f = 1.0f / tanf(fovyDeg * PI / 360.0f);
        Mat4 r{}; r.m[0]=f/aspect; r.m[5]=f; r.m[10]=(zf+zn)/(zn-zf); r.m[11]=-1; r.m[14]=(2*zf*zn)/(zn-zf); return r;
    }
    static Mat4 ortho(float l,float rgt,float b,float t,float n,float f){
        Mat4 r=identity();
        r.m[0]=2.0f/(rgt-l); r.m[5]=2.0f/(t-b); r.m[10]=-2.0f/(f-n);
        r.m[12]=-(rgt+l)/(rgt-l); r.m[13]=-(t+b)/(t-b); r.m[14]=-(f+n)/(f-n); return r;
    }
    static Mat4 translate(float x,float y,float z){ Mat4 r=identity(); r.m[12]=x; r.m[13]=y; r.m[14]=z; return r; }
    static Mat4 scale(float x,float y,float z){ Mat4 r{}; r.m[0]=x; r.m[5]=y; r.m[10]=z; r.m[15]=1; return r; }
};

inline float deg2rad(float d){ return d * PI / 180.0f; }

struct Frustum {
    // planes as nx,ny,nz,d
    float p[6][4];
};

inline void normalizePlane(float pl[4]){
    float l = sqrtf(pl[0]*pl[0]+pl[1]*pl[1]+pl[2]*pl[2]); if(l>0){pl[0]/=l;pl[1]/=l;pl[2]/=l;pl[3]/=l;}
}