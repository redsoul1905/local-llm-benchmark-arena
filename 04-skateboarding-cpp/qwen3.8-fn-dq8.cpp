// =====================================================================================
//  BOARDWALK CRUISER '98  -  a single-file, asset-free skateboarding game
//  -------------------------------------------------------------------------------------
//  A late-90s California boardwalk skatepark: palm trees, a raised wooden boardwalk,
//  rolling ocean surf, a concrete park with two quarterpipes, a funbox, a kicker ramp,
//  a stair set, three grind rails, NPC walkers, seagulls, string lights and a
//  golden-hour sky. Everything is procedural geometry rendered by the built-in
//  software 3D rasterizer (painter's algorithm + flat shading + fog). Zero assets.
//
//  BUILD (Linux):  g++ -O2 -std=c++17 -o skateboarding skateboarding.cpp $(sdl2-config --cflags --libs)
//                  or:  g++ -O2 -std=c++17 -o skateboarding skateboarding.cpp -lSDL2
//  macOS:          brew install sdl2 && g++ -O2 -std=c++17 skateboarding.cpp $(sdl2-config --cflags --libs)
//  Windows:        install SDL2 (vcpkg), link SDL2.lib; entry point is standard SDL2 main.
//
//  The ONLY dependency is SDL2 for window/keyboard/blit. No images, fonts, or models.
//
//  RUN:            ./skateboarding
//  TEST FLAGS:     --selftest        scripted physics + trick + scoring test, headless
//                  --autostart       skip the start screen
//                  --quit-after N    exit after N rendered frames
//                  --shot N out.bmp  save BMP of frame N (visual verification hook)
//
//  CONTROLS (also shown in-game on the HUD):
//    W / UP ......... accelerate (push)           S / DOWN ....... brake | Heelflip in air
//    A / D .......... turn left / right           A .............. Kickflip in air
//    SPACE (hold) ... charge ollie, release jumps  D .............. Shove-it in air
//    Q / E .......... queue 180-degree spin L / R  W .............. Melon grab (hold)
//    SHIFT .......... bail                         R .............. restart session
//    ENTER .......... start / restart              H .............. toggle control hints
//    Landing on a rail while airborne = automatic grind; ride off the end to land it.
// =====================================================================================
#include <SDL.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

static const double PI  = 3.14159265358979323846;
static inline double clampd(double v,double a,double b){ return v<a?a:(v>b?b:v); }
static inline double lerpd(double a,double b,double t){ return a+(b-a)*t; }

// ---------------------------------------------------------------- tiny 3D math -----
struct V3 {
    double x=0,y=0,z=0;
    V3(){}
    V3(double a,double b,double c):x(a),y(b),z(c){}
    V3 operator+(const V3&o)const{return V3(x+o.x,y+o.y,z+o.z);}
    V3 operator-(const V3&o)const{return V3(x-o.x,y-o.y,z-o.z);}
    V3 operator*(double s)const{return V3(x*s,y*s,z*s);}
    V3 operator-()const{return V3(-x,-y,-z);}
    V3& operator+=(const V3&o){x+=o.x;y+=o.y;z+=o.z;return *this;}
    double dot(const V3&o)const{return x*o.x+y*o.y+z*o.z;}
    V3 cross(const V3&o)const{return V3(y*o.z-z*o.y, z*o.x-x*o.z, x*o.y-y*o.x);}
    double len()const{return std::sqrt(x*x+y*y+z*z);}
    V3 norm()const{double l=len(); return l>1e-12 ? V3(x/l,y/l,z/l) : V3(0,1,0);}
};

// ---------------------------------------------------------------- color helpers ----
static inline uint32_t RGB(int r,int g,int b){
    return 0xFF000000u|(uint32_t(r&255)<<16)|(uint32_t(g&255)<<8)|uint32_t(b&255);
}
static inline uint32_t shadeC(uint32_t c,double i){
    if(i<0)i=0; if(i>1.3)i=1.3;
    int r=int(((c>>16)&255)*i),g=int(((c>>8)&255)*i),b=int((c&255)*i);
    if(r>255)r=255; if(g>255)g=255; if(b>255)b=255;
    return (c&0xFF000000u)|(uint32_t(r)<<16)|(uint32_t(g)<<8)|uint32_t(b);
}
static inline uint32_t mixC(uint32_t a,uint32_t b,double t){
    if(t<0)t=0; if(t>1)t=1;
    int ar=(a>>16)&255,ag=(a>>8)&255,ab=a&255;
    int br=(b>>16)&255,bg=(b>>8)&255,bb=b&255;
    return RGB(int(ar+(br-ar)*t),int(ag+(bg-ag)*t),int(ab+(bb-ab)*t));
}

static const uint8_t FONT[95][7] = {
  /*  32 'SP' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  33 '!' */ {0b00100,0b00100,0b00100,0b00100,0b00100,0b00000,0b00100},
  /*  34 '"' */ {0b10100,0b10100,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  35 '#' */ {0b01010,0b01010,0b11111,0b01010,0b11111,0b01010,0b01010},
  /*  36 '$' */ {0b00100,0b01111,0b10100,0b01110,0b00101,0b11110,0b00100},
  /*  37 '%' */ {0b11001,0b11001,0b00010,0b00100,0b01000,0b10011,0b10011},
  /*  38 '&' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  39 ''' */ {0b00100,0b00100,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  40 '(' */ {0b00010,0b00100,0b01000,0b01000,0b01000,0b00100,0b00010},
  /*  41 ')' */ {0b01000,0b00100,0b00010,0b00010,0b00010,0b00100,0b01000},
  /*  42 '*' */ {0b00000,0b01010,0b00100,0b11111,0b00100,0b01010,0b00000},
  /*  43 '+' */ {0b00000,0b00100,0b00100,0b11111,0b00100,0b00100,0b00000},
  /*  44 ',' */ {0b00000,0b00000,0b00000,0b00000,0b00100,0b00100,0b01000},
  /*  45 '-' */ {0b00000,0b00000,0b00000,0b11111,0b00000,0b00000,0b00000},
  /*  46 '.' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00100,0b00100},
  /*  47 '/' */ {0b00001,0b00001,0b00010,0b00100,0b01000,0b10000,0b10000},
  /*  48 '0' */ {0b01110,0b10001,0b10011,0b10101,0b11001,0b10001,0b01110},
  /*  49 '1' */ {0b00100,0b01100,0b00100,0b00100,0b00100,0b00100,0b01110},
  /*  50 '2' */ {0b01110,0b10001,0b00001,0b00010,0b00110,0b01000,0b11111},
  /*  51 '3' */ {0b11111,0b00010,0b00110,0b00010,0b00001,0b10001,0b01110},
  /*  52 '4' */ {0b00010,0b00110,0b01010,0b10010,0b11111,0b00010,0b00010},
  /*  53 '5' */ {0b11111,0b10000,0b11110,0b00001,0b00001,0b10001,0b01110},
  /*  54 '6' */ {0b00110,0b01000,0b10000,0b11110,0b10001,0b10001,0b01110},
  /*  55 '7' */ {0b11111,0b00001,0b00010,0b00100,0b01000,0b01000,0b01000},
  /*  56 '8' */ {0b01110,0b10001,0b10001,0b01110,0b10001,0b10001,0b01110},
  /*  57 '9' */ {0b01110,0b10001,0b10001,0b01111,0b00001,0b00010,0b01100},
  /*  58 ':' */ {0b00000,0b00000,0b00100,0b00000,0b00000,0b00100,0b00000},
  /*  59 ';' */ {0b00000,0b00000,0b00100,0b00000,0b00000,0b00100,0b01000},
  /*  60 '<' */ {0b01000,0b01100,0b00010,0b00001,0b00010,0b01100,0b01000},
  /*  61 '=' */ {0b00000,0b00000,0b11111,0b00000,0b11111,0b00000,0b00000},
  /*  62 '>' */ {0b00010,0b00110,0b01000,0b10000,0b01000,0b00110,0b00010},
  /*  63 '?' */ {0b01110,0b10001,0b00001,0b00010,0b00100,0b00000,0b00100},
  /*  64 '@' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  65 'A' */ {0b01110,0b10001,0b10001,0b11111,0b10001,0b10001,0b10001},
  /*  66 'B' */ {0b11110,0b10001,0b10001,0b11110,0b10001,0b10001,0b11110},
  /*  67 'C' */ {0b01110,0b10001,0b10000,0b10000,0b10000,0b10001,0b01110},
  /*  68 'D' */ {0b11100,0b10010,0b10001,0b10001,0b10001,0b10010,0b11100},
  /*  69 'E' */ {0b11111,0b10000,0b10000,0b11110,0b10000,0b10000,0b11111},
  /*  70 'F' */ {0b11111,0b10000,0b10000,0b11110,0b10000,0b10000,0b10000},
  /*  71 'G' */ {0b01110,0b10001,0b10000,0b10111,0b10001,0b10001,0b01110},
  /*  72 'H' */ {0b10001,0b10001,0b10001,0b11111,0b10001,0b10001,0b10001},
  /*  73 'I' */ {0b01110,0b00100,0b00100,0b00100,0b00100,0b00100,0b01110},
  /*  74 'J' */ {0b00111,0b00010,0b00010,0b00010,0b00010,0b10010,0b01100},
  /*  75 'K' */ {0b10001,0b10010,0b10100,0b11000,0b10100,0b10010,0b10001},
  /*  76 'L' */ {0b10000,0b10000,0b10000,0b10000,0b10000,0b10000,0b11111},
  /*  77 'M' */ {0b10001,0b11011,0b10101,0b10101,0b10001,0b10001,0b10001},
  /*  78 'N' */ {0b10001,0b11001,0b11001,0b10101,0b10011,0b10011,0b10001},
  /*  79 'O' */ {0b01110,0b10001,0b10001,0b10001,0b10001,0b10001,0b01110},
  /*  80 'P' */ {0b11110,0b10001,0b10001,0b11110,0b10000,0b10000,0b10000},
  /*  81 'Q' */ {0b01110,0b10001,0b10001,0b10001,0b10101,0b10010,0b01101},
  /*  82 'R' */ {0b11110,0b10001,0b10001,0b11110,0b10100,0b10010,0b10001},
  /*  83 'S' */ {0b01111,0b10000,0b10000,0b01110,0b00001,0b00001,0b11110},
  /*  84 'T' */ {0b11111,0b00100,0b00100,0b00100,0b00100,0b00100,0b00100},
  /*  85 'U' */ {0b10001,0b10001,0b10001,0b10001,0b10001,0b10001,0b01110},
  /*  86 'V' */ {0b10001,0b10001,0b10001,0b10001,0b10001,0b01010,0b00100},
  /*  87 'W' */ {0b10001,0b10001,0b10001,0b10101,0b10101,0b11011,0b10001},
  /*  88 'X' */ {0b10001,0b10001,0b01010,0b00100,0b01010,0b10001,0b10001},
  /*  89 'Y' */ {0b10001,0b10001,0b01010,0b00100,0b00100,0b00100,0b00100},
  /*  90 'Z' */ {0b11111,0b00001,0b00010,0b00100,0b01000,0b10000,0b11111},
  /*  91 '[' */ {0b00110,0b00100,0b00100,0b00100,0b00100,0b00100,0b00110},
  /*  92 '\' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  93 ']' */ {0b01100,0b00100,0b00100,0b00100,0b00100,0b00100,0b01100},
  /*  94 '^' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  95 '_' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b11111},
  /*  96 '`' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /*  97 'a' */ {0b01110,0b10001,0b10001,0b11111,0b10001,0b10001,0b10001},
  /*  98 'b' */ {0b11110,0b10001,0b10001,0b11110,0b10001,0b10001,0b11110},
  /*  99 'c' */ {0b01110,0b10001,0b10000,0b10000,0b10000,0b10001,0b01110},
  /* 100 'd' */ {0b11100,0b10010,0b10001,0b10001,0b10001,0b10010,0b11100},
  /* 101 'e' */ {0b11111,0b10000,0b10000,0b11110,0b10000,0b10000,0b11111},
  /* 102 'f' */ {0b11111,0b10000,0b10000,0b11110,0b10000,0b10000,0b10000},
  /* 103 'g' */ {0b01110,0b10001,0b10000,0b10111,0b10001,0b10001,0b01110},
  /* 104 'h' */ {0b10001,0b10001,0b10001,0b11111,0b10001,0b10001,0b10001},
  /* 105 'i' */ {0b01110,0b00100,0b00100,0b00100,0b00100,0b00100,0b01110},
  /* 106 'j' */ {0b00111,0b00010,0b00010,0b00010,0b00010,0b10010,0b01100},
  /* 107 'k' */ {0b10001,0b10010,0b10100,0b11000,0b10100,0b10010,0b10001},
  /* 108 'l' */ {0b10000,0b10000,0b10000,0b10000,0b10000,0b10000,0b11111},
  /* 109 'm' */ {0b10001,0b11011,0b10101,0b10101,0b10001,0b10001,0b10001},
  /* 110 'n' */ {0b10001,0b11001,0b11001,0b10101,0b10011,0b10011,0b10001},
  /* 111 'o' */ {0b01110,0b10001,0b10001,0b10001,0b10001,0b10001,0b01110},
  /* 112 'p' */ {0b11110,0b10001,0b10001,0b11110,0b10000,0b10000,0b10000},
  /* 113 'q' */ {0b01110,0b10001,0b10001,0b10001,0b10101,0b10010,0b01101},
  /* 114 'r' */ {0b11110,0b10001,0b10001,0b11110,0b10100,0b10010,0b10001},
  /* 115 's' */ {0b01111,0b10000,0b10000,0b01110,0b00001,0b00001,0b11110},
  /* 116 't' */ {0b11111,0b00100,0b00100,0b00100,0b00100,0b00100,0b00100},
  /* 117 'u' */ {0b10001,0b10001,0b10001,0b10001,0b10001,0b10001,0b01110},
  /* 118 'v' */ {0b10001,0b10001,0b10001,0b10001,0b10001,0b01010,0b00100},
  /* 119 'w' */ {0b10001,0b10001,0b10001,0b10101,0b10101,0b11011,0b10001},
  /* 120 'x' */ {0b10001,0b10001,0b01010,0b00100,0b01010,0b10001,0b10001},
  /* 121 'y' */ {0b10001,0b10001,0b01010,0b00100,0b00100,0b00100,0b00100},
  /* 122 'z' */ {0b11111,0b00001,0b00010,0b00100,0b01000,0b10000,0b11111},
  /* 123 '{' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /* 124 '|' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /* 125 '}' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
  /* 126 '~' */ {0b00000,0b00000,0b00000,0b00000,0b00000,0b00000,0b00000},
};

// =====================================================================================
// SYSTEM: RENDERING
// A small software rasterizer: world-space quads are transformed to view space,
// clipped to the near plane, flat-shaded by a sun direction, fogged toward the sky
// color, depth-sorted (painter's algorithm, per-face centroid depth) and scanline
// filled into a 960x540 pixel buffer. Because every object is a separated cluster of
// convex boxes/tiles, centroid sorting is stable enough, and distance fog hides the
// remaining seams. 2D text/UI is stamped over the 3D pass from the built-in font.
// =====================================================================================
struct Cam {
    V3 eye, fwd, right, up;
    double f = 500;   // focal length in pixels
};

struct Renderer {
    int w=960, h=540;
    std::vector<uint32_t> fb;
    Cam cam;
    V3 sunDir{0,1,0};
    uint32_t fogCol = RGB(222,226,198);

    struct Tri { float sx[3], sy[3]; uint32_t col; float z; };
    std::vector<Tri> tris;

    Renderer(){ fb.resize(size_t(w)*h); }
    void resize(int nw,int nh){ w=nw; h=nh; fb.assign(size_t(w)*h, 0xFF000000u); }

    // -- sky gradient + clear. horizonY = screen row of the true horizon -----------
    void beginFrame(uint32_t top,uint32_t mid,uint32_t hor,int horizonY){
        horizonY = int(clampd(horizonY,0,h-1));
        for(int y=0;y<h;y++){
            uint32_t c;
            if(y<=horizonY){
                double t = double(y)/double(std::max(1,horizonY));
                c = (t<0.55) ? mixC(top,mid,t/0.55) : mixC(mid,hor,(t-0.55)/0.45);
            } else c = hor;
            uint32_t* row = fb.data()+size_t(y)*w;
            std::fill(row,row+w,c);
        }
        tris.clear();
    }

    V3 toView(const V3&p)const{ V3 d=p-cam.eye; return V3(d.dot(cam.right),d.dot(cam.up),d.dot(cam.fwd)); }

    // one world quad; `hint` is any vector pointing at the visible side (outward
    // normal or "toward camera"); shading uses the geometric normal oriented by hint.
    void addQuad(const V3 p[4], const V3& hint, uint32_t col, double emissive=0.0){
        V3 n = (p[1]-p[0]).cross(p[2]-p[0]).norm();
        if(n.dot(hint)<0) n = n*(-1.0);
        double ndl = n.dot(sunDir); if(ndl<0)ndl=0;
        uint32_t c = shadeC(col, 0.42+0.58*ndl);

        // view transform + single-plane near clip (Sutherland-Hodgman)
        const double NEAR = 0.12;
        V3 v0[4]; bool ok=true;
        for(int i=0;i<4;i++){ v0[i]=toView(p[i]); if(!std::isfinite(v0[i].z)) ok=false; }
        if(!ok) return;
        V3 vp[8]; int m=0; double zsum=0;
        for(int i=0;i<4;i++){
            V3 a=v0[i], b=v0[(i+1)&3];
            bool ain=a.z>=NEAR, bin=b.z>=NEAR;
            if(ain){ vp[m++]=a; }
            if(ain!=bin){
                double t=(NEAR-a.z)/(b.z-a.z);
                vp[m++] = a+(b-a)*t;
            }
        }
        if(m<3) return;
        for(int i=0;i<m;i++) zsum+=vp[i].z;
        double depth = zsum/m;
        if(depth>235) return;                       // beyond fog: invisible anyway
        double ft = clampd((depth-62)/190.0,0,1)*(1.0-emissive);
        c = mixC(c,fogCol,ft);

        // fan-triangulate the clipped polygon and project
        for(int i=1;i+1<m;i++){
            Tri t;
            const V3* q[3]={&vp[0],&vp[i],&vp[i+1]};
            for(int k=0;k<3;k++){
                t.sx[k]=float(w*0.5 + q[k]->x*cam.f/q[k]->z);
                t.sy[k]=float(h*0.5 - q[k]->y*cam.f/q[k]->z);
            }
            t.col=c; t.z=float(depth);
            tris.push_back(t);
        }
    }
    void quadP(const V3&a,const V3&b,const V3&c,const V3&d,const V3&hint,uint32_t col,double em=0){
        V3 p[4]={a,b,c,d}; addQuad(p,hint,col,em);
    }

    // project a world point to screen (for UI anchors); returns false if behind cam
    bool project(const V3&p,double&sx,double&sy,double&depth)const{
        V3 v=toView(p); if(v.z<0.15) return false;
        sx = w*0.5 + v.x*cam.f/v.z; sy = h*0.5 - v.y*cam.f/v.z; depth=v.z; return true;
    }

    // -- rasterize all faces back-to-front ------------------------------------------
    void flush(){
        std::sort(tris.begin(),tris.end(),[](const Tri&a,const Tri&b){return a.z>b.z;});
        for(const Tri&t:tris) rasterTri(t);
    }

    void rasterTri(const Tri&t){
        float x0=t.sx[0],y0=t.sy[0],x1=t.sx[1],y1=t.sy[1],x2=t.sx[2],y2=t.sy[2];
        // (no all-vertices-offscreen reject: giant quads cover pixels even when every
        //  vertex projects offscreen; the clamped bbox test below is the correct filter)
        float e01a=x1-x0, e01b=-(y1-y0);   // e01(x,y)=e01a*(y-y0)+e01b*(x-x0)
        float e12a=x2-x1, e12b=-(y2-y1);
        float e20a=x0-x2, e20b=-(y0-y2);
        float area = e01a*(y2-y0)+e01b*(x2-x0);
        if(area==0) return;
        int ix0=std::max(0,(int)std::floor(std::min(x0,std::min(x1,x2))));
        int ix1=std::min(w-1,(int)std::ceil (std::max(x0,std::max(x1,x2))));
        int iy0=std::max(0,(int)std::floor(std::min(y0,std::min(y1,y2))));
        int iy1=std::min(h-1,(int)std::ceil (std::max(y0,std::max(y1,y2))));
        if(ix0>ix1||iy0>iy1) return;
        for(int y=iy0;y<=iy1;y++){
            float py=float(y)+0.5f;
            float e01 = e01a*(py-y0) + e01b*(0.0f-x0);
            float e12 = e12a*(py-y1) + e12b*(0.0f-x1);
            float e20 = e20a*(py-y2) + e20b*(0.0f-x2);
            uint32_t* row = fb.data()+size_t(y)*w;
            for(int x=ix0;x<=ix1;x++){
                float px=float(x)+0.5f;
                float w0 = e01 + e01b*px;
                float w1 = e12 + e12b*px;
                float w2 = e20 + e20b*px;
                if((w0>=0&&w1>=0&&w2>=0)||(w0<=0&&w1<=0&&w2<=0)) row[x]=t.col;
            }
        }
    }

    // -- 2D: rects + built-in 5x7 font ----------------------------------------------
    void rectFill(int x0,int y0,int x1,int y1,uint32_t c){
        if(x1<x0||y1<y0||x1<0||y1<0||x0>=w||y0>=h) return;   // clamp to framebuffer
        if(x0<0)x0=0; if(y0<0)y0=0; if(x1>w-1)x1=w-1; if(y1>h-1)y1=h-1;
        for(int y=y0;y<=y1;y++){ uint32_t* row=fb.data()+size_t(y)*w; std::fill(row+x0,row+x1+1,c); }
    }
    int textW(const char*s,int sc)const{ int n=0; while(*s++){ if(*s=='\n')break; n++; } return n*6*sc-sc; }
    void text(int x,int y,int sc,uint32_t col,const char*s,bool shadow=true){
        int cx=x, cy=y;
        for(const char*p=s;*p;p++){
            if(*p=='\n'){ cx=x; cy+=8*sc; continue; }
            int idx=(unsigned char)*p; if(idx>='a'&&idx<='z')idx-=32;
            idx-=32; if(idx<0||idx>=95){ cx+=6*sc; continue; }
            if(shadow){
                int ox=sc/2+1;
                for(int r=0;r<7;r++)for(int c=0;c<5;c++) if(FONT[idx][r]&(1<<(4-c)))
                    rectFill(cx+c*sc+ox, cy+r*sc+ox, cx+c*sc+ox+sc-1, cy+r*sc+ox+sc-1, RGB(20,22,30));
            }
            for(int r=0;r<7;r++)for(int c=0;c<5;c++) if(FONT[idx][r]&(1<<(4-c)))
                rectFill(cx+c*sc, cy+r*sc, cx+c*sc+sc-1, cy+r*sc+sc-1, col);
            cx+=6*sc;
        }
    }
    // centered text; returns the width drawn
    int textC(int cxCenter,int y,int sc,uint32_t col,const char*s,bool shadow=true){
        int wd=textW(s,sc); text(cxCenter-wd/2,y,sc,col,s,shadow); return wd;
    }
};


// =====================================================================================
// SYSTEM: WORLD
// The rideable surface is ONE analytic height field groundH(x,z): flat concrete, two
// quarterpipes with rideable decks, a hip funbox, a kicker ramp, a rail pad and a
// stair set, plus a raised wooden boardwalk. Physics needs only height + finite
// differences of this function. Rails are separate segments the skater snaps onto.
// Scenery (palms, shack, ocean, NPCs ...) is rebuilt every frame from oriented boxes.
// =====================================================================================
static const uint32_t COL_CONCRETE  = RGB(154,157,152);
static const uint32_t COL_CONCRETE2 = RGB(144,147,142);
static const uint32_t COL_WOOD      = RGB(182,133, 79);
static const uint32_t COL_WOOD2     = RGB(160,113, 62);
static const uint32_t COL_SAND      = RGB(232,216,166);
static const uint32_t COL_WET       = RGB(199,177,123);
static const uint32_t COL_RAIL      = RGB(170,174,180);

static inline double rectDist(double x,double z,double x0,double z0,double x1,double z1){
    double dx = std::max(0.0, std::max(x0-x, x-x1));
    double dz = std::max(0.0, std::max(z0-z, z-z1));
    return std::sqrt(dx*dx+dz*dz);
}
// --- THE rideable surface -------------------------------------------------------------
static double groundH(double x,double z){
    double h = 0.0;
    // raised boardwalk deck (skateable too - ollie up via the stair set!)
    if (x>-60&&x<60 && z>=28&&z<=36) h = std::max(h,0.9);
    // stair set down from boardwalk into the park (x 2..16, four steps)
    if (x>=2&&x<=16 && z>=23.8&&z<28){
        int k = int(clampd(std::floor((28-z)/1.05),0,3));
        h = std::max(h, 0.9-0.225*(k+1));
    }
    // hip funbox: flat top at 1.4m with rounded banks
    h = std::max(h, 1.4*clampd(1.0-rectDist(x,z,-17,-11,-11,-5)/3.2,0,1));
    // kicker ramp: launches the skater toward +x
    if (z>=2&&z<=6 && x>=8&&x<=12) h = std::max(h, 1.5*clampd((x-8)/4.0,0,1));
    // rail pad: small banked box under the flat bar
    h = std::max(h, 0.55*clampd(1.0-rectDist(x,z,16.5,-15.5,19.5,-12.5)/1.8,0,1));
    // WEST quarterpipe (wall x=-47, 3m transition) + rideable deck behind the lip
    if (z>=-34&&z<=18 && x>=-47&&x<=-44){
        double s=(x+47.0)/3.0;                        // 0 at wall, 1 on the flat
        h = std::max(h, 3.5*(1.0-std::sin(s*PI/2)));  // soft at bottom, steep at lip
    }
    if (z>=-34&&z<=18 && x>=-48.5&&x<-47) h = std::max(h,3.5);
    // SOUTH quarterpipe (wall z=-37) + deck
    if (x>=-48&&x<=10 && z>=-37&&z<=-34){
        double s=(z+37.0)/3.0;
        h = std::max(h, 3.5*(1.0-std::sin(s*PI/2)));
    }
    if (x>=-48&&x<=10 && z>=-38.5&&z<-37) h = std::max(h,3.5);
    return h;
}
static V3 groundN(double x,double z){
    double e=0.18;
    double gx=(groundH(x+e,z)-groundH(x-e,z))/(2*e);
    double gz=(groundH(x,z+e)-groundH(x,z-e))/(2*e);
    return V3(-gx,1.0,-gz).norm();
}
// --- grind rails ----------------------------------------------------------------------
struct Rail { V3 a,b; double ya,yb; double mult; const char* name; };
static Rail gRails[3] = {
    { V3(-40,0,35.0), V3(40,0,35.0), 1.52,1.52, 1.2, "BOARDWALK 50-50"  },
    { V3(15.3,0,-14), V3(20.7,0,-14), 1.17,1.17, 1.4, "PAD FLAT-BAR"     },
    { V3(2.3,0,28.3), V3(2.3,0,23.6), 1.06,0.16, 1.8, "STAIRS DOWN-RAIL" },
};
static double railClosest(const Rail&r,double x,double z,double&dist){
    double ax=r.a.x, az=r.a.z, ex=r.b.x-ax, ez=r.b.z-az, L2=ex*ex+ez*ez;
    double t = L2>1e-9 ? ((x-ax)*ex+(z-az)*ez)/L2 : 0; t=clampd(t,0,1);
    double px=ax+ex*t, pz=az+ez*t;
    dist = std::sqrt((x-px)*(x-px)+(z-pz)*(z-pz));
    return t;
}
// --- box builders (half-extent axis vectors) ------------------------------------------
static void addBox(Renderer&R,const V3&C,V3 X,V3 Y,V3 Z,uint32_t col,double em=0){
    auto c=[&](int sx,int sy,int sz){return C+X*sx+Y*sy+Z*sz;};
    R.quadP(c( 1,-1,-1),c( 1, 1,-1),c( 1, 1, 1),c( 1,-1, 1), X, col,em);
    R.quadP(c(-1,-1,-1),c(-1,-1, 1),c(-1, 1, 1),c(-1, 1,-1), X*(-1.0), col,em);
    R.quadP(c(-1,-1, 1),c( 1,-1, 1),c( 1, 1, 1),c(-1, 1, 1), Z, col,em);
    R.quadP(c(-1,-1,-1),c(-1, 1,-1),c( 1, 1,-1),c( 1,-1,-1), Z*(-1.0), col,em);
    R.quadP(c(-1, 1,-1),c(-1, 1, 1),c( 1, 1, 1),c( 1, 1,-1), Y, col,em);
    R.quadP(c(-1,-1,-1),c( 1,-1,-1),c( 1,-1, 1),c(-1,-1, 1), Y*(-1.0), col,em);
}
static void addBoxWH(Renderer&R,const V3&C,double hx,double hy,double hz,uint32_t col,double em=0){
    addBox(R,C,V3(hx,0,0),V3(0,hy,0),V3(0,0,hz),col,em);
}
static void addSegBox(Renderer&R,V3 A,V3 B,double hw,double hh,uint32_t col,double em=0){
    V3 d=B-A; double L=d.len(); if(L<1e-6)return;
    V3 z=d*(0.5/L);
    V3 x=z.cross(V3(0,1,0));
    if(x.len()<1e-6) x=V3(hw,0,0); else x=x.norm()*hw;
    addBox(R,A+d*0.5,x,V3(0,hh,0),z,col,em);
}
static inline V3 dirVec(double yaw){ return V3(std::sin(yaw),0,std::cos(yaw)); }

// =====================================================================================
// SYSTEM: AMBIENT LIFE
// NPC walkers pick random targets inside beach/boardwalk/promenade zones and stroll;
// they sidestep a skater barreling into them. Environment motion: palm sway, scrolling
// surf, flapping gulls, a rippling pennant, a boombox equalizer. Sitters + a dancer
// hang near the taco shack.
// =====================================================================================
struct NPC {
    V3 pos; double yaw=0, speed=0.9, phase=0, wait=0;
    int mode=0;                       // 0 walk, 1 sit, 2 dance
    uint32_t shirt=0,pants=0,skin=0; double scale=1.0;
    double tx=0,tz=0; bool panic=false;
};
static std::vector<NPC> gNPCs;
static double gTime=0;

static void pickNPCTarget(NPC&n){
    int z = std::rand()%3;
    if(z==0){ n.tx=-55.0+ (std::rand()%1100)/10.0; n.tz=29.0+(std::rand()%60)/10.0; }    // boardwalk
    else if(z==1){ n.tx=-45.0+(std::rand()%900)/10.0; n.tz=37.0+(std::rand()%90)/10.0; } // beach
    else { n.tx=-44.0+(std::rand()%660)/10.0; n.tz=13.0+(std::rand()%100)/10.0; }         // promenade
}
static void initNPCs(){
    gNPCs.clear();
    const uint32_t shirts[6]={RGB(216,74,60),RGB(58,110,190),RGB(236,196,66),RGB(56,156,110),RGB(236,140,60),RGB(150,90,170)};
    const uint32_t pantsC[5]={RGB(52,64,108),RGB(90,84,72),RGB(40,40,46),RGB(160,90,60),RGB(28,120,130)};
    const uint32_t skins[4]={RGB(224,178,138),RGB(190,130,90),RGB(140,88,58),RGB(96,62,42)};
    for(int i=0;i<16;i++){
        NPC n;
        n.pos=V3(-46.0+i*6.3+(std::rand()%200)/100.0, 0, (i%3==0)?31.0:((i%3==1)?40.0:16.0));
        n.pos.y=groundH(n.pos.x,n.pos.z);
        n.shirt=shirts[i%6]; n.pants=pantsC[(i*3+1)%5]; n.skin=skins[(i*5+2)%4];
        n.speed=0.7+0.8*((std::rand()%100)/100.0); n.phase=(std::rand()%1000)/100.0;
        n.scale=((i%5==0)?0.78:1.0); pickNPCTarget(n);
        gNPCs.push_back(n);
    }
    NPC s1; s1.mode=1; s1.pos=V3(10,groundH(10,33),32.4);  s1.yaw=PI;      s1.shirt=RGB(60,140,200); s1.pants=RGB(60,58,54); s1.skin=skins[0]; s1.phase=0.3; gNPCs.push_back(s1);
    NPC s2; s2.mode=1; s2.pos=V3(-8,groundH(-8,33.5),32.9); s2.yaw=PI;     s2.shirt=RGB(236,196,66); s2.pants=RGB(40,44,60); s2.skin=skins[2]; s2.scale=0.72; s2.phase=2.1; gNPCs.push_back(s2);
    NPC d;  d.mode=2; d.pos=V3(26.6,groundH(26.6,32.2),32.2); d.yaw=-PI/2; d.shirt=RGB(224,122,63); d.pants=RGB(52,64,108); d.skin=skins[1]; d.phase=1.0; gNPCs.push_back(d);
}
static void updateNPCs(double dt,const V3& pp,double pspeed){
    for(NPC&n:gNPCs){
        n.phase += dt*6.0;
        if(n.mode!=0) continue;
        n.panic=false;
        double dpx=pp.x-n.pos.x, dpz=pp.z-n.pos.z, pd=std::sqrt(dpx*dpx+dpz*dpz);
        if(pd<2.4 && pspeed>5.5){                  // skater incoming - scatter off his line
            n.panic=true;
            double inv=1.0/(pd+1e-6), s=2.6*dt;
            n.pos.x-=dpx*inv*s; n.pos.z-=dpz*inv*s;
            n.yaw=std::atan2(-dpx,-dpz);
        } else {
            double dx=n.tx-n.pos.x, dz=n.tz-n.pos.z, dist=std::sqrt(dx*dx+dz*dz);
            if(dist<0.7){
                n.wait-=dt;
                if(n.wait<=0){ pickNPCTarget(n); n.wait=1.0+(std::rand()%100)/50.0; }
            } else {
                double inv=1.0/dist;
                n.pos.x+=dx*inv*n.speed*dt; n.pos.z+=dz*inv*n.speed*dt;
                n.yaw=std::atan2(dx,dz);
            }
        }
        n.pos.x=clampd(n.pos.x,-58,58); n.pos.z=clampd(n.pos.z,10,47);
        n.pos.y=groundH(n.pos.x,n.pos.z);
    }
}

// generic blocky person used by NPCs (the player gets a dedicated skater builder)
static void drawPerson(Renderer&R,const V3&pos,double yaw,double scale,uint32_t shirt,
                       uint32_t pants,uint32_t skin,int mode,double phase,bool panic){
    V3 F=dirVec(yaw), X=V3(0,1,0).cross(F);
    auto B=[&](double cx,double cy,double cz,double hx,double hy,double hz,uint32_t col){
        V3 C=pos+X*(cx*scale)+V3(0,cy*scale,0)+F*(cz*scale);
        addBox(R,C,X*(hx*scale),V3(0,hy*scale,0),F*(hz*scale),col);
    };
    double bob   = (mode==0)?std::fabs(std::sin(phase))*0.02 : (mode==2? std::sin(phase*2)*0.05 : std::sin(phase)*0.008);
    double swing = (mode==0)? std::sin(phase)*0.16 : (mode==2? std::sin(phase)*0.10 : 0.0);
    uint32_t hair=RGB(44,32,26), shoe=RGB(38,36,34);
    if(mode==1){                                     // sitting on a bench
        B( 0.085,0.50,0.30, 0.060,0.060,0.22, pants); B( 0.085,0.27,0.50, 0.050,0.19,0.05, pants);
        B(-0.085,0.50,0.30, 0.060,0.060,0.22, pants); B(-0.085,0.27,0.50, 0.050,0.19,0.05, pants);
        B( 0.085,0.045,0.50,0.060,0.045,0.10, shoe);  B(-0.085,0.045,0.50,0.060,0.045,0.10, shoe);
    } else {                                         // walking / dancing stand
        B( 0.085,0.40+bob, swing,  0.062,0.40,0.062, pants);
        B(-0.085,0.40+bob,-swing,  0.062,0.40,0.062, pants);
        B( 0.085,0.035, swing+0.025, 0.060,0.038,0.10, shoe);
        B(-0.085,0.035,-swing+0.025, 0.060,0.038,0.10, shoe);
    }
    B(0,1.02+bob,0, 0.155,0.27,0.095, shirt);
    B(0,1.42+bob,0.01, 0.090,0.105,0.088, skin);
    B(0,1.52+bob,-0.012, 0.094,0.05,0.094, hair);
    if(mode==2){                                     // dancer: arms alternate up
        B( 0.205,1.16+0.16*std::sin(phase),0, 0.048,0.24,0.048, shirt);
        B(-0.205,1.16-0.16*std::sin(phase),0, 0.048,0.24,0.048, shirt);
    } else if(panic){
        B( 0.19,1.30+bob,0, 0.048,0.23,0.048, shirt); B(-0.19,1.30+bob,0, 0.048,0.23,0.048, shirt);
    } else {
        B( 0.205,1.00+bob,-swing*0.9, 0.048,0.26,0.048, shirt);
        B(-0.205,1.00+bob, swing*0.9, 0.048,0.26,0.048, shirt);
    }
}

// --- terrain ---------------------------------------------------------------------------
// Flat park rows are emitted as one wide quad; rows containing features subdivide into
// ~1.7m tiles so painter-sort depth stays sane near ramps.
static void drawParkGround(Renderer&R){
    for(int iz=0; iz<42; iz++){
        double z0=-42.0+iz*1.667, z1=z0+1.667, zm=(z0+z1)/2;
        if(z0>23.5) continue;                        // stair zone drawn as plank boxes
        bool flat = groundH(-52,zm)<0.02 && groundH(26,zm)<0.02 && groundH(-14,zm)<0.02 &&
                    groundH(10,zm)<0.02 && groundH(-45,zm)<0.02 && groundH(2,zm)<0.02 &&
                    groundH(-30,zm)<0.02 && groundH(-45,z0)<0.02 && groundH(-45,z1)<0.02;
        if(flat){
            R.quadP(V3(-52,0,z0),V3(26,0,z0),V3(26,0,z1),V3(-52,0,z1),V3(0,1,0),COL_CONCRETE);
        } else {
            for(int ix=0; ix<47; ix++){
                double x0=-52.0+ix*1.667, x1=x0+1.667;
                if(x0>1.8&&x0<16.3&&z1>23.6) continue;                 // stairs own this
                double h00=groundH(x0,z0),h10=groundH(x1,z0),h11=groundH(x1,z1),h01=groundH(x0,z1);
                bool deck = (x1>-48.6&&x1<-46.9&&z0>-34.2&&z0<18.3)     // west deck band
                         || (z0>-38.75&&z0<-37.05&&x0>-48.2&&x1<10.2);  // south deck band
                R.quadP(V3(x0,h00,z0),V3(x1,h10,z0),V3(x1,h11,z1),V3(x0,h01,z1),V3(0,1,0),
                        deck ? RGB(150,132,120) : COL_CONCRETE);
            }
        }
    }
    // fill the visible outer flats so the world doesn't end at the park edge
    R.quadP(V3(-75,0,-60),V3(75,0,-60),V3(75,0,-42),V3(-75,0,-42),V3(0,1,0),RGB(158,160,150));
    R.quadP(V3(26,0,-42),V3(75,0,-42),V3(75,0,28),V3(26,0,28),V3(0,1,0),RGB(158,160,150));
    R.quadP(V3(-75,0,-42),V3(-52,0,-42),V3(-52,0,28),V3(-75,0,28),V3(0,1,0),RGB(158,160,150));
    // ground between park and boardwalk skirt (stairs zone x 2..16 handled separately)
    R.quadP(V3(-52,0,23.4),V3(2,0,23.4),V3(2,0,27.94),V3(-52,0,27.94),V3(0,1,0),COL_CONCRETE);
    R.quadP(V3(16,0,23.4),V3(26,0,23.4),V3(26,0,27.94),V3(16,0,27.94),V3(0,1,0),COL_CONCRETE);
}
static void drawStairs(Renderer&R){
    for(int k=0;k<4;k++){
        double z0=28.0-(k+1)*1.05, z1=z0+1.05, y=0.9-0.225*(k+1);
        addBoxWH(R,V3(9,y-0.1125,(z0+z1)/2),7,0.1125,1.05/2,COL_WOOD);
        R.quadP(V3(2,y,28.0),V3(16,y,28.0),V3(16,y-0.9,28.0),V3(2,y-0.9,28.0),V3(0,0,-1),COL_WOOD2);
    }
}
static void drawBoardwalk(Renderer&R){
    for(int i=0;i<16;i++){                              // alternating planks
        double z0=28.0+i*0.5, z1=z0+0.5;
        R.quadP(V3(-60,0.9,z0),V3(60,0.9,z0),V3(60,0.9,z1),V3(-60,0.9,z1),
                V3(0,1,0), i&1 ? COL_WOOD : COL_WOOD2);
    }
    addBoxWH(R,V3(0,0.45,36.06),60,0.45,0.05,COL_WOOD2);    // ocean-side skirt
    addBoxWH(R,V3(0,0.45,27.95),60,0.45,0.05,COL_WOOD2);    // park-side skirt
    addBoxWH(R,V3(-60.1,0.45,32),0.12,0.95,4.05,COL_WOOD2); // end caps
    addBoxWH(R,V3( 60.1,0.45,32),0.12,0.95,4.05,COL_WOOD2);
}
static void drawSandBeach(Renderer&R){
    for(int i=0;i<8;i++){
        double z0=36.2+i*2.0, z1=z0+2.0;
        uint32_t c = (z0>=48.5)? mixC(COL_SAND,COL_WET,(z0-48.5)/3.0) : COL_SAND;
        R.quadP(V3(-75,0,z0),V3(75,0,z0),V3(75,0,z1),V3(-75,0,z1),V3(0,1,0),c);
    }
}
static void drawOcean(Renderer&R){
    double zb[8]={52.5,55.5,59.5,65,73,85,105,140};
    for(int r=0;r<7;r++){
        double z0=zb[r], z1=zb[r+1];
        uint32_t base = mixC(RGB(74,158,168), RGB(36,96,140), r/6.0);
        for(int s=0;s<8;s++){
            double x0=-76.0+s*19.0, x1=x0+19.0;
            double a0=clampd((z0-52.5)/10.0,0.06,1.0), a1=clampd((z1-52.5)/10.0,0.06,1.0);
            auto w=[&](double x,double z,double a){ return -0.05+std::sin(x*0.16+gTime*1.2+z*0.13)*0.42*a; };
            R.quadP(V3(x0,w(x0,z0,a0),z0),V3(x1,w(x1,z0,a1),z0),V3(x1,w(x1,z1,a1),z1),V3(x0,w(x0,z1,a0),z1),
                    V3(0,1,0), shadeC(base, 0.88+0.24*std::sin(x0*0.31+gTime*1.4+r)));
        }
    }
    for(int f=0;f<3;f++){                               // scrolling foam lines
        double zf = 52.3+f*0.9 + std::sin(gTime*0.55+f*2.1)*0.8;
        for(int s=0;s<19;s++){
            if((s+f)%4==3) continue;
            double x0=-74.0+s*8.0;
            R.quadP(V3(x0,0.02,zf),V3(x0+6.6,0.02,zf),V3(x0+6.6,0.02,zf+0.55),V3(x0,0.02,zf+0.55),
                    V3(0,1,0), RGB(242,247,246));
        }
    }
}
static void drawRailsScene(Renderer&R){
    for(int i=0;i<3;i++){
        Rail&r=gRails[i];
        V3 A(r.a.x,r.ya,r.a.z), B(r.b.x,r.yb,r.b.z);
        addSegBox(R,A,B,0.05,0.05,COL_RAIL);
        double L=std::sqrt((r.b.x-r.a.x)*(r.b.x-r.a.x)+(r.b.z-r.a.z)*(r.b.z-r.a.z));
        int n=int(L/3.0);
        for(int k=0;k<=n;k++){
            double t=double(k)/n, x=lerpd(r.a.x,r.b.x,t), z=lerpd(r.a.z,r.b.z,t), y=lerpd(r.ya,r.yb,t);
            double gy=groundH(x,z);
            addBoxWH(R,V3(x,(gy+y)/2,z),0.035,(y-gy)/2,0.035,RGB(140,144,150));
        }
    }
}

// =====================================================================================
// SYSTEM: PLAYER, MOVEMENT, TRICKS, BAILS
// The skater is a point mass on the height field. Grounded: heading-turn steering +
// push acceleration + slope acceleration from the surface normal + rolling friction;
// launch happens automatically when the surface falls away faster than free-fall
// (quarterpipe lips, the kicker). Airborne: gravity, queued 180-degree spins that
// animate at a fixed rate, one flip at a time that must complete before landing, a
// hold-to-melon-grab, and auto-grind snap onto rail segments. Landing with a spin or
// flip unfinished, slamming a steep wall, or hitting SHIFT = bail (a fail state that
// kills the combo). COMBO: chained tricks within COMBO_WINDOW s each raise the
// multiplier (up to x6) applied to every trick's base difficulty score.
// =====================================================================================
struct Popup { std::string s; double age; uint32_t col; int sc; };
static std::vector<Popup> gPops;
static void addPop(const std::string&s,uint32_t col,int sc=2){ gPops.push_back({s,0,col,sc}); if((int)gPops.size()>6) gPops.erase(gPops.begin()); }

struct Player {
    V3 pos, vel;                 // pos.y == deck/ground level when grounded
    double heading=0;            // radians, atan2(x,z) convention
    int st=0;                    // 0 ride | 1 air | 2 grind | 3 bail
    // ollie charge
    bool charging=false; double charge=0;
    double gvy=0;                  // smoothed d(ground height)/dt while riding -> lip launches
    // trick state (airborne)
    double spinTarget=0, spinCur=0;      // queued / animated radians
    int    flipType=0;                    // 1 kick, 2 heel, 3 shove-it
    double flipProg=0, flipDur=0.5;
    bool   grab=false, grabEver=false, wasFakie=false;
    double airT=0;
    // grind
    int    railIdx=-1; double railT=0, grindM=0, railSpeed=0, wob=0, railCd=0; int grindSign=1;
    // bail
    double bailT=0, rollB=0;
    V3     boardP, boardV; double boardYaw=0, boardRoll=0, boardSpin=0;
    // scoring / session
    double score=0, comboT=0, session=150, shake=0;
    int    combo=0;
};
static Player gP;
static double gBest=0;
static const double GRAV=22.0, COMBO_WINDOW=3.4, SPIN_RATE=9.0;

struct Input { bool accel=false,brake=false,left=false,right=false,grab=false,bail=false,space=false; };

static void resetAirTricks(){
    gP.spinTarget=gP.spinCur=0; gP.flipType=0; gP.flipProg=0; gP.grab=false;
    gP.grabEver=false; gP.airT=0;
    V3 fwd=dirVec(gP.heading);
    gP.wasFakie = gP.vel.dot(fwd) < -0.4;
}
static void resetRun(){
    gP = Player();
    gP.pos=V3(-8,0,8); gP.pos.y=groundH(gP.pos.x,gP.pos.z);
    gP.heading=PI;                       // facing the bowl + funbox, walkway behind
    gP.st=0;
    gPops.clear();
    initNPCs();
}
// --- trick inputs (also called by --selftest) ------------------------------------------
static void doOllie(){                   // release of held SPACE while grounded
    if(gP.st!=0 || !gP.charging) return;
    double c=std::max(0.12,gP.charge);
    gP.charging=false; gP.charge=0;
    resetAirTricks();
    gP.vel.y=4.6+3.4*c; gP.st=1;
}
static void doSpin(int dir){             // dir -1 left / +1 right; stacks for 360/540/720
    if(gP.st!=1) return;
    gP.spinTarget=clampd(gP.spinTarget+dir*PI,-8*PI,8*PI);
}
static void doFlip(int k){               // 1 kick 2 heel 3 shove; one flip per air
    if(gP.st!=1 || gP.flipType) return;
    gP.flipType=k; gP.flipProg=0;
    gP.flipDur = (k==1)?0.50 : (k==2)?0.54 : 0.40;
}
// --- scoring ---------------------------------------------------------------------------
static const char* flipName(int t){ return t==1?"KICKFLIP":t==2?"HEELFLIP":"SHOVE-IT"; }
static void scorePopupTail(std::string&s,double gain){
    char buf[48]; std::snprintf(buf,sizeof buf," +%d",int(gain)); s+=buf;
    if(gain>=1200) s+="  INSANE!"; else if(gain>=650) s+="  SICK!"; else if(gain>=300) s+="  CLEAN!";
}
static void scoreAir(){                  // called on a CLEAN landing, before combo++
    int halves=int(std::llround(std::fabs(gP.spinTarget)/PI));
    double base = halves*60.0
                + (gP.flipType==1?100 : gP.flipType==2?110 : gP.flipType==3?60 : 0.0)
                + (gP.grabEver?90:0.0);
    if(base>0){
        if(gP.wasFakie) base=std::ceil(base*1.15);
        double mult=std::min(1.0+gP.combo,6.0);
        double gain=base*(1.0+std::min(gP.airT,1.6)*0.25)*mult;
        gP.score+=gain;
        std::string s;
        if(gP.wasFakie) s+="FAKIE ";
        if(halves>0){ char b[24]; std::snprintf(b,sizeof b,"%d ",halves*180); s+=b; }
        if(gP.flipType) s+=std::string(flipName(gP.flipType))+" ";
        if(gP.grabEver) s+="MELON ";
        s.pop_back();
        scorePopupTail(s,gain);
        addPop(s, halves+gP.flipType+(gP.grabEver?1:0)>1 ? RGB(255,214,110) : RGB(240,240,230), 2);
        gP.combo++; gP.comboT=COMBO_WINDOW;
    }
}
static void scoreGrind(){                // called when the rail is ridden off the end
    double mult=std::min(1.0+gP.combo,6.0);
    double base=(gP.grindM*32.0*gRails[gP.railIdx].mult)
              + (gP.grindM>40?400 : gP.grindM>18?150 : 0);
    double gain=base*mult;
    gP.score+=gain;
    std::string s=gRails[gP.railIdx].name;
    if(gP.grindSign<0) s="F "+s;
    char b[40]; std::snprintf(b,sizeof b," %.0fM",gP.grindM); s+=b;
    scorePopupTail(s,gain);
    addPop(s,RGB(150,235,255),2);
    gP.combo++; gP.comboT=COMBO_WINDOW;
}
static void doBail(const char* why){     // THE fail state: tumble, combo wiped
    if(gP.st==3) return;
    bool hadCombo=gP.combo>0;
    gP.st=3; gP.bailT=1.45; gP.rollB=0;
    gP.combo=0; gP.comboT=0; gP.shake=1.0;
    gP.boardP=gP.pos; gP.boardV=gP.vel*0.75+V3(0,3.2,0);
    gP.boardYaw=gP.heading; gP.boardRoll=0;
    gP.boardSpin=(std::rand()%100<50?-9.0:9.0);
    std::string s=why; if(hadCombo) s+="  COMBO LOST";
    addPop(s,RGB(255,120,96),2);
}

// =====================================================================================
// SYSTEM: RENDERING (player) + HUD
// The skater is built from oriented boxes every frame: the board axes take the trick
// rotation (spin yaw, board roll/pitch for flips), the body axes stay mostly upright
// with a crouch/tuck/grab-lean pose.
// =====================================================================================
static Renderer R;                                // one framebuffer-sized renderer
static void R2cam(const V3&eye,const V3&look,double fovDeg){
    R.cam.eye=eye;
    R.cam.fwd=(look-eye).norm();
    R.cam.right=R.cam.fwd.cross(V3(0,1,0)).norm();   // screen-right = fwd x up (not mirrored)
    R.cam.up=R.cam.right.cross(R.cam.fwd);
    R.cam.f=R.h*0.5/std::tan(fovDeg*PI/360.0);
}
static void drawBoard(Renderer&Rt,const V3&C,V3 X,V3 Y,V3 Z){
    addBox(Rt,C, X*0.105,Y*0.022,Z*0.27, RGB(134,84,44));            // ply deck
    addBox(Rt,C+Y*0.024, X*0.095,Y*0.006,Z*0.25, RGB(36,34,38));     // grip tape
    for(int sx=-1;sx<=1;sx+=2) for(int sz=-1;sz<=1;sz+=2){           // wheels + trucks
        addBox(Rt,C+X*(sx*0.088)-Y*0.075+Z*(sz*0.175), X*0.028,Y*0.036,Z*0.036, RGB(238,232,214));
        addBox(Rt,C+X*(sx*0.03)-Y*0.045+Z*(sz*0.155), X*0.028,Y*0.02,Z*0.05, RGB(150,155,165));
    }
}
static void drawSkater(Renderer&Rt){
    if(gP.st==3){                                                    // mid-bail: sprawl + fly-off board
        drawBoard(Rt,gP.boardP,V3(std::cos(gP.boardRoll),std::sin(gP.boardRoll),0)*1.0,
                  V3(-std::sin(gP.boardRoll),std::cos(gP.boardRoll),0),V3(0,0,1));
        V3 F=dirVec(gP.heading), X=V3(0,1,0).cross(F);
        double r=gP.rollB; V3 Y2=V3(0,1,0)*std::cos(r)+F*std::sin(r)*0.6;
        auto B=[&](double cx,double cy,double cz,double hx,double hy,double hz,uint32_t col){
            addBox(Rt,gP.pos+X*cx+Y2*cy+F*cz, X*hx,Y2*hy,F*hz,col); };
        B( 0.10,0.42,0.16,0.062,0.40,0.062,RGB(46,58,102)); B(-0.10,0.42,-0.16,0.062,0.40,0.062,RGB(46,58,102));
        B( 0.0,1.04,0.0,0.155,0.27,0.095,RGB(38,140,138));
        B( 0.0,1.44,0.02,0.09,0.105,0.088,RGB(226,178,138));
        B( 0.0,1.54,0.0,0.096,0.05,0.096,RGB(214,74,60));
        B( 0.26,1.18,0.1,0.048,0.24,0.048,RGB(38,140,138)); B(-0.26,1.18,-0.1,0.048,0.24,0.048,RGB(38,140,138));
        return;
    }
    bool air=(gP.st==1), grind=(gP.st==2);
    double yawV=gP.heading+(air? gP.spinCur:0.0);
    V3 F=dirVec(yawV), X=V3(0,1,0).cross(F);
    double roll=0.0;
    if(grind) roll=std::sin(gP.wob)*0.05;
    if(air&&gP.grab) roll=0.26;
    V3 Yb=V3(0,1,0);
    if(std::fabs(roll)>1e-4){ Yb=V3(-X.x*std::sin(roll),std::cos(roll),-X.z*std::sin(roll)); X=V3(X.x*std::cos(roll),std::sin(roll),X.z*std::cos(roll)); }
    auto B=[&](double cx,double cy,double cz,double hx,double hy,double hz,uint32_t col){
        addBox(Rt,gP.pos+X*cx+Yb*cy+F*cz, X*hx,Yb*hy,F*hz,col); };
    uint32_t pants=RGB(46,58,102), shirt=RGB(38,140,138), skin=RGB(226,178,138),
             cap=RGB(214,74,60), shoe=RGB(240,238,230);
    double crouch=(gP.st==0)?gP.charge*0.26:0.0;
    double tuck=(air&&!gP.grab)?0.12:0.0;
    double legH=0.40-0.5*crouch-0.55*tuck, legY=0.38-0.5*crouch-0.38*tuck;
    double stanceF=0.14+tuck*0.10, stanceB=-0.15-tuck*0.10;
    if(grind){ legH=0.40; legY=0.38; stanceF=0.13; stanceB=-0.14; }
    B( 0.11,legY,stanceF,0.065,legH,0.065,pants); B(-0.11,legY,stanceB,0.065,legH,0.065,pants);
    B( 0.11,legY-legH-0.035,stanceF+0.03,0.065,0.038,0.105,shoe);
    B(-0.11,legY-legH-0.035,stanceB+0.03,0.065,0.038,0.105,shoe);
    double torsoY=legY+legH+0.26;
    B(0,torsoY,0,0.16,0.27,0.10,shirt);
    B(0,torsoY+0.40,0.01,0.09,0.105,0.09,skin);
    B(0,torsoY+0.505,-0.01,0.095,0.045,0.095,cap);
    B(0,torsoY+0.475,0.10,0.075,0.02,0.045,cap);            // cap brim
    if(grind){                                              // arms out for balance
        B( 0.27,torsoY+0.10,0,0.10,0.05,0.05,shirt); B(-0.27,torsoY+0.10,0,0.10,0.05,0.05,shirt);
    } else if(air&&gP.grab){                                // melon: right hand to rail
        B( 0.20,0.72,0.10,0.05,0.20,0.05,shirt); B(-0.24,torsoY+0.06,0,0.05,0.22,0.05,shirt);
    } else if(air){                                         // tucked knees, arms hugged
        B( 0.24,torsoY+0.02,0.02,0.05,0.20,0.05,shirt); B(-0.24,torsoY+0.02,0.02,0.05,0.20,0.05,shirt);
    } else {
        double swing=gP.st==0?std::sin(gTime*6.0)*0.05:0.0;
        B( 0.235,torsoY-0.03,swing,0.05,0.24,0.05,shirt); B(-0.235,torsoY-0.03,-swing,0.05,0.24,0.05,shirt);
    }
    // board: gets the spin + flip animation, floats briefly mid-flip
    double yawB=gP.heading+(gP.flipType==3? gP.flipProg*PI:0.0);
    double rollB=(gP.flipType==1)? -2*PI*gP.flipProg : (gP.flipType==2)? 2*PI*gP.flipProg : 0.0;
    double pitchB=(air&&gP.grab)?0.35:0.0;
    V3 BF=dirVec(yawB), BX=V3(0,1,0).cross(BF), BY=V3(0,1,0);
    { double c=std::cos(rollB), s=std::sin(rollB);
      V3 nX=BX*c+BY*s, nY=-BX*s+BY*c; BX=nX; BY=nY; }
    { double c=std::cos(pitchB), s=std::sin(pitchB);
      V3 nY=BY*c+BF*s, nF=-BY*s+BF*c; BY=nY; BF=nF; }
    V3 BC=gP.pos+V3(0,0.115,0);
    if(air) BC.y=gP.pos.y+0.10+0.20*std::sin(PI*gP.flipProg);
    drawBoard(Rt,BC,BX,BY,BF);
}

// --- the physics tick -------------------------------------------------------------------
static void stepPlayer(double dt,const Input& in){
    double sp=std::hypot(gP.vel.x,gP.vel.z);
    double steer=(in.right?1.0:0.0)-(in.left?1.0:0.0);
    gP.railCd=std::max(0.0,gP.railCd-dt);          // re-grind cooldown after a disembark

    if(in.bail){                                   // active bail attempts (edge-driven)
        if(gP.st==0&&sp>2.5) doBail("BAIL");
        else if(gP.st==1)    doBail("BAIL");
        else if(gP.st==2)    doBail("BAIL ON RAIL");
    }

    if(gP.st==0){                                  // ---- grounded riding ----
        gP.heading -= steer*clampd(2.6-sp*0.11,1.0,2.2)*dt;   // heading grows toward -x, so D(+steer) turns screen-right
        V3 fwd=dirVec(gP.heading);
        if(steer!=0.0&&sp>0.05){                     // carving: the deck takes velocity with it
            gP.vel.x=fwd.x*sp; gP.vel.z=fwd.z*sp;
        }
        if(in.accel) { gP.vel.x+=fwd.x*7.0*dt; gP.vel.z+=fwd.z*7.0*dt; }
        if(in.brake&&sp>0.01){ double nv=std::max(0.0,sp-6.0*dt); gP.vel.x*=nv/sp; gP.vel.z*=nv/sp; }
        if(in.space){ gP.charging=true; gP.charge=std::min(1.0,gP.charge+dt/0.55); }
        // slope acceleration from the surface normal (capped near-vertical)
        V3 n=groundN(gP.pos.x,gP.pos.z); double ny=std::max(n.y,0.30);
        gP.vel.x += clampd(-GRAV*n.x/ny,-18,18)*dt;
        gP.vel.z += clampd(-GRAV*n.z/ny,-18,18)*dt;
        if(!in.accel&&sp>0.001){                   // rolling friction
            double nv=std::max(0.0,sp-(0.22*sp+0.28)*dt); gP.vel.x*=nv/sp; gP.vel.z*=nv/sp;
        }
        sp=std::hypot(gP.vel.x,gP.vel.z);
        if(sp>15.0){ gP.vel.x*=15.0/sp; gP.vel.z*=15.0/sp; }
        // move; ledges become step-ups (cost speed) or walls (stop) or pops (launch)
        double ox=gP.pos.x, oz=gP.pos.z;
        gP.pos.x+=gP.vel.x*dt; gP.pos.z+=gP.vel.z*dt;
        double h=groundH(gP.pos.x,gP.pos.z), dy=h-gP.pos.y;
        if(dy>0.02){
            V3 nn=groundN(gP.pos.x,gP.pos.z);
            bool wall=(nn.y<0.40&&dy>0.34)||(nn.y<0.55&&dy>0.8);
            if(wall){                              // slammed into a wall: stop dead
                gP.pos.x=ox; gP.pos.z=oz;
                if(sp>7.0&&gP.shake<0.25){ addPop("SMACK!",RGB(255,180,120),2); gP.shake=0.5; }
                gP.vel.x*=0.15; gP.vel.z*=0.15; gP.gvy=0;
            } else if(dy<0.40){                    // step up a ledge, trading speed
                gP.pos.y=h;
                double vs=std::hypot(gP.vel.x,gP.vel.z);
                if(vs>0.05){ double e=vs*vs-2*GRAV*dy; double nv=(e>0.25?std::sqrt(e):0.3);
                             gP.vel.x*=nv/vs; gP.vel.z*=nv/vs; }
                gP.gvy=clampd(dy/dt,-16,16);
            } else { gP.pos.x=ox; gP.pos.z=oz; gP.vel.x*=0.15; gP.vel.z*=0.15; gP.gvy=0; }
        } else {
            if(std::fabs(dy)<0.45) gP.gvy=clampd(dy/dt,-16,16);   // keep last climb pop on cliffs
            double yFree=gP.pos.y+gP.gvy*dt-0.5*GRAV*dt*dt;       // surface fell away? launch!
            if(h<yFree-0.004&&dy<0.001){
                gP.pos.y=std::max(yFree,h); gP.vel.y=gP.gvy; gP.st=1; resetAirTricks();
            } else gP.pos.y=h;
        }
    }
    else if(gP.st==1){                             // ---- airborne ----
        if(gP.spinCur<gP.spinTarget) gP.spinCur=std::min(gP.spinTarget,gP.spinCur+SPIN_RATE*dt);
        else if(gP.spinCur>gP.spinTarget) gP.spinCur=std::max(gP.spinTarget,gP.spinCur-SPIN_RATE*dt);
        if(gP.flipType) gP.flipProg=std::min(1.0,gP.flipProg+dt/gP.flipDur);
        gP.grab=in.grab; if(gP.grab) gP.grabEver=true;
        gP.vel.y-=GRAV*dt;
        gP.pos+=gP.vel*dt; gP.airT+=dt;
        // auto-grind: snap when above a rail with a completed trick and decent alignment
        bool trickDone=std::fabs(gP.spinTarget-gP.spinCur)<0.28 && (!gP.flipType||gP.flipProg>0.96);
        double spAir=std::hypot(gP.vel.x,gP.vel.z);
        if(trickDone&&gP.railCd<=0&&!in.bail&&spAir>2.0&&gP.vel.y<1.6){
            for(int i=0;i<3;i++){
                Rail&r=gRails[i]; double dist;
                double t=railClosest(r,gP.pos.x,gP.pos.z,dist);
                if(dist>0.42) continue;
                double ry=lerpd(r.ya,r.yb,t);
                if(gP.pos.y<ry-0.12||gP.pos.y>ry+0.95) continue;
                double rlen=std::sqrt((r.b.x-r.a.x)*(r.b.x-r.a.x)+(r.b.z-r.a.z)*(r.b.z-r.a.z));
                double rhx=(r.b.x-r.a.x)/rlen, rhz=(r.b.z-r.a.z)/rlen;
                double al=(gP.vel.x*rhx+gP.vel.z*rhz)/spAir;
                if(std::fabs(al)<0.55) continue;
                gP.st=2; gP.railIdx=i; gP.railT=t; gP.grindM=0; gP.wob=0;
                gP.grindSign=(al>=0)?1:-1; gP.railSpeed=spAir;
                gP.heading=std::atan2(rhx*gP.grindSign,rhz*gP.grindSign);
                gP.vel.y=0;
                break;
            }
        }
        // landing evaluation
        double h=groundH(gP.pos.x,gP.pos.z);
        if(gP.pos.y<=h+0.05&&gP.vel.y<0){
            gP.pos.y=h;
            bool spinMiss=std::fabs(gP.spinTarget-gP.spinCur)>0.34;
            bool flipMiss=(gP.flipType&&gP.flipProg<0.97);
            V3 n=groundN(gP.pos.x,gP.pos.z);
            if(in.bail)                doBail("BAIL");
            else if(spinMiss||flipMiss) doBail("INCOMPLETE!");
            else if(n.y<0.42)          doBail("SLAM!");       // landed on a steep wall
            else { gP.vel.y=0; gP.st=0; gP.gvy=0; gP.charging=false; gP.charge=0; scoreAir(); }
        }
        if(gP.pos.y>150){ doBail("LOST TO THE SKY"); gP.pos=V3(0,0,10); }  // safety net
    }
    else if(gP.st==2){                             // ---- grinding ----
        Rail&r=gRails[gP.railIdx];
        double rlen=std::sqrt((r.b.x-r.a.x)*(r.b.x-r.a.x)+(r.b.z-r.a.z)*(r.b.z-r.a.z));
        double slopeAlong=((r.yb-r.ya)/rlen)*gP.grindSign;
        gP.railSpeed += (-GRAV*slopeAlong-0.30)*dt;           // gravity along rail + friction
        gP.railT += gP.grindSign*gP.railSpeed*dt/rlen;
        gP.grindM += gP.railSpeed*dt; gP.wob+=dt*9.0;
        gP.pos.x=lerpd(r.a.x,r.b.x,gP.railT); gP.pos.z=lerpd(r.a.z,r.b.z,gP.railT);
        gP.pos.y=lerpd(r.ya,r.yb,clampd(gP.railT,0,1));
        if(gP.railT>1.0||gP.railT<0.0){                       // ridden off the end: land it
            gP.railT=clampd(gP.railT,0,1);
            gP.pos.x=lerpd(r.a.x,r.b.x,gP.railT); gP.pos.z=lerpd(r.a.z,r.b.z,gP.railT);
            gP.pos.y=lerpd(r.ya,r.yb,gP.railT)-0.02;
            V3 hv=dirVec(gP.heading); gP.vel=hv*gP.railSpeed; gP.vel.y=-0.5;
            gP.st=1; resetAirTricks(); gP.grabEver=false; gP.railCd=0.55;      // the grind itself is scored now
            scoreGrind();
        } else if(gP.railSpeed<0.6&&std::fabs(slopeAlong)<0.05){ // ground to a halt on the bar
            V3 hv=dirVec(gP.heading); gP.vel=hv*0.4; gP.vel.y=2.4;
            gP.st=1; resetAirTricks(); gP.grabEver=false; gP.railCd=0.55;
            scoreGrind();
        }
    }
    else if(gP.st==3){                             // ---- bailing: tumble + board rolls off ----
        gP.bailT-=dt;
        gP.vel.x-=gP.vel.x*2.4*dt; gP.vel.z-=gP.vel.z*2.4*dt;
        gP.pos.x+=gP.vel.x*dt; gP.pos.z+=gP.vel.z*dt;
        gP.pos.y=groundH(gP.pos.x,gP.pos.z)+0.10;
        gP.rollB+=6.2*dt;
        gP.boardV.y-=GRAV*dt; gP.boardP+=gP.boardV*dt;
        double hb=groundH(gP.boardP.x,gP.boardP.z);
        if(gP.boardP.y<hb){ gP.boardP.y=hb; gP.boardV.y*=-0.42; gP.boardV.x*=0.7; gP.boardV.z*=0.7; gP.boardSpin*=0.6; }
        gP.boardRoll+=gP.boardSpin*dt;
        if(gP.bailT<=0){
            gP.st=0; gP.vel=V3(0,0,0); gP.pos.y=groundH(gP.pos.x,gP.pos.z);
            gP.charging=false; gP.charge=0; gP.gvy=0;
        }
    }
}
// --- world tick: clocks, NPCs, popups, combo timer, session timer ------------------------
static V3 camEye, camLook;
static bool gCamSnap=false;
static bool gOver=false;
static void stepWorld(double dt,int state){
    gTime+=dt;
    updateNPCs(dt,gP.pos,std::hypot(gP.vel.x,gP.vel.z));
    for(Popup&p:gPops) p.age+=dt;
    while(gPops.size()&&gPops.front().age>1.7) gPops.erase(gPops.begin());
    if(state==1){
        if(gP.comboT>0){ gP.comboT-=dt; if(gP.comboT<=0) gP.combo=0; }
        gP.session-=dt;
        if(gP.session<=0&&!gOver){ gOver=true; gBest=std::max(gBest,gP.score); }
    }
    gP.shake*=std::exp(-3.2*dt);
}
// --- follow camera: behind + above, lags slightly, ground-clamped, reads the player -----
static void updateCam(double dt,int state){
    V3 eyeT, lookT;
    double sp=std::hypot(gP.vel.x,gP.vel.z);
    if(state==0){
        double a=gTime*0.16;
        eyeT=V3(14+std::cos(a)*30.0,7.5,14+std::sin(a)*30.0);
        lookT=V3(-8,1.6,-6);
    } else {
        V3 fwd=dirVec(gP.heading);
        double dist=clampd(5.6+sp*0.22,5.6,9.4);
        V3 rt(-fwd.z,0,fwd.x);                       // player's right on screen
        lookT=gP.pos+fwd*(1.2+sp*0.15)+rt*0.45+V3(0,1.15,0);
        eyeT=gP.pos-fwd*(dist+0.9)+rt*1.35+V3(0,2.05+sp*0.055,0);   // over-the-shoulder so board reads
    }
    eyeT.y=std::max(eyeT.y,groundH(eyeT.x,eyeT.z)+0.72);
    if(gCamSnap){ camEye=eyeT; camLook=lookT; gCamSnap=false; }
    else {
        double kE=1.0-std::exp(-dt*(state==0?2.2:3.6)), kL=1.0-std::exp(-dt*(state==0?2.2:5.0));
        camEye=camEye+(eyeT-camEye)*kE;
        camLook=camLook+(lookT-camLook)*kL;
    }
    V3 sh(0,0,0);
    if(gP.shake>0.02){
        sh=V3(std::sin(gTime*63.1),std::cos(gTime*57.7),std::sin(gTime*71.3))*gP.shake*0.22;
    }
    R2cam(camEye+sh,camLook, state==0? 62.0 : 60.0+std::min(10.0,sp*0.9));
}

// --- scenery: palms, shack, benches, lights, gulls --------------------------------------
static const uint32_t PALM_TRUNK=RGB(140,106,70), PALM_TRUNK2=RGB(120,88,58);
static const uint32_t PALM_A=RGB(54,142,64), PALM_B=RGB(76,170,80);
static const double PALMS[8][2]={ {-51,-30},{-51,10},{-51,37},{40,37},{52,-20},{22,44},{-30,45},{50,20} };
static void addFrond(Renderer&R,const V3&root,double yaw,double sway,uint32_t col){
    V3 F=dirVec(yaw); V3 side=V3(0,1,0).cross(F); double L=2.3;
    V3 p0=root, p1=root+F*(L*0.55)+V3(0,L*0.42+sway,0), p2=root+F*L+V3(0,L*0.10+sway*2.2,0);
    R.quadP(p0-side*0.30,p1-side*0.30,p2,p0+side*0.30,V3(0,1,0.3),col);
}
static void drawPalm(Renderer&R,double px,double pz,double ph){
    double y0=groundH(px,pz);
    for(int k=0;k<7;k++){
        double sway=std::sin(gTime*0.8+ph)*0.011*(k+1)*(k+1);
        V3 C(px+sway*10, y0+0.45+k*0.86, pz+sway*4);
        double hs=0.145-0.009*k;
        addBoxWH(R,C+V3(0,sway*0.4,0), hs,0.46,hs, k<3?PALM_TRUNK:PALM_TRUNK2);
    }
    V3 top(px+std::sin(gTime*0.8+ph)*0.72, y0+0.45+6.6, pz+std::sin(gTime*0.8+ph)*0.30);
    for(int f=0;f<7;f++){
        double a=f*(2*PI/7)+ph*0.7;
        addFrond(R,top,a+std::sin(gTime*0.9+ph+f)*0.05, std::sin(gTime*1.1+ph+f*0.6)*0.05, f&1?PALM_A:PALM_B);
    }
    addBoxWH(R,top+V3(0.16,-0.28,0.10),0.075,0.075,0.075,RGB(124,90,56));   // coconuts
    addBoxWH(R,top+V3(-0.14,-0.30,-0.06),0.07,0.07,0.07,RGB(124,90,56));
}
static void drawScenery(Renderer&R){
    for(int i=0;i<8;i++) drawPalm(R,PALMS[i][0],PALMS[i][1],i*1.7);
    // taco shack on the boardwalk: body, striped awning, sign, open window
    { double x=34.0,z=31.6;
      addBoxWH(R,V3(x,1.9,z),3.1,1.35,2.05,RGB(122,178,176));
      for(int i=0;i<6;i++)
        R.quadP(V3(x-3.0+i*1.0,2.62,z-2.6),V3(x-2.62+i*1.0,2.62,z-2.6),V3(x-2.62+i*1.0,3.5,z-3.15),V3(x-3.0+i*1.0,3.5,z-3.15),
                V3(0,0.9,-1), i&1?RGB(226,74,60):RGB(242,238,224));
      addBoxWH(R,V3(x,4.15,z+0.2),3.3,0.35,2.2,RGB(96,150,150));
      R.quadP(V3(x-2.4,4.6,z-2.02),V3(x+2.4,4.6,z-2.02),V3(x+2.4,3.7,z-2.02),V3(x-2.4,3.7,z-2.02),
              V3(0,0,-1),RGB(240,150,60));
      addBoxWH(R,V3(x-1.2,2.3,z-2.06),1.1,0.55,0.06,RGB(40,34,30));         // window
      addBoxWH(R,V3(x+1.6,1.75,z-2.1),0.55,0.95,0.05,RGB(84,58,40));        // door
    }
    for(int i=0;i<4;i++){                                                   // benches
        double bx=-42.0+i*26.0, bz=33.0;
        addBoxWH(R,V3(bx,1.10,bz),1.35,0.055,0.42,COL_WOOD);
        addBoxWH(R,V3(bx,1.36,bz+0.40),1.35,0.28,0.05,COL_WOOD2);
        addBoxWH(R,V3(bx-1.15,0.68,bz),0.07,0.68,0.34,RGB(70,74,70));
        addBoxWH(R,V3(bx+1.15,0.68,bz),0.07,0.68,0.34,RGB(70,74,70));
    }
    for(int i=0;i<3;i++){                                                   // palm-side trash cans
        double cx=-26.0+i*30.0, cz=25.2;
        addBoxWH(R,V3(cx,0.55,cz),0.42,0.55,0.42,RGB(46,92,74));
        addBoxWH(R,V3(cx,1.14,cz),0.46,0.05,0.46,RGB(36,72,58));
    }
    // boombox by the dancers
    addBoxWH(R,V3(28.9,1.20,33.3),0.42,0.18,0.16,RGB(38,38,44));
    for(int s=0;s<5;s++)
      addBoxWH(R,V3(28.9-0.30+s*0.15,1.44+ (0.10+0.09*std::sin(gTime*7.0+s*1.7)),33.3),
               0.045,0.07+0.06*std::sin(gTime*7.0+s*1.7),0.03,RGB(120,230,140));
    // string lights: west lightpole -> shack
    { V3 p0(-46.0,5.0,-14.0), p1(31.0,4.2,-12.0);
      addBoxWH(R,V3(p0.x,2.5,p0.z),0.09,2.5,0.09,RGB(70,74,72));
      addBoxWH(R,V3(p1.x,2.1,p1.z),0.09,2.1,0.09,RGB(70,74,72));
      int n=14;
      for(int i=0;i<n;i++){
        double t0=double(i)/n, t1=double(i+1)/n;
        auto P=[&](double t){ double sag=std::sin(t*PI)*1.35; return V3(lerpd(p0.x,p1.x,t),lerpd(p0.y,p1.y,t)-sag,lerpd(p0.z,p1.z,t)); };
        addSegBox(R,P(t0),P(t1),0.018,0.018,RGB(40,44,40));
        if(i%2==0){ uint32_t bulb=RGB(255,222,150);
          addBoxWH(R,P((t0+t1)/2)+V3(0,-0.14,0),0.055,0.075,0.055,bulb,0.85); }
      }
    }
    // pennant flag on the funbox (the one rippling cloth)
    { double bx=-14,by=1.4,bz=-8;
      addBoxWH(R,V3(bx,by+0.9,bz),0.03,0.9,0.03,RGB(80,80,84));
      V3 fp(bx+0.03,by+1.65,bz), F(1,0,0);
      for(int i=0;i<6;i++){
        double rip=std::sin(gTime*5.0+i*0.9)*0.05*(i+1)/6.0;
        double x0=bx+0.03+i*0.16, x1=x0+0.16;
        R.quadP(V3(x0,by+1.65+rip*0.5,bz),V3(x1,by+1.65+rip,bz),V3(x1,by+1.30+rip,bz),V3(x0,by+1.30+rip*0.5,bz),
                V3(0,0.6,-1), i&1?RGB(240,150,60):RGB(226,88,60));
      }
    }
    // far skirts so the horizon never shows sky under the ground line
    R.quadP(V3(-300,-0.02,140),V3(300,-0.02,140),V3(300,-0.02,600),V3(-300,-0.02,600),V3(0,1,0),RGB(40,98,140));
    R.quadP(V3(-300,-0.02,-300),V3(300,-0.02,-300),V3(300,-0.02,-46),V3(-300,-0.02,-46),V3(0,1,0),RGB(150,150,140));
    R.quadP(V3(-300,-0.02,-46),V3(-76,-0.02,-46),V3(-76,-0.02,140),V3(-300,-0.02,140),V3(0,1,0),RGB(152,150,138));
    R.quadP(V3( 76,-0.02,-46),V3(300,-0.02,-46),V3(300,-0.02,140),V3(76,-0.02,140),V3(0,1,0),RGB(152,150,138));
}
static void drawGulls(Renderer&R){
    for(int i=0;i<4;i++){
        double a=gTime*(0.13+i*0.017)+i*2.4, cx=20-15.0*i, r=18+6.0*i;
        V3 C(cx+std::cos(a)*r, 11+2.6*std::sin(gTime*0.5+i*1.3)+i*1.5, 42+std::sin(a)*r*0.5);
        double yaw=a+PI/2; V3 F=dirVec(yaw); V3 side=V3(0,1,0).cross(F);
        addBoxWH(R,C,0.09,0.07,0.30,RGB(238,240,242));
        double flap=std::sin(gTime*6.0+i*2.0)*0.55;
        for(int s=-1;s<=1;s+=2){
            V3 w=C+side*(s*0.85)+V3(0,flap*0.42,0);
            addSegBox(R,C,w,0.11,0.03,RGB(238,240,242));
        }
    }
}
// --- full world pass ---------------------------------------------------------------------
static int horizonY(const Renderer&R){
    V3 d=R.cam.fwd.x!=0||R.cam.fwd.z!=0? V3(R.cam.fwd.x,0,R.cam.fwd.z).norm() : V3(0,0,-1);
    double vy=d.dot(R.cam.up), vz=d.dot(R.cam.fwd);
    if(vz<0.06) return R.h+9999;
    int y=int(R.h*0.5 - vy*R.cam.f/vz);
    return clampd(y,-99999,R.h+99999);
}
static void drawSun(Renderer&R){
    V3 d=V3(-0.35,0.10,-1.0).norm();
    double vy=d.dot(R.cam.up), vz=d.dot(R.cam.fwd);
    if(vz<0.12) return;
    double sx=R.w*0.5+d.dot(R.cam.right)*R.cam.f/vz, sy=R.h*0.5-vy*R.cam.f/vz;
    for(int dy=-64;dy<=64;dy++){                      // round sun with a soft halo
        double yy=dy/64.0;
        double rr=64*std::sqrt(std::max(0.0,1.0-yy*yy));
        if(rr<1) continue;
        double band=std::abs(dy)/64.0;
        uint32_t c = band<0.42? RGB(255,240,196) : band<0.62? mixC(RGB(255,236,178),RGB(255,214,150),(band-0.42)/0.2)
                         : mixC(RGB(255,208,140),RGB(250,226,170),(band-0.62)/0.38);
        R.rectFill(int(sx-rr),int(sy+dy),int(sx+rr),int(sy+dy),c);
    }
}
static void drawWorld(Renderer&R,int state){
    R.beginFrame(RGB(52,94,168),RGB(150,190,222),RGB(250,226,170),horizonY(R));
    drawSun(R);
    drawOcean(R);
    drawSandBeach(R);
    drawParkGround(R);
    drawStairs(R);
    drawBoardwalk(R);
    drawRailsScene(R);
    drawScenery(R);
    drawGulls(R);
    for(const NPC&n:gNPCs)
        drawPerson(R,n.pos,n.yaw,n.scale,n.shirt,n.pants,n.skin,n.mode,n.phase,n.panic);
    if(state!=0) drawSkater(R);
    R.flush();
}

// =====================================================================================
// SYSTEM: HUD / SCREENS
// Score, combo meter + chain timer, speed (MPH), trick feedback popups, ollie charge
// bar, live air-trick readout and a toggleable control table. Start screen and
// game-over screen are drawn as opaque panels over the still-animating park.
// =====================================================================================
static void drawPanel(Renderer&R,int x0,int y0,int x1,int y1,uint32_t c){ R.rectFill(x0,y0,x1,y1,c); }
static void drawHUD(Renderer&R,bool hints){
    char b[96];
    uint32_t ink=RGB(245,245,235), dim=RGB(196,200,192);
    R.text(14,10,1,dim,"SCORE");
    std::snprintf(b,sizeof b,"%06d",int(gP.score)); R.text(14,20,3,ink,b);
    std::snprintf(b,sizeof b,"BEST %06d",int(gBest)); R.text(14,52,1,dim,b);
    int tl=std::max(0,(int)gP.session);
    std::snprintf(b,sizeof b,"%d:%02d",tl/60,tl%60);
    uint32_t tcol=(tl<=20&&int(gTime*3)%2==0)?RGB(255,110,90):ink;
    int tw=R.textW(b,3); R.text(R.w-tw-14,10,3,tcol,b); R.text(R.w-R.textW("TIME",1)-14,4,1,dim,"TIME");
    if(gP.combo>0){                                          // combo chain
        std::snprintf(b,sizeof b,"COMBO X%d",gP.combo);
        int cw=R.textC(R.w/2,8,2,RGB(255,214,110),b); (void)cw;
        int bw=int(140*clampd(gP.comboT/COMBO_WINDOW,0,1));
        R.rectFill(R.w/2-70,26,R.w/2+70,32,RGB(30,34,44));
        R.rectFill(R.w/2-70,26,R.w/2-70+bw,32,RGB(120,230,150));
    }
    if(gP.st==2){                                            // live grind readout
        std::snprintf(b,sizeof b,"GRINDING  %s  %.0fM",gRails[gP.railIdx].name,gP.grindM);
        R.textC(R.w/2,40,2,RGB(150,235,255),b);
    }
    if(gP.st==1){                                            // armed air tricks
        int halves=int(std::llround(std::fabs(gP.spinTarget)/PI));
        std::string s; if(gP.wasFakie) s+="FAKIE ";
        if(halves) { char bb[16]; std::snprintf(bb,sizeof bb,"%d ",halves*180); s+=bb; }
        if(gP.flipType) s+=flipName(gP.flipType);
        if(gP.grab) s+= s.empty()?"MELON":" MELON";
        if(!s.empty()) R.textC(R.w/2,gP.combo>0?58:40,2,RGB(255,255,240),s.c_str());
    }
    double mph=std::hypot(gP.vel.x,gP.vel.z)*2.23694;
    std::snprintf(b,sizeof b,"%2.0f MPH",mph);
    R.text(14,R.h-26,2,RGB(255,236,150),b);
    int sw=int(clampd(mph/33.0,0,1)*90);
    R.rectFill(14,R.h-32,104,R.h-29,RGB(30,34,44)); R.rectFill(14,R.h-32,14+sw,R.h-29,RGB(255,236,150));
    if(gP.charging){                                         // ollie charge
        int cw2=int(110*gP.charge);
        R.rectFill(R.w/2-55,R.h-30,R.w/2+55,R.h-22,RGB(30,34,44));
        R.rectFill(R.w/2-55,R.h-30,R.w/2-55+cw2,R.h-22,gP.charge>0.85?RGB(255,120,90):RGB(255,214,110));
        R.textC(R.w/2,R.h-44,1,RGB(255,236,150),"OLLIE");
    }
    int py=86;                                               // trick feedback popups
    for(const Popup&pp:gPops){
        if(pp.age>1.65) continue;
        uint32_t c = pp.age<1.15? pp.col : mixC(pp.col,RGB(120,120,120),(pp.age-1.15)/0.5);
        R.textC(R.w/2,py,pp.sc,c,pp.s.c_str()); py+=26;
    }
    if(hints){
        static const char* L[7]={
            "W/UP PUSH    S/DOWN BRAKE","A/D TURN    SPACE OLLIE",
            "IN AIR:  A KICKFLIP   S HEELFLIP","         D SHOVE-IT   Q/E SPIN",
            "         W HOLD MELON GRAB","SHIFT BAIL     R RESTART SESSION"};
        int bx=R.w-236, by=R.h-92;
        drawPanel(R,bx-8,by-8,R.w-4,R.h-4,RGB(24,30,40));
        for(int i=0;i<6;i++) R.text(bx,by+i*13,1,(i<2)?RGB(255,236,150):RGB(214,220,226),L[i]);
    }
}
static void drawMenu(Renderer&R){
    drawPanel(R,0,0,R.w,118,RGB(28,36,54)); drawPanel(R,0,R.h-150,R.w,R.h,RGB(28,36,54));
    R.textC(R.w/2,26,5,RGB(255,214,110),"BOARDWALK CRUISER '98");
    R.textC(R.w/2,74,2,RGB(180,225,235),"VENICE BEACH SKATEPARK  -  GOLDEN HOUR  -  NO RESIN, NO RULES");
    static const char* L[7]={
        "W/UP PUSH      S/DOWN BRAKE        A/D TURN","HOLD SPACE TO CHARGE, RELEASE TO OLLIE  (Q/E SPIN 180S)",
        "IN AIR:  A KICKFLIP   S HEELFLIP   D SHOVE-IT","         Q/E SPIN    W HOLD MELON GRAB",
        "LAND ON A RAIL TO GRIND - RIDE OFF THE END TO SCORE","SHIFT BAILS YOU OUT    R RESTARTS THE SESSION"};
    for(int i=0;i<6;i++) R.textC(R.w/2,R.h-138+i*15,1,RGB(214,220,226),L[i]);
    if(int(gTime*2)%2==0) R.textC(R.w/2,R.h-40,3,RGB(255,255,240),"PRESS ENTER TO SKATE");
    R.textC(R.w/2,124,1,RGB(255,220,150),"CHAIN TRICKS AND GRINDS FOR COMBO MULTIPLIERS - SLAM IT AND THE CHAIN DIES");
}
static void drawGameOver(Renderer&R){
    drawPanel(R,R.w/2-260,R.h/2-130,R.w/2+260,R.h/2+130,RGB(28,36,54));
    drawPanel(R,R.w/2-260,R.h/2-130,R.w/2+260,R.h/2-126,RGB(255,214,110));
    R.textC(R.w/2,R.h/2-112,3,RGB(255,214,110),"SESSION OVER");
    char b[64]; std::snprintf(b,sizeof b,"SCORE  %06d",int(gP.score));
    R.textC(R.w/2,R.h/2-60,2,RGB(245,245,235),b);
    std::snprintf(b,sizeof b,"BEST  %06d",int(gBest));
    R.textC(R.w/2,R.h/2-34,2,RGB(180,225,235),b);
    if(gP.score>=gBest&&gP.score>0) R.textC(R.w/2,R.h/2-4,2,RGB(150,235,150),"NEW PARK RECORD!");
    if(int(gTime*2)%2==0) R.textC(R.w/2,R.h/2+52,2,RGB(255,255,240),"ENTER SKATES AGAIN    ESC QUITS");
}

// =====================================================================================
// HEADLESS SELF-TEST  (--selftest)
// Drives the exact physics/trick/scoring functions the interactive build uses and
// asserts: push acceleration, ollie, spin+flip+grab combo scoring, rail auto-grind and
// disembark scoring, bail recovery, and the bail-on-incomplete-spin fail state.
// =====================================================================================
static void simTicks(int n,Input in){ for(int i=0;i<n;i++){ stepPlayer(1.0/120.0,in); stepWorld(1.0/120.0,1);} }
static int runSelfTest(){
    int fails=0;
    auto ck=[&](const char*name,bool ok){ std::printf("%-46s %s\n",name,ok?"PASS":"FAIL"); if(!ok)fails++; };
    std::srand(7); gOver=false; resetRun(); gP.session=999;
    // 1: push accelerates
    Input in{}; in.accel=true; double x0=gP.pos.x; simTicks(480,in);
    double sp=std::hypot(gP.vel.x,gP.vel.z);
    ck("push: reaches speed and moves",sp>4.0&&std::fabs(gP.pos.x-x0)>3.0);
    // 2: ollie + 360 + kickflip + melon, clean landing scores
    in.accel=false;
    auto place=[&](double x,double z){ gP.pos=V3(x,groundH(x,z),z); gP.vel=V3(0,0,0);
        gP.st=0; gP.gvy=0; gP.charging=false; gP.charge=0; gP.bailT=0; gP.railCd=0; };
    place(-30,10);
    in.space=true; simTicks(80,in); in.space=false; doOllie();
    ck("ollie: leaves the ground",gP.st==1&&gP.vel.y>4.0);
    doSpin(1); doSpin(1); doFlip(1); in.grab=true; simTicks(30,in); in.grab=false;
    for(int i=0;i<800&&gP.st==1;i++) simTicks(1,in);
    ck("combo air: clean landing, st=ride",gP.st==0);
    ck("combo air: score + chain awarded",gP.combo>=1&&gP.score>=200);
    // 3: auto-grind the boardwalk rail, ride off the end
    double sBefore=gP.score; gP.comboT=COMBO_WINDOW;
    gP.pos=V3(-30,2.2,35.0); gP.st=1; gP.vel=V3(10,-0.3,0); resetAirTricks(); gP.spinTarget=gP.spinCur=0;
    simTicks(24,in); ck("rail: snaps into grind",gP.st==2&&gP.grindM>0.5);
    double gx0=gP.pos.x; simTicks(90,in); ck("rail: slides along it",gP.pos.x>gx0+3.0);
    gP.railT=0.965; for(int i=0;i<400&&gP.st!=0;i++) simTicks(1,in);
    ck("rail: lands after the end",gP.st==0);
    ck("rail: grind scored into combo",gP.score>sBefore+300&&gP.combo>=1);
    // 4: bail recovers
    place(-25,12);
    in.space=true; simTicks(40,in); in.space=false; doOllie(); simTicks(20,in);
    ck("bail test prep: airborne again",gP.st==1); doBail("SELFTEST");
    ck("bail: state is tumbling",gP.st==3);
    for(int i=0;i<300&&gP.st==3;i++) simTicks(1,in);
    ck("bail: gets back up riding",gP.st==0);
    // 5: unfinished spin = fail state
    gP.combo=2; gP.comboT=COMBO_WINDOW;
    gP.pos=V3(0,1.3,10); gP.st=1; gP.vel=V3(3,-2.5,0); resetAirTricks(); gP.spinTarget=2*PI; gP.spinCur=0;
    for(int i=0;i<400&&gP.st==1;i++) simTicks(1,in);
    ck("incomplete spin: bails (fail state)",gP.st==3&&gP.combo==0);
    // 7: steering sense - D turns the rider toward screen-right (+x when facing -z)
    gP.pos=V3(-30,0,15); gP.vel=V3(0,0,-6); gP.heading=PI; gP.st=0; gP.railCd=0;
    { Input s2; s2.right=true; s2.accel=false; simTicks(30,s2); }
    ck("steer: D key curves velocity toward +x", gP.vel.x>0.3);
    gP.pos=V3(-30,0,15); gP.vel=V3(0,0,-6); gP.heading=PI; gP.st=0;
    { Input s3; s3.left=true; simTicks(30,s3); }
    ck("steer: A key curves velocity toward -x", gP.vel.x<-0.3);
    std::printf("\nselftest score reached: %d\n",int(gP.score));
    std::printf("%s (%d failure(s))\n",fails?"SELFTEST FAILED":"SELFTEST OK",fails);
    return fails?1:0;
}
// =====================================================================================
// MAIN: SDL2 window, input edges, fixed 120 Hz physics, software frame per vsync
// =====================================================================================
int main(int argc,char**argv){
    bool autostart=false,hints=true,selftest=false;
    int quitAfter=-1,shotAt=-1; std::string shotFile;
    for(int i=1;i<argc;i++){
        std::string a=argv[i];
        if(a=="--selftest") selftest=true;
        else if(a=="--autostart") autostart=true;
        else if(a=="--quit-after"&&i+1<argc) quitAfter=std::atoi(argv[++i]);
        else if(a=="--shot"&&i+2<argc){ shotAt=std::atoi(argv[++i]); shotFile=argv[++i]; }
        else { std::printf("usage: %s [--autostart] [--selftest] [--quit-after N] [--shot N out.bmp]\n",argv[0]); return 0; }
    }
    if(selftest) return runSelfTest();
    if(SDL_Init(SDL_INIT_VIDEO)!=0){ std::fprintf(stderr,"SDL_Init: %s\n",SDL_GetError()); return 1; }
    SDL_Window*win=SDL_CreateWindow("BOARDWALK CRUISER '98",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,1280,720,0);
    SDL_Renderer*ren=win?SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED):NULL;
    if(!win||!ren){ std::fprintf(stderr,"window/renderer: %s\n",SDL_GetError()); return 1; }
    int W=1280,H=720; SDL_GetRendererOutputSize(ren,&W,&H);
    R.resize(W,H);
    SDL_Texture*tex=SDL_CreateTexture(ren,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,W,H);
    std::srand(unsigned(SDL_GetTicks()));
    int state=autostart?1:0; resetRun(); gCamSnap=true;
    const Uint8*kd=SDL_GetKeyboardState(NULL);
    bool prevSpace=false, prevEnter=false, prevR=false, prevH=false, prevEsc=false,
            prevLeft=false, prevRight=false, prevBrake=false, prevQ=false, prevE=false;
    Uint32 last=SDL_GetTicks(); double accu=0; int frame=0; bool quit=false;
    const double STEP=1.0/120.0;
    auto K=[&](SDL_Scancode c){ return kd[c]!=0; };
    while(!quit){
        SDL_Event ev; while(SDL_PollEvent(&ev)){ if(ev.type==SDL_QUIT) quit=true; }
        Uint32 now=SDL_GetTicks(); double dt=std::min(0.1,double(now-last)/1000.0); last=now; accu+=dt;
        bool enter=K(SDL_SCANCODE_RETURN)||K(SDL_SCANCODE_KP_ENTER);
        if(enter&&!prevEnter&&(state==0||state==2)){ resetRun(); gP.session=150; gOver=false; state=1; gCamSnap=true; }
        if(K(SDL_SCANCODE_R)&&!prevR&&state==1){ resetRun(); gP.session=150; gOver=false; gCamSnap=true; }
        if(K(SDL_SCANCODE_H)&&!prevH) hints=!hints;
        if(K(SDL_SCANCODE_ESCAPE)&&!prevEsc) quit=true;
        Input in{};
        if(state==1){
            in.accel=K(SDL_SCANCODE_W)||K(SDL_SCANCODE_UP);
            in.brake=K(SDL_SCANCODE_S)||K(SDL_SCANCODE_DOWN);
            in.left =K(SDL_SCANCODE_A)||K(SDL_SCANCODE_LEFT);
            in.right=K(SDL_SCANCODE_D)||K(SDL_SCANCODE_RIGHT);
            in.space=K(SDL_SCANCODE_SPACE);
            in.grab=(in.accel)&&gP.st!=0;
            in.bail=K(SDL_SCANCODE_LSHIFT)||K(SDL_SCANCODE_RSHIFT);
            if(gP.st==1){
                if(in.left&&!prevLeft) doFlip(1);
                if(in.right&&!prevRight) doFlip(3);
                if(in.brake&&!prevBrake) doFlip(2);
                if(K(SDL_SCANCODE_Q)&&!prevQ) doSpin(-1);
                if(K(SDL_SCANCODE_E)&&!prevE) doSpin(1);
            }
            if(prevSpace&&!in.space) doOllie();
            prevEnter=enter; prevR=K(SDL_SCANCODE_R); prevH=K(SDL_SCANCODE_H); prevEsc=K(SDL_SCANCODE_ESCAPE);
            prevLeft=in.left; prevRight=in.right; prevBrake=in.brake;
            prevQ=K(SDL_SCANCODE_Q); prevE=K(SDL_SCANCODE_E); prevSpace=in.space;
            while(accu>=STEP){ stepPlayer(STEP,in); stepWorld(STEP,1); accu-=STEP; }
            if(gOver){ gBest=std::max(gBest,gP.score); state=2; gCamSnap=true; }
        } else {
            while(accu>=STEP){ stepWorld(STEP,state); accu-=STEP; }
        }
        updateCam(std::max(dt,1e-4),state);
        drawWorld(R,state);
        if(state==0) drawMenu(R); else if(state==1) drawHUD(R,hints); else drawGameOver(R);
        SDL_UpdateTexture(tex,NULL,R.fb.data(),W*4);
        SDL_RenderCopy(ren,tex,NULL,NULL); SDL_RenderPresent(ren);
        frame++;
        if(shotAt>=0&&frame==shotAt){
            SDL_Surface*s=SDL_CreateRGBSurfaceFrom(R.fb.data(),W,H,32,W*4,0,0,0,0);
            SDL_Surface*bmp=SDL_ConvertSurfaceFormat(s,SDL_PIXELFORMAT_ARGB8888,0);
            if(SDL_SaveBMP(bmp,shotFile.c_str())==0) std::printf("wrote %s\n",shotFile.c_str());
            SDL_FreeSurface(bmp); SDL_FreeSurface(s);
        }
        if(quitAfter>=0&&frame>=quitAfter) quit=true;
        SDL_Delay(1);
    }
    return 0;
}

// =====================================================================================
// KNOWN LIMITATIONS AND WHAT I WOULD IMPROVE NEXT
// -------------------------------------------------------------------------------------
// * Painter's-algorithm software rasterizer: intersecting quads (deep in a bowl, right
//   against a rail) can pop in front of each other because sorting is per-quad, not per
//   pixel. Next: a z-buffer, or keep the stylized look and split the worst offenders.
// * groundH() is analytic by hand - ramps, stairs and the deck are tuned constants, so
//   surfaces cannot be edited at runtime and normals are finite-difference. A signed
//   distance field or height-map editor would make new parks trivial.
// * The skater is boxes with a scripted pose; there is no IK, so the melon grab hand
//   only approximates the rail edge and feet can drift a few cm during flips.
// * Collision is point-vs-heightfield: the board has no extent, so clipping a lip with
//   the nose or wheel-strike bugs are impossible (also forgiving). Real board collision
//   would give kickouts, nose-bonks and bailing-on-slams for free.
// * Tricks are single-flip-per-air (a kickflip into a 360 is fine, a 360-flip-360 out
//   or double flips are not) and there are no manual/transfer mechanics yet.
// * NPCs walk, dodge and sit but never skate; adding AI skaters on the bowls is the
//   single biggest "make it feel alive" upgrade left.
// * Audio is absent (SDL2 can open the audio device - a procedural wheel-rumble, kick
//   pop and landing thud via SDL_PushAudio would fit the no-assets rule).
// * No save files or local leaderboard (gBest is in RAM only), no gamepad, and the
//   camera occasionally clips through the west deck when grinding the stairs rail.
// =====================================================================================
