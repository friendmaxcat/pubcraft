#include "gl_renderer.hpp"
#include "platform.hpp"
#include <cstring>
#include <map>
#include <wincodec.h>
#include <objbase.h>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#include "third_party/stb_easy_font.h"

static GLuint makeTexFromPixels(const unsigned char* data,int w,int h,bool nearest,bool clamp){
    GLuint id=0; glGenTextures(1,&id); glBindTexture(GL_TEXTURE_2D,id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nearest?GL_NEAREST:GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearest?GL_NEAREST:GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp?GL_CLAMP:GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp?GL_CLAMP:GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
    return id;
}

static bool loadImageWIC(const std::string& path, std::vector<unsigned char>& out, int& w, int& h){
    out.clear(); w=h=0;
    static bool comInit=false;
    if(!comInit){ CoInitializeEx(NULL, COINIT_MULTITHREADED); comInit=true; }
    IWICImagingFactory* factory=nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if(FAILED(hr) || !factory) return false;
    std::wstring wp = toWide(path);
    IWICBitmapDecoder* decoder=nullptr;
    hr = factory->CreateDecoderFromFilename(wp.c_str(), NULL, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
    if(FAILED(hr) || !decoder){ factory->Release(); return false; }
    IWICBitmapFrameDecode* frame=nullptr;
    hr = decoder->GetFrame(0, &frame);
    if(FAILED(hr) || !frame){ decoder->Release(); factory->Release(); return false; }
    IWICFormatConverter* conv=nullptr;
    hr = factory->CreateFormatConverter(&conv);
    if(FAILED(hr) || !conv){ frame->Release(); decoder->Release(); factory->Release(); return false; }
    hr = conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
    if(FAILED(hr)){ conv->Release(); frame->Release(); decoder->Release(); factory->Release(); return false; }
    UINT uw=0,uh=0; conv->GetSize(&uw,&uh); w=(int)uw; h=(int)uh;
    if(w<=0||h<=0||w>4096||h>4096){ conv->Release(); frame->Release(); decoder->Release(); factory->Release(); return false; }
    out.resize((size_t)w*h*4);
    hr = conv->CopyPixels(NULL, (UINT)w*4, (UINT)out.size(), out.data());
    conv->Release(); frame->Release(); decoder->Release(); factory->Release();
    return SUCCEEDED(hr);
}

bool Renderer::init(){
    // find root
    m_root = fs::current_path().string();
    // white texture
    unsigned char px[4] = {255,255,255,255};
    whiteTex = makeTexFromPixels(px,1,1,true,true);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.1f);
    return true;
}
void Renderer::shutdown(){
    clearWorldCache();
    for(auto &kv : m_tex){ if(kv.second.id) glDeleteTextures(1,&kv.second.id); }
    m_tex.clear();
    if(whiteTex){ glDeleteTextures(1,&whiteTex); whiteTex=0; }
}

void Renderer::clearWorldCache(){
    for(auto &kv : m_chunkMeshes){
        if(kv.second.opaqueList) glDeleteLists(kv.second.opaqueList,1);
        if(kv.second.transparentList) glDeleteLists(kv.second.transparentList,1);
    }
    m_chunkMeshes.clear();
}

void Renderer::resize(int w,int h){ viewW=w; viewH=h; glViewport(0,0,w,h); }

void Renderer::beginFrame(float skyR,float skyG,float skyB){
    glClearColor(skyR,skyG,skyB,1.0f);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}

GLuint Renderer::loadTextureFile(const std::string& path, bool nearest, bool clamp){
    int w=0,h=0;
    std::vector<unsigned char> data;
    if(!loadImageWIC(path, data, w,h)){
        // generate placeholder
        unsigned char ph[16*16*4];
        for(int y=0;y<16;y++) for(int x=0;x<16;x++){
            bool chk=((x/4+y/4)%2)==0; int i=(y*16+x)*4;
            ph[i+0]=chk?200:120; ph[i+1]=chk?80:40; ph[i+2]=chk?200:120; ph[i+3]=255;
        }
        return makeTexFromPixels(ph,16,16,true,true);
    }
    return makeTexFromPixels(data.data(),w,h,nearest,clamp);
}

GLuint Renderer::textureFromPath(const std::string& path){
    auto it = m_tex.find(path);
    if(it!=m_tex.end()) return it->second.id;
    Texture t; t.id = loadTextureFile(path, true, false);
    m_tex[path]=t; return t.id;
}

GLuint Renderer::texture(const std::string& name){
    if(name.empty()) return whiteTex;
    auto it = m_tex.find(name);
    if(it!=m_tex.end()) return it->second.id;
    // search common locations
    std::vector<std::string> candidates = {
        "textures/block/"+name+".png",
        "textures/item/"+name+".png",
        "textures/gui/"+name+".png",
        "textures/entity/"+name+".png",
        "textures/"+name+".png",
        "textures/gui/sprites/"+name+".png",
    };
    for(auto &p : candidates){
        if(fs::exists(p)){
            // Entity skins are atlases: clamping avoids one face wrapping into
            // a completely different part of the skin when UVs reach an edge.
            bool clamp = p.find("textures/entity/") != std::string::npos;
            Texture t; t.id = loadTextureFile(p, true, clamp); t.w=t.h=0; m_tex[name]=t; return t.id;
        }
    }
    // fallback: try recursive search by filename (cached by name) - limited
    // not doing full recursive scan for perf; just return placeholder
    Texture t; t.id = loadTextureFile("textures/block/"+name+".png", true, false);
    m_tex[name]=t; return t.id;
}

static void glPerspective(float fovy, float aspect, float zn, float zf){
    float f = 1.0f / tanf(fovy * PI / 360.0f);
    float m[16] = {f/aspect,0,0,0, 0,f,0,0, 0,0,(zf+zn)/(zn-zf),-1, 0,0,(2*zf*zn)/(zn-zf),0};
    glMultMatrixf(m);
}

void Renderer::set3D(const Vec3& camPos, float yaw, float pitch, float fov, bool thirdPerson){
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glPerspective(fov, (float)viewW/(float)std::max(1,viewH), 0.1f, 500.0f);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    float cy = cosf(deg2rad(yaw)), sy=sinf(deg2rad(yaw));
    float cp = cosf(deg2rad(pitch)), sp=sinf(deg2rad(pitch));
    Vec3 forward = { sy*cp, -sp, -cy*cp };
    Vec3 eye = camPos;
    if(thirdPerson){ eye = camPos - forward*4.0f; eye.y += 0.5f; }
    Vec3 center = eye + forward;
    gluLookAt(eye.x,eye.y,eye.z, center.x,center.y,center.z, 0,1,0);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);
}

void Renderer::set2D(int w,int h){
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glOrtho(0,w,h,0,-1,1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glColor4f(1,1,1,1);
}

// Faces are grouped by texture in CPU buffers, then each material is emitted
// by one GL_QUADS batch inside its chunk display list.
using MeshBatches = std::map<GLuint, std::vector<voxel_mesh::Vertex>>;

static GLuint textureForFace(Renderer* renderer, const BlockInfo& bi, int face){
    if(face==2) return renderer->texture(bi.texTop[0] ? bi.texTop : bi.texSide);
    if(face==3) return renderer->texture(bi.texBottom[0] ? bi.texBottom : bi.texTop);
    return renderer->texture(bi.texSide[0] ? bi.texSide : bi.texTop);
}

void Renderer::updateFrustum(){
    float projection[16], modelview[16], clip[16];
    glGetFloatv(GL_PROJECTION_MATRIX, projection);
    glGetFloatv(GL_MODELVIEW_MATRIX, modelview);
    for(int row=0; row<4; ++row)
        for(int col=0; col<4; ++col)
            clip[col*4+row] = projection[row] * modelview[col*4] + projection[4+row] * modelview[col*4+1] +
                              projection[8+row] * modelview[col*4+2] + projection[12+row] * modelview[col*4+3];
    const int signs[6][2]={{3,1},{3,-1},{0,1},{0,-1},{1,1},{1,-1}};
    for(int i=0;i<6;++i){
        const int row=signs[i][0], sign=signs[i][1];
        FrustumPlane& p=m_frustum[i];
        p.x=clip[3]+sign*clip[row]; p.y=clip[7]+sign*clip[4+row];
        p.z=clip[11]+sign*clip[8+row]; p.d=clip[15]+sign*clip[12+row];
        float length=sqrtf(p.x*p.x+p.y*p.y+p.z*p.z);
        if(length>0){ p.x/=length; p.y/=length; p.z/=length; p.d/=length; }
    }
}

bool Renderer::chunkInFrustum(int cx, int cz) const{
    const float x0=(float)(cx*CHUNK_SIZE), x1=x0+CHUNK_SIZE;
    const float z0=(float)(cz*CHUNK_SIZE), z1=z0+CHUNK_SIZE;
    for(const FrustumPlane& p:m_frustum){
        float x=p.x>=0?x1:x0, y=p.y>=0?(float)CHUNK_H:0.0f, z=p.z>=0?z1:z0;
        if(p.x*x+p.y*y+p.z*z+p.d<0) return false;
    }
    return true;
}

void Renderer::buildChunkMesh(World& world, Chunk& c, ChunkMesh& mesh){
    if(!mesh.opaqueList) mesh.opaqueList = glGenLists(1);
    if(!mesh.transparentList) mesh.transparentList = glGenLists(1);
    const int bx0=c.cx*CHUNK_SIZE, bz0=c.cz*CHUNK_SIZE;
    const Chunk* neighbors[4]={world.getChunk(c.cx+1,c.cz),world.getChunk(c.cx-1,c.cz),
                               world.getChunk(c.cx,c.cz+1),world.getChunk(c.cx,c.cz-1)};
    for(int i=0;i<4;++i) if(neighbors[i] && !neighbors[i]->generated) neighbors[i]=nullptr;
    MeshBatches opaque, transparent;
    auto blockAt=[&](int x,int y,int z)->u8{
        if(y<0 || y>=CHUNK_H) return B_AIR;
        if(x>=0 && x<CHUNK_SIZE && z>=0 && z<CHUNK_SIZE) return c.at(x,y,z);
        if(x<0 && neighbors[1]) return neighbors[1]->at(CHUNK_SIZE-1,y,z);
        if(x>=CHUNK_SIZE && neighbors[0]) return neighbors[0]->at(0,y,z);
        if(z<0 && neighbors[3]) return neighbors[3]->at(x,y,CHUNK_SIZE-1);
        if(z>=CHUNK_SIZE && neighbors[2]) return neighbors[2]->at(x,y,0);
        return B_AIR;
    };
    const voxel_mesh::Face faces[6]={voxel_mesh::Face::PosX,voxel_mesh::Face::NegX,
        voxel_mesh::Face::PosY,voxel_mesh::Face::NegY,voxel_mesh::Face::PosZ,voxel_mesh::Face::NegZ};
    const int delta[6][3]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};

    for(int f=0;f<6;++f){
        const int width=(f<2)?CHUNK_SIZE:((f<4)?CHUNK_SIZE:CHUNK_SIZE);
        const int height=(f<2)?CHUNK_H:((f<4)?CHUNK_SIZE:CHUNK_H);
        const int slices=(f<2)?CHUNK_SIZE:((f<4)?CHUNK_H:CHUNK_SIZE);
        for(int slice=0;slice<slices;++slice){
            std::vector<int> masks[2]={std::vector<int>((size_t)width*height,-1),std::vector<int>((size_t)width*height,-1)};
            for(int v=0;v<height;++v) for(int u=0;u<width;++u){
                int x=0,y=0,z=0;
                if(f<2){ x=slice; y=v; z=u; }
                else if(f<4){ x=u; y=slice; z=v; }
                else { x=u; y=v; z=slice; }
                u8 id=blockAt(x,y,z); if(id==B_AIR || id>=B_COUNT) continue;
                const BlockInfo& bi=blockInfo((BlockId)id);
                u8 nb=blockAt(x+delta[f][0],y+delta[f][1],z+delta[f][2]);
                bool neighborTransparent=nb!=B_AIR && nb<B_COUNT && blockInfo((BlockId)nb).transparent;
                if(!voxel_mesh::faceVisible(bi.transparent,(int)id,neighborTransparent,nb==B_AIR?-1:(int)nb)) continue;
                const int cell=v*width+u;
                const bool trans=(id==B_WATER || id==B_GLASS || id==B_LAVA || id==B_PORTAL);
                GLuint tex=textureForFace(this,bi,f);
                masks[trans?1:0][cell]=(int)tex;
            }
            for(int pass=0;pass<2;++pass){
                for(const voxel_mesh::Quad& q:voxel_mesh::greedyMerge(width,height,masks[pass])){
                    int x=0,y=0,z=0;
                    if(f<2){ x=slice; y=q.v; z=q.u; }
                    else if(f<4){ x=q.u; y=slice; z=q.v; }
                    else { x=q.u; y=q.v; z=slice; }
                    const float plane=(float)slice+((f%2==0)?1.0f:0.0f);
                    if(f<2) x=(int)plane;
                    else if(f<4) y=(int)plane;
                    else z=(int)plane;
                    std::vector<voxel_mesh::Vertex>& out=(pass==0?opaque:transparent)[(GLuint)q.material];
                    const float w=(float)q.width,h=(float)q.height;
                    if(f<2) voxel_mesh::appendFace(out,faces[f],(float)(bx0+x-((f==0)?1:0)),(float)y,(float)(bz0+z),w,h);
                    else if(f<4) voxel_mesh::appendFace(out,faces[f],(float)(bx0+x),(float)(y-((f==2)?1:0)),(float)(bz0+z),w,h);
                    else voxel_mesh::appendFace(out,faces[f],(float)(bx0+x),(float)y,(float)(bz0+z-((f==4)?1:0)),w,h);
                }
            }
        }
    }

    const GLuint waterTexture=texture("water_still");
    auto compile=[&](GLuint list, MeshBatches& batches, bool transparentPass){
        glNewList(list,GL_COMPILE);
        glEnable(GL_TEXTURE_2D); glColor4f(1,1,1,1);
        if(transparentPass){ glEnable(GL_BLEND); glDepthMask(GL_FALSE); }
        else { glDisable(GL_BLEND); }
        glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER,0.1f);
        for(auto& batch:batches){
            glBindTexture(GL_TEXTURE_2D,batch.first);
            if(transparentPass && batch.first==waterTexture) glColor4f(0.7f,0.85f,1.0f,0.55f);
            else if(transparentPass) glColor4f(1,1,1,0.9f);
            else glColor4f(1,1,1,1);
            glBegin(GL_QUADS);
            for(const auto& v:batch.second){ glTexCoord2f(v.u,v.v); glVertex3f(v.x,v.y,v.z); }
            glEnd();
        }
        glColor4f(1,1,1,1);
        if(transparentPass) glDepthMask(GL_TRUE);
        glEndList();
    };
    compile(mesh.opaqueList,opaque,false);
    compile(mesh.transparentList,transparent,true);
    mesh.valid=true;
}

void Renderer::drawWorld(World& world, Dimension, const Vec3& camPos, int radius){
    int ccx=(int)floorf(camPos.x/CHUNK_SIZE), ccz=(int)floorf(camPos.z/CHUNK_SIZE);
    radius=clampi(radius,1,12);
    updateFrustum();
    for(auto it=m_chunkMeshes.begin();it!=m_chunkMeshes.end();){
        int dx=it->second.cx-ccx, dz=it->second.cz-ccz;
        if(abs(dx)>radius+2 || abs(dz)>radius+2){
            if(it->second.opaqueList) glDeleteLists(it->second.opaqueList,1);
            if(it->second.transparentList) glDeleteLists(it->second.transparentList,1);
            it=m_chunkMeshes.erase(it);
        } else ++it;
    }
    struct CRef{Chunk* c; int dx,dz;}; std::vector<CRef> refs;
    refs.reserve((radius*2+1)*(radius*2+1));
    for(int dz=-radius;dz<=radius;++dz) for(int dx=-radius;dx<=radius;++dx){
        if(!chunkInFrustum(ccx+dx,ccz+dz)) continue;
        Chunk* c=world.getChunk(ccx+dx,ccz+dz);
        if(c && c->generated) refs.push_back({c,dx,dz});
    }
    std::sort(refs.begin(),refs.end(),[](const CRef&a,const CRef&b){return a.dx*a.dx+a.dz*a.dz<b.dx*b.dx+b.dz*b.dz;});
    const double budget=0.006; double start=g_platform.timeSeconds(); bool builtAny=false;
    for(auto&r:refs){
        Chunk& c=*r.c; i64 key=World::key(c.cx,c.cz,c.dim); auto it=m_chunkMeshes.find(key);
        bool missing=it==m_chunkMeshes.end() || !it->second.valid;
        if(!missing && !c.dirty) continue;
        if(builtAny && g_platform.timeSeconds()-start>=budget) continue;
        ChunkMesh& mesh=it==m_chunkMeshes.end()?m_chunkMeshes[key]:it->second;
        mesh.cx=c.cx; mesh.cz=c.cz; buildChunkMesh(world,c,mesh); c.dirty=false; builtAny=true;
    }
    glEnable(GL_TEXTURE_2D); glColor4f(1,1,1,1); glDisable(GL_BLEND);
    for(auto&r:refs){ i64 key=World::key(r.c->cx,r.c->cz,r.c->dim); auto it=m_chunkMeshes.find(key); if(it!=m_chunkMeshes.end()&&it->second.valid) glCallList(it->second.opaqueList); }
    glEnable(GL_BLEND); glDepthMask(GL_FALSE);
    for(auto it=refs.rbegin();it!=refs.rend();++it){ i64 key=World::key(it->c->cx,it->c->cz,it->c->dim); auto mi=m_chunkMeshes.find(key); if(mi!=m_chunkMeshes.end()&&mi->second.valid) glCallList(mi->second.transparentList); }
    glDepthMask(GL_TRUE); glColor4f(1,1,1,1); glEnable(GL_CULL_FACE);
}

void Renderer::drawBlockHighlight(const IVec3& b, const Vec3&){
    glDisable(GL_TEXTURE_2D);
    glLineWidth(2.0f);
    glColor4f(0,0,0,0.9f);
    float x=b.x,y=b.y,z=b.z,o=0.002f;
    glBegin(GL_LINES);
    auto L=[&](float ax,float ay,float az,float bx,float by,float bz){glVertex3f(ax,ay,az); glVertex3f(bx,by,bz);};
    // bottom
    L(x-o,y-o,z-o, x+1+o,y-o,z-o); L(x+1+o,y-o,z-o, x+1+o,y-o,z+1+o); L(x+1+o,y-o,z+1+o, x-o,y-o,z+1+o); L(x-o,y-o,z+1+o, x-o,y-o,z-o);
    // top
    L(x-o,y+1+o,z-o, x+1+o,y+1+o,z-o); L(x+1+o,y+1+o,z-o, x+1+o,y+1+o,z+1+o); L(x+1+o,y+1+o,z+1+o, x-o,y+1+o,z+1+o); L(x-o,y+1+o,z+1+o, x-o,y+1+o,z-o);
    // sides
    L(x-o,y-o,z-o, x-o,y+1+o,z-o); L(x+1+o,y-o,z-o, x+1+o,y+1+o,z-o); L(x+1+o,y-o,z+1+o, x+1+o,y+1+o,z+1+o); L(x-o,y-o,z+1+o, x-o,y+1+o,z+1+o);
    glEnd();
    glColor4f(1,1,1,1);
    glEnable(GL_TEXTURE_2D);
}

void Renderer::drawBlockBreak(const IVec3& b, int stage){
    stage=clampi(stage,0,9);
    GLuint tex=texture("destroy_stage_"+std::to_string(stage));
    const float o=0.004f;
    float x0=(float)b.x-o, y0=(float)b.y-o, z0=(float)b.z-o;
    float x1=(float)b.x+1.0f+o, y1=(float)b.y+1.0f+o, z1=(float)b.z+1.0f+o;

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glColor4f(1,1,1,0.92f);
    glBegin(GL_QUADS);
    auto Q=[&](float ax,float ay,float az,float bx,float by,float bz,
               float cx,float cy,float cz,float dx,float dy,float dz){
        glTexCoord2f(0,1); glVertex3f(ax,ay,az);
        glTexCoord2f(1,1); glVertex3f(bx,by,bz);
        glTexCoord2f(1,0); glVertex3f(cx,cy,cz);
        glTexCoord2f(0,0); glVertex3f(dx,dy,dz);
    };
    Q(x1,y0,z1, x1,y0,z0, x1,y1,z0, x1,y1,z1); // +X
    Q(x0,y0,z0, x0,y0,z1, x0,y1,z1, x0,y1,z0); // -X
    Q(x0,y1,z1, x1,y1,z1, x1,y1,z0, x0,y1,z0); // +Y
    Q(x0,y0,z0, x1,y0,z0, x1,y0,z1, x0,y0,z1); // -Y
    Q(x0,y0,z1, x1,y0,z1, x1,y1,z1, x0,y1,z1); // +Z
    Q(x1,y0,z0, x0,y0,z0, x0,y1,z0, x1,y1,z0); // -Z
    glEnd();
    glColor4f(1,1,1,1);
    glEnable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
}

void Renderer::drawRect(float x,float y,float w,float h, float r,float g,float b,float a){
    glDisable(GL_TEXTURE_2D);
    glColor4f(r,g,b,a);
    glBegin(GL_QUADS);
    glVertex2f(x,y); glVertex2f(x+w,y); glVertex2f(x+w,y+h); glVertex2f(x,y+h);
    glEnd();
    glColor4f(1,1,1,1);
    glEnable(GL_TEXTURE_2D);
}

void Renderer::drawTexRect(float x,float y,float w,float h, GLuint tex, float u0,float v0,float u1,float v1, float r,float g,float b,float a){
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex?tex:whiteTex);
    glColor4f(r,g,b,a);
    glBegin(GL_QUADS);
    glTexCoord2f(u0,v0); glVertex2f(x,y);
    glTexCoord2f(u1,v0); glVertex2f(x+w,y);
    glTexCoord2f(u1,v1); glVertex2f(x+w,y+h);
    glTexCoord2f(u0,v1); glVertex2f(x,y+h);
    glEnd();
    glColor4f(1,1,1,1);
}

void Renderer::drawText(float x,float y, const std::string& text, unsigned char r,unsigned char g,unsigned char b,unsigned char a, float scale){
    static char buf[99999];
    unsigned char color[4] = {r,g,b,a};
    int quads = stb_easy_font_print(0,0,(char*)text.c_str(),color,buf,sizeof(buf));
    glDisable(GL_TEXTURE_2D);
    glPushMatrix();
    glTranslatef(x,y,0);
    glScalef(scale,scale,1);
    glColor4ub(r,g,b,a);
    // stb_easy_font produces quads with x,y,z,color
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, 16, buf);
    glColorPointer(4, GL_UNSIGNED_BYTE, 16, buf+12);
    glDrawArrays(GL_QUADS, 0, quads*4);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glPopMatrix();
    glColor4f(1,1,1,1);
    glEnable(GL_TEXTURE_2D);
}

void Renderer::drawItemIcon(u16 itemId, float x,float y,float s){
    ItemInfo info = itemInfo(itemId);
    std::string texName = info.tex ? info.tex : "barrier";
    // if block item, prefer block texture
    if(info.isBlock && itemId < B_COUNT){
        const BlockInfo& bi = blockInfo((BlockId)itemId);
        texName = bi.texSide[0]?bi.texSide:bi.texTop;
    }
    GLuint tex = texture(texName);
    drawTexRect(x,y,s,s,tex,0,0,1,1,1,1,1,1);
}

void Renderer::drawCube(float x,float y,float z,float s, GLuint tex, bool alpha){
    if(alpha){ glEnable(GL_BLEND); glDepthMask(GL_FALSE); }
    const voxel_mesh::Face faces[6]={voxel_mesh::Face::PosX,voxel_mesh::Face::NegX,
        voxel_mesh::Face::PosY,voxel_mesh::Face::NegY,voxel_mesh::Face::PosZ,voxel_mesh::Face::NegZ};
    for(int f=0;f<6;++f){
        std::vector<voxel_mesh::Vertex> vertices;
        voxel_mesh::appendFace(vertices,faces[f],x,y,z,s,s);
        glBindTexture(GL_TEXTURE_2D,tex);
        glBegin(GL_QUADS);
        for(const auto& v:vertices){ glTexCoord2f(v.u,v.v); glVertex3f(v.x,v.y,v.z); }
        glEnd();
    }
    if(alpha){ glDepthMask(GL_TRUE); }
}

void Renderer::drawSkinBox(GLuint tex, const Vec3& worldPos, float yaw, const SkinBox& b,
                           int texW, int texH, float red, float green, float blue){
    if(!tex || texW<=0 || texH<=0) return;
    const float x0=b.origin.x, y0=b.origin.y, z0=b.origin.z;
    const float x1=x0+b.size.x, y1=y0+b.size.y, z1=z0+b.size.z;
    const float yawRad=deg2rad(yaw), cy=cosf(yawRad), sy=sinf(yawRad);
    const float pitchRad=deg2rad(b.pitch), cp=cosf(pitchRad), sp=sinf(pitchRad);

    // Local vertex -> pitched limb -> mob yaw -> world position.
    auto tr=[&](float lx,float ly,float lz)->Vec3{
        float px=lx-b.pivot.x, py=ly-b.pivot.y, pz=lz-b.pivot.z;
        float ry=py*cp-pz*sp;
        float rz=py*sp+pz*cp;
        px+=b.pivot.x; py=ry+b.pivot.y; pz=rz+b.pivot.z;
        return {worldPos.x+px*cy-pz*sy, worldPos.y+py, worldPos.z+px*sy+pz*cy};
    };
    auto emit=[&](const Vec3& a,const Vec3& bb,const Vec3& c,const Vec3& d,
                  float u0,float v0,float u1,float v1){
        glBegin(GL_QUADS);
        glTexCoord2f(u0,v1); glVertex3f(a.x,a.y,a.z);
        glTexCoord2f(u1,v1); glVertex3f(bb.x,bb.y,bb.z);
        glTexCoord2f(u1,v0); glVertex3f(c.x,c.y,c.z);
        glTexCoord2f(u0,v0); glVertex3f(d.x,d.y,d.z);
        glEnd();
    };

    const float tw=1.0f/(float)texW, th=1.0f/(float)texH;
    const float dPix=(float)b.d, wPix=(float)b.w, hPix=(float)b.h;
    const float uRight0=(float)b.u*tw, uRight1=((float)b.u+dPix)*tw;
    const float uFront0=((float)b.u+dPix)*tw, uFront1=((float)b.u+dPix+wPix)*tw;
    const float uLeft0=((float)b.u+dPix+wPix)*tw, uLeft1=((float)b.u+2.0f*dPix+wPix)*tw;
    const float uBack0=((float)b.u+2.0f*dPix+wPix)*tw, uBack1=((float)b.u+2.0f*dPix+2.0f*wPix)*tw;
    const float uBottom0=uLeft0, uBottom1=((float)b.u+dPix+2.0f*wPix)*tw;
    const float vSide0=((float)b.v+dPix)*th, vSide1=((float)b.v+dPix+hPix)*th;
    const float vTop0=(float)b.v*th, vTop1=((float)b.v+dPix)*th;

    glDisable(GL_CULL_FACE); // entity models are small; skip winding worries
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(red,green,blue,1.0f);

    emit(tr(x0,y0,z0),tr(x1,y0,z0),tr(x1,y1,z0),tr(x0,y1,z0), uFront0,vSide0,uFront1,vSide1); // front (-Z)
    emit(tr(x1,y0,z1),tr(x0,y0,z1),tr(x0,y1,z1),tr(x1,y1,z1), uBack0,vSide0,uBack1,vSide1);   // back (+Z)
    emit(tr(x1,y0,z1),tr(x1,y0,z0),tr(x1,y1,z0),tr(x1,y1,z1), uRight0,vSide0,uRight1,vSide1); // right (+X)
    emit(tr(x0,y0,z0),tr(x0,y0,z1),tr(x0,y1,z1),tr(x0,y1,z0), uLeft0,vSide0,uLeft1,vSide1);   // left (-X)
    emit(tr(x0,y1,z0),tr(x1,y1,z0),tr(x1,y1,z1),tr(x0,y1,z1), uFront0,vTop0,uFront1,vTop1);   // top
    emit(tr(x1,y0,z0),tr(x0,y0,z0),tr(x0,y0,z1),tr(x1,y0,z1), uBottom0,vTop0,uBottom1,vTop1); // bottom

    glColor4f(1,1,1,1);
    glEnable(GL_CULL_FACE);
}

void Renderer::drawBillboard(const Vec3& pos, float w, float h, GLuint tex, const Vec3& camPos){
    // simple cylindrical billboard
    float dx = camPos.x - pos.x;
    float dz = camPos.z - pos.z;
    float ang = atan2f(dx,dz);
    float ca=cosf(ang), sa=sinf(ang);
    // Screen-space right when looking from the camera towards the mob.
    // (The old {-ca,0,sa} made the quad clockwise, so GL_CULL_FACE removed it
    // and mobs were invisible.)
    Vec3 right = {ca,0,-sa};
    glDisable(GL_CULL_FACE);
    glColor4f(1,1,1,1);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBegin(GL_QUADS);
    // counter-clockwise from the camera, with upright texture coordinates
    Vec3 p1 = {pos.x - right.x*w*0.5f, pos.y, pos.z - right.z*w*0.5f};
    Vec3 p2 = {pos.x + right.x*w*0.5f, pos.y, pos.z + right.z*w*0.5f};
    Vec3 p3 = {pos.x + right.x*w*0.5f, pos.y+h, pos.z + right.z*w*0.5f};
    Vec3 p4 = {pos.x - right.x*w*0.5f, pos.y+h, pos.z - right.z*w*0.5f};
    glTexCoord2f(0,1); glVertex3f(p1.x,p1.y,p1.z);
    glTexCoord2f(1,1); glVertex3f(p2.x,p2.y,p2.z);
    glTexCoord2f(1,0); glVertex3f(p3.x,p3.y,p3.z);
    glTexCoord2f(0,0); glVertex3f(p4.x,p4.y,p4.z);
    glEnd();
    glEnable(GL_CULL_FACE);
}
