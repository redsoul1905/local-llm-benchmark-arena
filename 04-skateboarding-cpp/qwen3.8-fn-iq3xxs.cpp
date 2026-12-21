// ============================================================================
//  BOARDWALK '98 — a late-90s California boardwalk skatepark in one C++ file
// ============================================================================
//
//  Build (X11 is present on virtually every Linux desktop install):
//      g++ -O2 -std=c++17 -o skateboarding skateboarding.cpp -lX11
//      ./skateboarding
//
//  No images, no fonts, no data files, no libs beyond libX11: the game ships a
//  tiny built-in 5x7 bitmap font and a hand-rolled software 3D pipeline
//  (perspective projection, near-plane clipping, painter-sorted flat-shaded
//  polygons) that renders into an XImage.
//
//  Headless smoke-test modes (for CI / this benchmark):
//      ./skateboarding --script demo.txt --dump f.ppm --quit-after 12
//
//  ----------------------------------------------------------------------------
//  CONTROLS
//      W / Up        push & accelerate        S / Down   brake
//      A D / Left    steer                    Shift      hold = grab in air
//      SPACE         ollie                    F          kickflip (in air)
//      G            heelflip                  Q E        spin 180 deg each press
//      R            restart run               P          pause
//      ESC          quit                      F12        dump screenshot.ppm
//
//  Landing a grind or a trick on any rail earns combo points; land a trick
//  half-turned and you eat it. Score survives bails, combos do not.
// ============================================================================

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>

#undef None        // X11 poisons this name; std needs it back

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#ifdef __GNUC__
#define UNUSED __attribute__((unused))
#else
#define UNUSED
#endif

// ----------------------------------------------------------------------------
// Tunables
// ----------------------------------------------------------------------------
static const double PI = 3.14159265358979323846;
static const int    DEF_W = 960, DEF_H = 600;
static const double WORLD_HALF = 40.0;     // playable x +-40
static const double DT = 1.0 / 120.0;      // physics substep

// movement
static const double MAX_SPEED   = 13.5;    // m/s (~30 mph)
static const double ACCEL       = 7.0;     // push acceleration
static const double BRAKE       = 9.0;
static const double FRICTION    = 1.35;    // rolling friction, no input
static const double GRAV        = 12.0;    // arcade gravity
static const double OLLIE_VY    = 6.2;     // ollie takeoff
static const double FLIP_SPEED  = 660.0;   // deg/s board flip
static const double SPIN_SPEED  = 430.0;   // deg/s body spin
static const double FLIP_TOL    = 32.0;    // deg — must be inside tolerance on landing
static const double SPIN_TOL    = 48.0;
static const double GRIND_TOL_H = 0.80;    // m — horizontal catch radius around rail
static const double GRIND_TOL_V = 0.30;    // m above rail top to snap

// ----------------------------------------------------------------------------
// Small maths
// ----------------------------------------------------------------------------
struct V3 { double x, y, z; };
static inline V3 v3(double x, double y, double z) { return {x, y, z}; }
static inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
static inline double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline double len(V3 a) { return std::sqrt(dot(a, a)); }
static inline double clampd(double v, double a, double b) { return v < a ? a : (v > b ? b : v); }
static inline double mixd(double a, double b, double t) { return a + (b - a) * t; }
static double wrapPi(double a) {
    while (a > PI) a -= 2 * PI;
    while (a < -PI) a += 2 * PI;
    return a;
}
static inline double rnd(double a, double b) { return a + (b - a) * (double)rand() / (double)RAND_MAX; }

// ----------------------------------------------------------------------------
// Built-in 5x7 bitmap font (uppercase; no external font assets)
// ----------------------------------------------------------------------------
static const char* FONT_KEYS = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.!?'+-:%/";
static const uint8_t FONT5[46][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x7E,0x11,0x11,0x11,0x7E}, // A
    {0x7F,0x49,0x49,0x49,0x36}, // B
    {0x3E,0x41,0x41,0x41,0x22}, // C
    {0x7F,0x41,0x41,0x22,0x1C}, // D
    {0x7F,0x09,0x09,0x09,0x41}, // E
    {0x7F,0x09,0x09,0x09,0x01}, // F
    {0x3E,0x41,0x41,0x51,0x32}, // G
    {0x7F,0x08,0x08,0x08,0x7F}, // H
    {0x00,0x41,0x7F,0x41,0x00}, // I
    {0x20,0x40,0x41,0x3F,0x01}, // J
    {0x7F,0x08,0x14,0x22,0x41}, // K
    {0x7F,0x40,0x40,0x40,0x40}, // L
    {0x7F,0x02,0x0C,0x02,0x7F}, // M
    {0x7F,0x04,0x08,0x10,0x7F}, // N
    {0x3E,0x41,0x41,0x41,0x3E}, // O
    {0x7F,0x09,0x09,0x09,0x06}, // P
    {0x3E,0x41,0x51,0x21,0x5E}, // Q
    {0x7F,0x09,0x19,0x29,0x46}, // R
    {0x46,0x49,0x49,0x49,0x31}, // S
    {0x01,0x01,0x7F,0x01,0x01}, // T
    {0x3F,0x40,0x40,0x40,0x3F}, // U
    {0x1F,0x20,0x40,0x20,0x1F}, // V
    {0x7F,0x20,0x18,0x20,0x7F}, // W
    {0x63,0x14,0x08,0x14,0x63}, // X
    {0x07,0x08,0x70,0x08,0x07}, // Y
    {0x61,0x51,0x49,0x45,0x43}, // Z
    {0x3E,0x51,0x49,0x45,0x3E}, // 0
    {0x00,0x42,0x7F,0x40,0x00}, // 1
    {0x42,0x61,0x51,0x49,0x46}, // 2
    {0x21,0x41,0x45,0x4B,0x31}, // 3
    {0x18,0x14,0x12,0x7F,0x10}, // 4
    {0x27,0x45,0x45,0x45,0x39}, // 5
    {0x3C,0x4A,0x49,0x49,0x30}, // 6
    {0x01,0x71,0x09,0x05,0x03}, // 7
    {0x36,0x49,0x49,0x49,0x36}, // 8
    {0x06,0x49,0x49,0x29,0x1E}, // 9
    {0x00,0x60,0x60,0x00,0x00}, // .
    {0x00,0x00,0x5F,0x00,0x00}, // !
    {0x02,0x41,0x11,0x09,0x07}, // ?
    {0x00,0x00,0x07,0x00,0x00}, // '
    {0x08,0x1C,0x08,0x1C,0x08}, // +
    {0x08,0x08,0x08,0x08,0x08}, // -
    {0x00,0x00,0x24,0x00,0x00}, // :
    {0x21,0x12,0x0C,0x06,0x21}, // %
    {0x40,0x20,0x10,0x08,0x04}, // /
};
static const uint8_t* fontChar(char c) {
    char u = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
    const char* p = strchr(FONT_KEYS, u);
    if (p) return &FONT5[p - FONT_KEYS][0];
    return &FONT5[0][0];
}

// ----------------------------------------------------------------------------
// Renderer: CPU framebuffer, scanline polygon fill, lines, text, PPM dump
// ----------------------------------------------------------------------------
struct Raster {
    int w = DEF_W, h = DEF_H;
    std::vector<uint32_t> fb;
    void resize(int W, int H) { w = W; h = H; fb.assign((size_t)W * H, 0x222233); }
    inline void px(int x, int y, uint32_t c) {
        if ((unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h) fb[(size_t)y * w + x] = c;
    }
    void rect(int x0, int y0, int x1, int y1, uint32_t c) {
        for (int y = std::max(0, y0); y <= std::min(h - 1, y1); y++)
            for (int x = std::max(0, x0); x <= std::min(w - 1, x1); x++) px(x, y, c);
    }
    void hline_blend(int y, int x0, int x1, uint32_t c, double a) {
        if (y < 0 || y >= h) return;
        uint32_t* row = &fb[(size_t)y * w];
        for (int x = std::max(0, x0); x <= std::min(w - 1, x1); x++) {
            uint32_t d = row[x];
            uint32_t r = (uint32_t)((( c >> 16) & 255) * a + ((d >> 16) & 255) * (1 - a));
            uint32_t g = (uint32_t)(((c >> 8) & 255) * a + ((d >> 8) & 255) * (1 - a));
            uint32_t b = (uint32_t)((      c & 255) * a + (       d & 255) * (1 - a));
            row[x] = (r << 16) | (g << 8) | b;
        }
    }
    // even-odd scanline fill of an arbitrary (usually convex) screen polygon
    void fillPoly(const std::vector<std::pair<double, double>>& pts, uint32_t col) {
        double ymin = 1e30, ymax = -1e30;
        for (auto& p : pts) { if (p.second < ymin) ymin = p.second; if (p.second > ymax) ymax = p.second; }
        int y0 = std::max(0, (int)std::floor(ymin)), y1 = std::min(h - 1, (int)std::ceil(ymax));
        int n = (int)pts.size();
        int xs[32];
        for (int y = y0; y <= y1; y++) {
            double cy = y + 0.5;
            int cnt = 0;
            for (int i = 0; i < n; i++) {
                auto& a = pts[i]; auto& b = pts[(i + 1) % n];
                double ya = a.second, yb = b.second;
                if ((ya <= cy && yb > cy) || (yb <= cy && ya > cy)) {
                    double t = (cy - ya) / (yb - ya);
                    double xi = a.first + (b.first - a.first) * t;
                    int q = (int)std::floor(xi);
                    if (q < -6000) q = -6000;
                    if (q > w + 6000) q = w + 6000;
                    if (cnt < 30) xs[cnt++] = q;
                }
            }
            std::sort(xs, xs + cnt);
            for (int i = 0; i + 1 < cnt; i += 2) {
                int xa = std::max(0, xs[i]), xb = std::min(w - 1, xs[i + 1]);
                uint32_t* row = &fb[(size_t)y * w];
                for (int x = xa; x <= xb; x++) row[x] = col;
            }
        }
    }
    void line(int x0, int y0, int x1, int y1, uint32_t c) {
        int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (int guard = 0; guard < 4096; guard++) {
            px(x0, y0, c);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
    void text(int x, int y, const char* s, uint32_t col, int scale = 1) {
        for (; *s; s++) {
            if (*s == ' ') { x += 4 * scale; continue; }
            const uint8_t* g = fontChar(*s);
            for (int col_i = 0; col_i < 5; col_i++) {
                uint8_t bits = g[col_i];
                for (int row = 0; row < 7; row++)          // bit0 = top row
                    if (bits & (1 << row))
                        rect(x + col_i * scale, y + row * scale,
                             x + col_i * scale + scale - 1, y + row * scale + scale - 1, col);
            }
            x += 6 * scale;
        }
    }
    int textW(const char* s, int scale) { int n = 0; for (const char* p = s; *p; p++) n += (*p == ' ' ? 4 : 6) * scale; return n; }
    void textCenter(int cx, int y, const char* s, uint32_t col, int scale = 1) {
        text(cx - textW(s, scale) / 2, y, s, col, scale);
    }
    void disk(int cx, int cy, int r, uint32_t c) {
        for (int y = -r; y <= r; y++) {
            int hw = (int)std::sqrt((double)(r * r - y * y) + 0.5);
            rect(cx - hw, cy + y, cx + hw, cy + y, c);
        }
    }
    bool dumpPPM(const char* path) {
        FILE* f = fopen(path, "wb");
        if (!f) return false;
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (size_t i = 0; i < fb.size(); i++) {
            unsigned char b[3] = {(unsigned char)((fb[i] >> 16) & 255),
                                  (unsigned char)((fb[i] >> 8) & 255),
                                  (unsigned char)(fb[i] & 255)};
            fwrite(b, 1, 3, f);
        }
        fclose(f);
        return true;
    }
};
static Raster R;

// ============================================================================
// RENDERING — world geometry & 3D pipeline
// ----------------------------------------------------------------------------
// Static park geometry is generated once into `g_world` (triangles + quads,
// each a flat color). Every frame all geometry (static + dynamic) is projected
// to screen space, clipped against the near plane and painter-sorted by depth,
// then flat-filled. Small enough world, big-enough look, zero assets.
// ============================================================================
struct Poly3 {
    V3 v[4];
    int n = 3;
    uint32_t col;
};
struct PolyS {                 // screen-space clipped polygon
    std::vector<std::pair<double, double>> p;
    double zc;
    uint32_t col;
};

static std::vector<Poly3> g_world;   // static world
static std::vector<PolyS> g_staticS;

static V3 lightDir = v3(0.35, 0.78, 0.52);
static inline uint32_t rgb(double r, double g, double b) {
    r = clampd(r, 0, 255); g = clampd(g, 0, 255); b = clampd(b, 0, 255);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}
// flat shade a face by its normal (two-sided)
static uint32_t shade(uint32_t base, V3 nrm) {
    double d = std::fabs(dot(nrm, lightDir));
    double f = 0.52 + 0.48 * d;
    uint32_t r = ((base >> 16) & 255) * f, g = ((base >> 8) & 255) * f, b = (base & 255) * f;
    return (r << 16) | (g << 8) | b;
}
static void tri(V3 a, V3 b, V3 c, uint32_t col, std::vector<Poly3>& out) {
    Poly3 p; p.v[0] = a; p.v[1] = b; p.v[2] = c; p.n = 3; p.col = col; out.push_back(p);
}
static void quad(V3 a, V3 b, V3 c, V3 d, uint32_t col, std::vector<Poly3>& out) {
    Poly3 p; p.v[0] = a; p.v[1] = b; p.v[2] = c; p.v[3] = d; p.n = 4; p.col = col; out.push_back(p);
}
// axis-aligned box helper for characters / props
static void addBox(std::vector<Poly3>& out, V3 c, V3 hs, uint32_t col, double yaw = 0) {
    V3 cs[8] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    V3 p[8];
    double cy = std::cos(yaw), sy = std::sin(yaw);
    for (int i = 0; i < 8; i++) {
        double lx = cs[i].x * hs.x, ly = cs[i].y * hs.y, lz = cs[i].z * hs.z;
        p[i] = v3(c.x + lx * cy + lz * sy, c.y + ly, c.z - lx * sy + lz * cy);
    }
    quad(p[0], p[1], p[2], p[3], shade(col, v3(0, 0, -1)), out);
    quad(p[5], p[4], p[7], p[6], shade(col, v3(0, 0, 1)), out);
    quad(p[4], p[0], p[3], p[7], shade(col, v3(-1, 0, 0)), out);
    quad(p[1], p[5], p[6], p[2], shade(col, v3(1, 0, 0)), out);
    quad(p[3], p[2], p[6], p[7], shade(col, v3(0, 1, 0)), out);
    quad(p[4], p[5], p[1], p[0], shade(col, v3(0, -1, 0)), out);
}
// limb from joint a to joint b (thin oriented box)
static void limb(std::vector<Poly3>& out, V3 a, V3 b, double r, uint32_t col) {
    V3 d = b - a; double L = len(d);
    if (L < 1e-5) L = 1e-5;
    V3 mid = v3((a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2);
    double yaw = std::atan2(-d.z, d.x);
    double pitch = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z));
    (void)pitch;  // keep limbs axis-yaw only — cheap and readable at this scale
    addBox(out, mid, v3(L / 2 + r, r, r), col, yaw);
}
// shadow blob on the ground
static void shadowBlob(std::vector<Poly3>& out, double x, double z, double y, double r, double a) {
    uint32_t c = rgb(70 * a + 0, 74 * a, 78 * a);
    quad(v3(x - r, y, z - r * 0.55), v3(x + r * 0.35, y, z - r * 0.62),
         v3(x + r * 1.15, y, z + r * 0.45), v3(x - r * 0.5, y, z + r * 0.55), c, out);
}

// ----------------------------------------------------------------------------
// WORLD — surface height field. ground() returns y of the rideable surface
// plus a surface tag so gameplay knows what we are standing on.
// ----------------------------------------------------------------------------
enum Surf { SURF_PLAZA, SURF_SAND, SURF_BOARD, SURF_DECK, SURF_BANK, SURF_WALL };
enum BankAxis { BANK_XNEG = 0, BANK_XPOS, BANK_ZPOS };   // height decreases along...
struct BankInfo { int axis; double h, slope; };           // axis 2 = none here
static BankInfo g_lastBank = {2, 0, 0};

static double ground(double x, double z, Surf* outSurf) {
    // west bowl bank: rises from x=-27 (y=0) to x=-20 (y=3)
    double best = 0; Surf surf = SURF_PLAZA;
    g_lastBank = {2, 0, 0};   // reset each query; banks below re-tag if they win
    if (x < -20 && x > -27 && z > -25 && z < 25) {
        double h = 3.0 * (1.0 - (x + 20.0) / 7.0);
        if (h > best) { best = h; surf = SURF_BANK; g_lastBank = {BANK_XNEG, 3.0, 3.0 / 7.0}; }
    }
    // funbox banks (east/west faces), height 1.5 at |x|=8 down to 0 at |x|=13
    for (int side = 0; side < 2; side++) {
        double xa = side ? 8 : -13, xb = side ? 13 : -8;
        if (x >= xa && x <= xb && z >= -7 && z <= 7) {
            double t = side ? (xb - x) / 5.0 : (x - xa) / 5.0;
            double h = 1.5 * t;
            if (h > best) { best = h; surf = SURF_BANK;
                g_lastBank = {side ? BANK_XPOS : BANK_XNEG, 1.5, 1.5 / 5.0}; }
        }
    }
    // kick ramp near the south edge (launches you when hit fast)
    if (x >= -16 && x <= -12 && z >= -14 && z <= -10) {
        double h = 1.6 * (z + 14.0) / 4.0;
        if (h > best) { best = h; surf = SURF_BANK; g_lastBank = {BANK_ZPOS, 1.6, 1.6 / 4.0}; }
    }
    // funbox deck
    if (x >= -8 && x <= 8 && z >= -7 && z <= 7) { best = std::max(best, 1.5); surf = SURF_DECK; }
    // boardwalk / beach beyond the park
    if (z > 30 && z <= 34) { best = std::max(best, 0.0); surf = SURF_SAND; }
    if (z > 34 && z < 62) { best = std::max(best, 0.0); surf = SURF_BOARD; }
    if (z >= 62) surf = SURF_WALL;
    *outSurf = surf;
    return best;
}
static double groundY(double x, double z) { Surf s; return ground(x, z, &s); }

// ----------------------------------------------------------------------------
// Static geometry builders
// ----------------------------------------------------------------------------
static void addPalm(std::vector<Poly3>& o, double x, double z) {
    double h = rnd(5.5, 7.5), lean = rnd(-0.05, 0.05);
    uint32_t trunk = 0x8A6A46;
    int seg = 5;
    for (int i = 0; i < seg; i++) {
        double t0 = (double)i / seg, t1 = (double)(i + 1) / seg;
        double y0 = t0 * h, y1 = t1 * h;
        double x0 = x + lean * t0 * t0 * h, x1 = x + lean * t1 * t1 * h;
        double w0 = 0.22 * (1 - t0 * 0.55), w1 = 0.22 * (1 - t1 * 0.55);
        quad(v3(x0 - w0, y0, z), v3(x0 + w0, y0, z), v3(x1 + w1, y1, z), v3(x1 - w1, y1, z),
             shade(trunk, v3(0, 0, 1)), o);
        quad(v3(x0, y0, z - w0), v3(x0, y0, z + w0), v3(x1, y1, z + w1), v3(x1, y1, z - w1),
             shade(0x755939, v3(1, 0, 0)), o);
    }
    double topX = x + lean * h, topY = h;
    uint32_t green = 0x2E8C3E, greenD = 0x256F32;
    for (int f = 0; f < 7; f++) {
        double ang = f * 2 * PI / 7 + rnd(-0.1, 0.1);
        double L = rnd(1.8, 2.6), droop = rnd(0.7, 1.15);
        V3 tip = v3(topX + std::cos(ang) * L, topY - droop, z + std::sin(ang) * L);
        V3 mid = v3(topX + std::cos(ang) * L * 0.55, topY + 0.22, z + std::sin(ang) * L * 0.55);
        double perp = ang + PI / 2, wdt = 0.42;
        V3 base = v3(topX + std::cos(perp) * 0.0, topY + 0.05, z);
        V3 b1 = base + v3(std::cos(perp) * wdt, 0, std::sin(perp) * wdt);
        V3 b2 = base - v3(std::cos(perp) * wdt, 0, std::sin(perp) * wdt);
        tri(b1, tip, mid, shade(f & 1 ? green : greenD, v3(0, 1, 0)), o);
        tri(b2, tip, mid, shade(f & 1 ? greenD : green, v3(0, 1, 0)), o);
    }
    addBox(o, v3(topX + 0.25, topY - 0.3, z + 0.2), v3(0.09, 0.09, 0.09), 0x6B4E2E);
}
static void addBench(std::vector<Poly3>& o, double x, double z, double yaw) {
    addBox(o, v3(x, 0.42, z), v3(0.9, 0.06, 0.26), 0xB0763B, yaw);
    addBox(o, v3(x, 0.62, z), v3(0.9, 0.16, 0.05), 0xB0763B, yaw);
    addBox(o, v3(x - 0.7 * std::cos(yaw), 0.21, z + 0.7 * std::sin(yaw)), v3(0.05, 0.21, 0.05), 0x4A4A4A);
    addBox(o, v3(x + 0.7 * std::cos(yaw), 0.21, z - 0.7 * std::sin(yaw)), v3(0.05, 0.21, 0.05), 0x4A4A4A);
}
static void addLamp(std::vector<Poly3>& o, double x, double z) {
    addBox(o, v3(x, 2.0, z), v3(0.07, 2.0, 0.07), 0x3A3F44);
    addBox(o, v3(x, 4.05, z), v3(0.34, 0.12, 0.16), 0xE8C467);
}

// Rails are the grindable set: segment in XZ with a top height.
struct Rail { V3 a, b; double h; };
static std::vector<Rail> g_rails;

static void addRailMesh(std::vector<Poly3>& o, const Rail& r) {
    V3 d = r.b - r.a; double L = len(d); d = d * (1.0 / L);
    V3 n = v3(-d.z, 0, d.x);
    double t = 0.05;
    quad(v3(r.a.x - n.x * t, r.h + 0.05, r.a.z - n.z * t), v3(r.b.x - n.x * t, r.h + 0.05, r.b.z - n.z * t),
         v3(r.b.x + n.x * t, r.h + 0.05, r.b.z + n.z * t), v3(r.a.x + n.x * t, r.h + 0.05, r.a.z + n.z * t),
         shade(0x9FA6AD, v3(0, 1, 0)), o);
    quad(v3(r.a.x - n.x * t, r.h, r.a.z - n.z * t), v3(r.b.x - n.x * t, r.h, r.b.z - n.z * t),
         v3(r.b.x - n.x * t, r.h - 0.1, r.b.z - n.z * t), v3(r.a.x - n.x * t, r.h - 0.1, r.a.z - n.z * t),
         shade(0x777D83, v3(0, 0, -1)), o);
    int posts = std::max(2, (int)(L / 1.5));
    for (int i = 0; i <= posts; i++) {
        double s = L * i / posts;
        V3 p = v3(r.a.x + d.x * s, (r.h - 0.05) / 2, r.a.z + d.z * s);
        addBox(o, p, v3(0.045, (r.h - 0.05) / 2, 0.045), 0x5A6067);
    }
}

static void buildWorld() {
    g_world.clear(); g_rails.clear();
    auto& o = g_world;

    // --- plaza (concrete, subtle tile two-tone) ---
    const int G = 6;
    for (int ix = 0; ix < G; ix++) for (int iz = 0; iz < G; iz++) {
        double x0 = -WORLD_HALF + (2 * WORLD_HALF) * ix / G, x1 = -WORLD_HALF + (2 * WORLD_HALF) * (ix + 1) / G;
        double z0 = -30 + 70.0 * iz / G, z1 = -30 + 70.0 * (iz + 1) / G;
        uint32_t c = ((ix + iz) & 1) ? 0xBFB8AC : 0xB5AEA2;
        quad(v3(x0, 0.001, z0), v3(x1, 0.001, z0), v3(x1, 0.001, z1), v3(x0, 0.001, z1),
             shade(c, v3(0, 1, 0)), o);
    }
    // --- funbox banks + deck + skirts ---
    // west bank (rises x=-13 -> x=-8) and east bank (falls x=8 -> x=13)
    quad(v3(-8, 1.5, -7), v3(-13, 0, -7), v3(-13, 0, 7), v3(-8, 1.5, 7), shade(0xB9B3A8, v3(0, 1, 0)), o);
    quad(v3(8, 1.5, -7), v3(13, 0, -7), v3(13, 0, 7), v3(8, 1.5, 7), shade(0xB9B3A8, v3(0, 1, 0)), o);
    quad(v3(13, 0, -7), v3(13, 0, 7), v3(13, 0.001, 7), v3(13, 0.001, -7), shade(0x8F8A80, v3(1, 0, 0)), o);
    // deck slab + skirts
    quad(v3(-8, 1.5, -7), v3(8, 1.5, -7), v3(8, 1.5, 7), v3(-8, 1.5, 7), shade(0xC2BBB0, v3(0, 1, 0)), o);
    for (int s = 0; s < 2; s++) {
        double zq = s ? 7 : -7;
        quad(v3(-8, 1.5, zq), v3(8, 1.5, zq), v3(8, 0, zq), v3(-8, 0, zq), shade(0x9A948A, v3(0, 0, s ? 1 : -1)), o);
    }
    quad(v3(8, 1.5, -7), v3(8, 1.5, 7), v3(8, 0, 7), v3(8, 0, -7), shade(0x8F8A80, v3(1, 0, 0)), o);
    // --- west bowl bank ---
    quad(v3(-20, 3, -25), v3(-27, 0, -25), v3(-27, 0, 25), v3(-20, 3, 25), shade(0xB9B3A8, v3(0, 1, 0)), o);
    quad(v3(-20, 3, -25), v3(-20, 3, 25), v3(-20, 0, 25), v3(-20, 0, -25), shade(0x8F8A80, v3(1, 0, 0)), o);
    // --- kick ramp ---
    quad(v3(-12, 1.6, -10), v3(-16, 0, -10), v3(-16, 0, -14), v3(-12, 1.6, -14), shade(0xB9B3A8, v3(0, 1, 0)), o);
    quad(v3(-12, 1.6, -10), v3(-12, 1.6, -14), v3(-12, 0, -14), v3(-12, 0, -10), shade(0x8F8A80, v3(1, 0, 0)), o);

    // --- rails ---
    g_rails.push_back({v3(3, 1.5, -4), v3(3, 1.5, 4), 1.5});       // deck rail
    g_rails.push_back({v3(-20, 0.5, 14), v3(-6, 0.5, 14), 0.5});   // low flat rail
    g_rails.push_back({v3(-11, 0.6, -17), v3(-5, 0.9, -20), 0.6}); // stubby angled rail
    for (auto& r : g_rails) addRailMesh(o, r);

    // --- sand strip + boardwalk planks + ocean ---
    quad(v3(-WORLD_HALF, 0.001, 30), v3(WORLD_HALF, 0.001, 30), v3(WORLD_HALF, 0.001, 34), v3(-WORLD_HALF, 0.001, 34),
         shade(0xDBC493, v3(0, 1, 0)), o);
    for (int i = 0; i < 12; i++) {
        double z0 = 34 + 28.0 * i / 12, z1 = 34 + 28.0 * (i + 1) / 12;
        uint32_t pc = (i & 1) ? 0xA5794B : 0x976D42;
        quad(v3(-WORLD_HALF, 0.002, z0), v3(WORLD_HALF, 0.002, z0), v3(WORLD_HALF, 0.002, z1), v3(-WORLD_HALF, 0.002, z1),
             shade(pc, v3(0, 1, 0)), o);
    }
    for (int i = 0; i < 6; i++) { // plank seams
        double zz = 34 + 28.0 * (i + 1) / 6;
        quad(v3(-WORLD_HALF, 0.004, zz - 0.06), v3(WORLD_HALF, 0.004, zz - 0.06), v3(WORLD_HALF, 0.004, zz + 0.06), v3(-WORLD_HALF, 0.004, zz + 0.06),
             shade(0x6E4E2E, v3(0, 1, 0)), o);
    }
    quad(v3(-WORLD_HALF, -0.05, 62), v3(WORLD_HALF, -0.05, 62), v3(WORLD_HALF, -0.05, 140), v3(-WORLD_HALF, -0.05, 140),
         0x2A6E8F, o);
    // seawall face
    quad(v3(-WORLD_HALF, 0.55, 62), v3(WORLD_HALF, 0.55, 62), v3(WORLD_HALF, -0.05, 62.6), v3(-WORLD_HALF, -0.05, 62.6),
         shade(0x8C8578, v3(0, 0.4, -1)), o);
    for (int i = 0; i < 9; i++) addBox(o, v3(-36 + 9 * i, 0.85, 61.4), v3(0.12, 0.42, 0.12), 0x7B5A38);

    // --- palms, benches, lamps ---
    double palms[][2] = {{-34, -16}, {-35, -2}, {-34, 12}, {-33, 26}, {34, -16}, {35, -2}, {34, 12}, {33, 26},
                         {-15, 36}, {10, 37}, {26, 36}, {-2, 31.5}, {-24, -24}};
    for (auto& p : palms) addPalm(o, p[0], p[1]);
    addBench(o, 22, 22, 0.3);
    addBench(o, -18, 26, -0.2);
    addBench(o, 30, 44, 1.57);
    addLamp(o, -24, 8);
    addLamp(o, 24, 8);
    addLamp(o, -10, 46);
    // painted bowl entry marker (teal stripe)
    quad(v3(-19.4, 0.003, -3), v3(-19.4, 0.003, 3), v3(-20.1, 3.02, 3), v3(-20.1, 3.02, -3), 0x3FA7B8, o);
}

// ============================================================================
// CAMERA — chase cam. Yaw trails the heading smoothly; eye sits low and behind
// so the skater stays in the lower-center of frame and tricks read clearly.
// ============================================================================
struct Cam { V3 eye, fwd, right, up; double focal; };
static Cam g_cam;

static void camBasis(double yaw, double pitch) {
    double cp = std::cos(pitch), sp = std::sin(pitch);
    g_cam.fwd = v3(cp * std::cos(yaw), sp, -cp * std::sin(yaw));
    g_cam.right = v3(std::cos(yaw + PI / 2), 0, -std::sin(yaw + PI / 2));
    g_cam.up = v3(-sp * std::cos(yaw), cp, sp * std::sin(yaw));
    g_cam.focal = (R.h / 2.0) / std::tan(0.51);   // ~58 deg vertical FOV
}
static bool projectPoint(V3 p, double& sx, double& sy, double& zc) {
    V3 d = p - g_cam.eye;
    zc = dot(d, g_cam.fwd);
    if (zc < 0.15) return false;
    double xc = dot(d, g_cam.right), yc = dot(d, g_cam.up);
    sx = R.w / 2.0 + xc * g_cam.focal / zc;
    sy = R.h / 2.0 - yc * g_cam.focal / zc;
    return true;
}
// Sutherland-Hodgman clip vs the near plane, then push to screen list
static void projectPoly(const Poly3& poly, std::vector<PolyS>& out) {
    std::pair<V3, double> in[8], tmp[8];
    int n = poly.n;
    for (int i = 0; i < n; i++) { in[i] = {poly.v[i], dot(poly.v[i] - g_cam.eye, g_cam.fwd)}; }
    int m = 0;
    const double NEAR = 0.16;
    for (int i = 0; i < n; i++) {
        auto A = in[i], B = in[(i + 1) % n];
        bool ain = A.second >= NEAR, bin = B.second >= NEAR;
        if (ain) tmp[m++] = A;
        if (ain != bin) {
            double t = (NEAR - A.second) / (B.second - A.second);
            tmp[m++] = {A.first + (B.first - A.first) * t, NEAR};
        }
    }
    if (m < 3) return;
    PolyS s; s.col = poly.col; s.zc = 0;
    s.p.reserve(m);
    for (int i = 0; i < m; i++) {
        s.zc += tmp[i].second;
        V3 d = tmp[i].first - g_cam.eye;
        double xc = dot(d, g_cam.right), yc = dot(d, g_cam.up);
        double zc = tmp[i].second;
        s.p.push_back({R.w / 2.0 + xc * g_cam.focal / zc, R.h / 2.0 - yc * g_cam.focal / zc});
    }
    s.zc /= m;
    if (s.zc > 95) return;
    out.push_back(std::move(s));
}

// ============================================================================
// AMBIENT LIFE — NPC walkers, flying gulls, drifting clouds, wave stripes
// ============================================================================
struct NPC {
    double x, z, hx, hz, sp, phase;
    uint32_t shirt, pants, skin;
    std::vector<V3> pts; int wp;
    double pauseT; bool eyeballed;
};
static std::vector<NPC> g_npcs;
struct Gull { double t, r, y, spd, ph; };
static std::vector<Gull> g_gulls;
struct Cloud { double x, y, z, s, spd; };
static std::vector<Cloud> g_clouds;

static void seedLife() {
    g_npcs.clear(); g_gulls.clear(); g_clouds.clear();
    uint32_t shirts[6] = {0xC94C35, 0x3B6FB6, 0xE8B83A, 0x7A4E9E, 0x3E9E6B, 0xD97BA0};
    uint32_t skins[3] = {0xE0AC84, 0xB4794F, 0x8A5A38};
    // boardwalk strollers
    for (int i = 0; i < 4; i++) {
        NPC n{};
        double z0 = 38 + i * 4.4;
        n.pts = {v3(rnd(-28, -20), 0, z0), v3(rnd(22, 30), 0, z0)};
        n.x = n.pts[0].x; n.z = n.pts[0].z; n.hx = 1; n.hz = 0;
        n.sp = rnd(0.9, 1.5); n.phase = rnd(0, 6);
        n.shirt = shirts[i % 6]; n.pants = 0x35424F; n.skin = skins[i % 3];
        g_npcs.push_back(n);
    }
    // park cruiser on a big loop
    NPC loop{};
    loop.pts = {v3(-30, 0, -20), v3(26, 0, -22), v3(30, 0, 18), v3(20, 0, 28), v3(-22, 0, 26), v3(-30, 0, 6)};
    loop.x = loop.pts[0].x; loop.z = loop.pts[0].z; loop.hx = 1; loop.hz = 0;
    loop.sp = 1.35; loop.phase = 2;
    loop.shirt = 0x2E5E4E; loop.pants = 0x22262B; loop.skin = skins[1];
    g_npcs.push_back(loop);
    // two statues watching the funbox
    for (int i = 0; i < 2; i++) {
        NPC s{};
        double px = 11.5 + i * 1.4, pz = -9 + i * 3.5;
        s.pts = {v3(px, 0, pz), v3(px + 0.001, 0, pz)};
        s.x = px; s.z = pz; s.hx = 0; s.hz = 1;
        s.sp = 0.18; s.phase = i * 2.5;
        s.shirt = i ? 0x889199 : 0x596169; s.pants = 0x2B2F33; s.skin = skins[(i + 2) % 3];
        g_npcs.push_back(s);
    }
    for (auto& n : g_npcs) { n.x = n.pts[0].x; n.z = n.pts[0].z; n.wp = 1; n.pauseT = 0; n.hx = 1; n.hz = 0; }
    g_gulls = {{0.5, 22, 13, 0.32, 0}, {2.1, 30, 16, -0.25, 1.7}, {4.0, 14, 11, 0.45, 3.1}};
    g_clouds = {{-18, 26, 70, 6, 0.5}, {22, 30, 82, 8, 0.35}, {55, 24, 60, 5, 0.6}, {-40, 28, 88, 7, 0.42}};
}

static void updateLife(double dt, double t, double px, double pz, float pspd) {
    for (auto& n : g_npcs) {
        if (n.pauseT > 0) { n.pauseT -= dt; continue; }
        V3 tgt = n.pts[n.wp % (int)n.pts.size()];
        double dx = tgt.x - n.x, dz = tgt.z - n.z;
        double d = std::sqrt(dx * dx + dz * dz);
        if (d < 0.35) {
            n.wp++;
            if ((rand() % 100) < 30) n.pauseT = rnd(0.4, 1.8);  // occasional stop & chat
            n.wp %= (int)n.pts.size();
            continue;
        }
        double ux = dx / d, uz = dz / d;
        // step aside if the skater is bearing down on them
        double rx = n.x - px, rz = n.z - pz;
        double rd = std::sqrt(rx * rx + rz * rz);
        if (rd < 3.0 && rd > 0.01 && pspd > 4) {
            double perp = (ux * rz - uz * rx) >= 0 ? 1 : -1;   // dodge to one side
            ux = mixd(ux, (rz / rd) * perp, 0.65);
            uz = mixd(uz, (-rx / rd) * perp, 0.65);
            double nn = std::sqrt(ux * ux + uz * uz); ux /= nn; uz /= nn;
        }
        n.hx = ux; n.hz = uz;
        n.x += ux * n.sp * dt; n.z += uz * n.sp * dt;
    }
    (void)t;
}

// ============================================================================
// PLAYER + PHYSICS — movement, ollie, tricks, grinds, bails
// ----------------------------------------------------------------------------
// heading is the travel direction; the visual yaw adds spin. Board flip is a
// roll of the deck about the travel axis. Grinds lock the skater to a rail and
// slide them along it. Landing resolves everything into score or a bail.
// ============================================================================
struct Popup { std::string msg; uint32_t col; double t; };
struct Player {
    V3 pos; double heading, speed;
    double y, vy;
    double spinYaw, spinTarget, flipRot, flipTarget, flipDir;
    double grabHeld;
    int state;                    // 0 skate, 1 air, 2 grind, 3 bail
    double airT, stateT, lockT, pushT, bankT;
    double grindDist, grindPrev; int railIdx; bool grindParallel;
    double tumbleYaw;
    double lostPts;
};
static Player P;
static std::vector<Popup> g_popups;
static double g_score = 0, g_comboPts = 0;
static int g_comboCount = 0;
static double g_time = 0, g_shake = 0;
// chase-camera state (used by resetRun + updateCamera + renderFrame)
static double g_camYaw = 0, g_camPitch = -0.24;
static V3 g_camEye = {0, 3, -12};
static bool g_camEyeReady = false;
static inline void popup(const std::string& s, uint32_t c = 0xFFFFFF, double t = 2.4) {
    g_popups.push_back({s, c, t});
    if (g_popups.size() > 6) g_popups.erase(g_popups.begin());
}

static void resetRun() {
    buildWorld(); seedLife();
    P = Player{};
    P.pos = v3(-2, 0, -16); P.heading = PI / 2 - 0.2; P.speed = 0;
    P.state = 0; P.pushT = 0; P.lockT = 0; P.grindPrev = -1;
    g_popups.clear();
    g_score = 0; g_comboPts = 0; g_comboCount = 0;
    g_camEyeReady = false;
    popup("SKATE!", 0x8FE3C0, 1.8);
}

// ---- input model -----------------------------------------------------------
enum Act { A_UP, A_DOWN, A_LEFT, A_RIGHT, A_SPACE, A_FLIP, A_HEEL, A_SPINL, A_SPINR,
           A_GRAB, A_ENTER, A_RESTART, A_PAUSE, A_QUIT, A_SHOT, A_COUNT };
static bool g_held[A_COUNT] = {0}, g_pressed[A_COUNT] = {0};
static bool actOfSym(KeySym s, Act& a) {
    switch (s) {
        case XK_w: case XK_W: case XK_Up:      a = A_UP; return true;
        case XK_s: case XK_S: case XK_Down:    a = A_DOWN; return true;
        case XK_a: case XK_A: case XK_Left:    a = A_LEFT; return true;
        case XK_d: case XK_D: case XK_Right:   a = A_RIGHT; return true;
        case XK_space:                         a = A_SPACE; return true;
        case XK_f: case XK_F:                  a = A_FLIP; return true;
        case XK_g: case XK_G:                  a = A_HEEL; return true;
        case XK_q: case XK_Q:                  a = A_SPINL; return true;
        case XK_e: case XK_E:                  a = A_SPINR; return true;
        case XK_Shift_L: case XK_Shift_R:      a = A_GRAB; return true;
        case XK_Return: case XK_KP_Enter:      a = A_ENTER; return true;
        case XK_r: case XK_R:                  a = A_RESTART; return true;
        case XK_p: case XK_P:                  a = A_PAUSE; return true;
        case XK_F12:                           a = A_SHOT; return true;
        case XK_Escape:                        a = A_QUIT; return true;
        default: return false;
    }
}

// ---- trick scoring ---------------------------------------------------------
static const int TRICK_PTS[16] = {210, 240, 120, 300, 480, 700, 920, 1150,
                                  100, 120, 50, 40, 100, 90, 10, 10};
static double g_airBest = 0;

static void awardTrick(const char* name, double pts, std::string& out) {
    double mult = 1.0 + 0.25 * g_comboCount;   // scoring: combo multiplier grows per landed trick
    double v = std::round(pts * mult);
    g_score += v; g_comboPts += v; g_comboCount++;
    if (!out.empty()) out += "+";
    char buf[64]; snprintf(buf, sizeof buf, "%s +%.0f", name, v);
    out += buf;
}
static void doBail(const char* why) {
    if (P.state == 3) return;
    P.state = 3; P.stateT = 0; P.tumbleYaw = 0;
    P.lostPts = g_comboPts;
    P.vy = 0; P.spinTarget = P.flipTarget = 0;
    g_shake = 0.35;
    g_comboPts = 0; g_comboCount = 0;
    char buf[96]; snprintf(buf, sizeof buf, "BAILED - %s", why);
    popup(buf, 0xFF6B57, 2.2);
    if (P.lostPts > 0) {
        char b2[64]; snprintf(b2, sizeof b2, "COMBO LOST -%.0f", P.lostPts);
        popup(b2, 0xFFB0A0, 2.2);
    }
}

// ---- landing evaluation ----------------------------------------------------
static void resolveLanding() {
    double flipRem = std::fabs(P.flipTarget - P.flipRot);
    double spinRem = std::fabs(P.spinTarget - P.spinYaw);
    // fail state: half-caught board or half-turned body
    if (flipRem > FLIP_TOL) { doBail("CAUGHT IT FLAT"); return; }
    if (spinRem > SPIN_TOL && std::fabs(P.spinTarget) > 40) { doBail("OVER-SPUN IT"); return; }
    // score everything that completed this jump
    std::string msg; double airPts = 0;
    if (g_airBest > 1.55) { awardTrick("AIR TIME", 100, msg); }
    int flips = (int)std::round(std::fabs(P.flipTarget) / 360.0);
    if (flips > 0)
        awardTrick(P.flipDir > 0 ? "KICKFLIP" : "HEELFLIP", flips > 1 ? 420 : 210, msg);
    int spinTurns = (int)std::round(P.spinTarget / 180.0);
    if (std::fabs(spinTurns) >= 1) {
        static const char* names[8] = {"180", "360", "540", "720", "900", "1080", "1260", "1440"};
        int idx = std::min(std::abs(spinTurns) - 1, 7);
        awardTrick(names[idx], TRICK_PTS[2 + std::min(idx, 5)], msg);
    }
    if (P.grabHeld > 0.18)
        awardTrick(P.grabHeld > 0.55 ? "NOSEGRAB" : "INDY GRAB", P.grabHeld > 0.55 ? 120 : 100, msg);
    if (P.grindDist > 0.25) {
        double gp = (P.grindParallel ? 40 : 50) + 120 * P.grindDist;
        awardTrick(P.grindParallel ? "50-50" : "BOARDSLIDE", gp, msg);
    }
    if (P.bankT > 0.25 && airPts == 0) { /* banked handled on launch */ }
    if (!msg.empty()) {
        popup(msg.c_str(), 0xFFE58A, 2.6);
    } else {
        popup("RIDE", 0xBFD8FF, 0.9);
        g_comboPts = 0; g_comboCount = 0;   // a plain landing ends the chain
    }
    (void)airPts;
    P.flipTarget = P.flipRot = P.spinTarget = P.spinYaw = 0;
    P.grabHeld = 0; P.grindDist = 0; P.bankT = 0;
    P.state = 0; P.airT = 0; P.lockT = 0.12;
}

// ---- physics step ----------------------------------------------------------
static void enterAir() {
    P.state = 1; P.airT = 0;
    P.spinTarget = P.flipTarget = P.flipRot = P.spinYaw = P.grabHeld = 0;
    P.grindDist = 0;
}
static void tryRailCatch() {
    if (P.vy > 0.1) return;
    for (int ri = 0; ri < (int)g_rails.size(); ri++) {
        Rail& r = g_rails[ri];
        V3 d = r.b - r.a; double L = len(d); d = d * (1.0 / L);
        V3 rel = v3(P.pos.x - r.a.x, 0, P.pos.z - r.a.z);
        double s = rel.x * d.x + rel.z * d.z;
        if (s < -0.2 || s > L + 0.2) continue;
        double dist = std::fabs(rel.x * d.z - rel.z * d.x);
        double dy = P.y - r.h;
        if (dist < GRIND_TOL_H && dy > -0.02 && dy < GRIND_TOL_V + 1.05 && P.y > 0.05) {
            // snap to the rail, choose boardslide vs 50-50
            double ha = std::fmod(P.heading, PI); if (ha < 0) ha += PI;
            double ra = std::fmod(std::atan2(d.z, d.x), PI); if (ra < 0) ra += PI;
            double da = std::fabs(wrapPi(ha - ra));
            P.grindParallel = std::min(da, PI - da) < 0.75;
            double railAng = std::atan2(d.z, d.x);
            double sgn0 = std::cos(P.heading) * d.x + std::sin(P.heading) * d.z;  // keep travel direction
            P.heading = railAng + (P.grindParallel ? 0 : PI / 2) + (sgn0 < 0 ? PI : 0);
            P.pos.y = r.h; P.y = r.h; P.vy = 0;
            P.state = 2; P.stateT = 0; P.railIdx = ri; P.grindDist = 0;
            P.grabHeld = 0; P.flipTarget = P.flipRot = 0; P.spinTarget = P.spinYaw = 0;
            popup(P.grindParallel ? "50-50!" : "BOARDSLIDE!", 0x9FE0FF, 1.0);
            return;
        }
    }
}
static void physicsStep(double dt) {
    P.lockT -= dt;
    double steer = (g_held[A_LEFT] ? 1 : 0) - (g_held[A_RIGHT] ? 1 : 0);

    if (P.state == 0) {
        // --- ground movement: push, brake, friction, steering ---
        if (g_held[A_UP]) { P.speed += ACCEL * dt; P.pushT += dt * (0.5 + P.speed / 8.0); }
        else if (g_held[A_DOWN]) P.speed -= BRAKE * dt;
        else P.speed -= FRICTION * dt;
        P.speed = clampd(P.speed, -2.5, MAX_SPEED);
        double sr = 0.30 + 0.70 * clampd(P.speed / 7.0, 0, 1);
        P.heading += steer * 1.85 * sr * dt * (P.speed < 0 ? -1 : 1);
        P.pos.x += P.speed * std::cos(P.heading) * dt;
        P.pos.z += P.speed * std::sin(P.heading) * dt;

        Surf s; double gh = ground(P.pos.x, P.pos.z, &s);
        double prevY = P.y;
        P.y = gh;
        if (s == SURF_BANK) P.bankT += dt; else P.bankT = 0;

        // lip launch off steep ramps when driving into the slope fast
        if (s == SURF_BANK && P.speed > 7.0 && g_lastBank.slope > 0.25) {
            double into = (g_lastBank.axis == BANK_ZPOS)
                ? std::sin(P.heading)
                : (g_lastBank.axis == BANK_XNEG ? -std::cos(P.heading) : std::cos(P.heading));
            if (into > 0.4) {
                P.vy = clampd(P.speed * g_lastBank.slope * 1.35, 0, 6.4);
                popup("AIR!", 0xA8FFD8, 0.9);
                enterAir();
            }
        }
        // step-hit fail state: slam the deck ledge (came from flat ground) at speed
        if (s == SURF_DECK && prevY < 0.9 && gh > 1.4 && P.speed > 12.0) doBail("SLAMMED THE LEDGE");
        if (s == SURF_WALL) { P.speed = 0; popup("SEAWALL", 0xBFD8FF, 0.6); }
        // obstacles
        double ox[7][2] = {{-34, -16}, {-35, -2}, {-34, 12}, {-33, 26}, {34, -16}, {35, -2}, {34, 12}};
        for (auto& p : ox) {
            if ((P.pos.x - p[0]) * (P.pos.x - p[0]) + (P.pos.z - p[1]) * (P.pos.z - p[1]) < 0.36) {
                if (P.speed > 9.0) { doBail("HUGGED A PALM TOO HARD"); }
                else { P.speed *= 0.15; }
                double nx = (P.pos.x - p[0]), nz = (P.pos.z - p[1]), nn = std::sqrt(nx * nx + nz * nz) + 1e-6;
                P.pos.x = p[0] + nx / nn * 0.85; P.pos.z = p[1] + nz / nn * 0.85;
            }
        }
        if (P.speed > 6.0 && P.state == 0)
            for (auto& n : g_npcs)
                if ((P.pos.x - n.x) * (P.pos.x - n.x) + (P.pos.z - n.z) * (P.pos.z - n.z) < 0.64) {
                    doBail("CLIPPED A PEDESTRIAN"); break;
                }
        if (g_pressed[A_SPACE] && P.lockT <= 0) { P.vy = OLLIE_VY + 0.06 * P.speed; enterAir(); }
    }
    else if (P.state == 1) {
        // --- airborne: ballistic + trick inputs ---
        P.airT += dt;
        P.vy -= GRAV * dt;
        P.y += P.vy * dt;
        P.pos.x += P.speed * std::cos(P.heading) * dt * (P.speed > 0 ? 1 : 0.35);
        P.pos.z += P.speed * std::sin(P.heading) * dt * (P.speed > 0 ? 1 : 0.35);
        P.heading += steer * 0.45 * dt;   // tiny air steering
        g_airBest = std::max(g_airBest, P.y - groundY(P.pos.x, P.pos.z));
        // trick inputs
        if (g_pressed[A_FLIP] && P.airT > 0.06 && P.flipRot >= P.flipTarget - 1) {
            P.flipTarget += 360; P.flipDir = 1;
        }
        if (g_pressed[A_HEEL] && P.airT > 0.06 && P.flipRot >= P.flipTarget - 1) {
            P.flipTarget += 360; P.flipDir = -1;
        }
        if (g_pressed[A_SPINL]) P.spinTarget -= 180;
        if (g_pressed[A_SPINR]) P.spinTarget += 180;
        if (g_held[A_GRAB] && P.flipRot >= P.flipTarget - 1) P.grabHeld += dt;
        // animate rotations toward targets
        double fs = FLIP_SPEED * dt, ss = SPIN_SPEED * dt;
        if (P.flipRot < P.flipTarget - 1e-6) P.flipRot = std::min(P.flipTarget, P.flipRot + fs);
        if (P.spinYaw < P.spinTarget - 1e-6) P.spinYaw = std::min(P.spinTarget, P.spinYaw + ss);
        if (P.spinYaw > P.spinTarget + 1e-6) P.spinYaw = std::max(P.spinTarget, P.spinYaw - ss);
        // rail catch mid-air
        Surf s; double gh = ground(P.pos.x, P.pos.z, &s);
        if (P.vy < 0) tryRailCatch();
        if (P.state == 1 && P.vy <= 0 && P.y <= gh + 1e-4) { P.y = gh; resolveLanding(); }
    }
    else if (P.state == 2) {
        // --- grind: slide along the rail, slight friction ---
        Rail& r = g_rails[P.railIdx];
        P.speed = clampd(P.speed - 1.4 * dt, 0.4, MAX_SPEED);
        double railAng = std::atan2(r.b.z - r.a.z, r.b.x - r.a.x);
        // travel direction along the rail comes from the heading set at catch time
        double dotDir = std::cos(P.heading) * std::cos(railAng) + std::sin(P.heading) * std::sin(railAng);
        double sgn = dotDir >= 0 ? 1 : -1;
        P.pos.x += std::cos(railAng) * P.speed * dt * sgn;
        P.pos.z += std::sin(railAng) * P.speed * dt * sgn;
        P.y = r.h; P.vy = 0;
        V3 rel = v3(P.pos.x - r.a.x, 0, P.pos.z - r.a.z);
        V3 d = r.b - r.a; double L = len(d);
        double s = rel.x * d.x / L + rel.z * d.z / L;
        P.grindDist += P.speed * dt;
        bool offEnd = (sgn > 0 && s > L + 0.05) || (sgn < 0 && s < -0.05);
        if (offEnd) {
            if ((P.grindParallel && P.speed > 10.5) || (!P.grindParallel && P.speed > 12.5))
                { doBail("BLEW OUT THE END OF THE RAIL"); P.pos.y = 0; P.y = 0; return; }
            enterAir(); P.vy = 1.2;
        }
        if (g_pressed[A_SPACE] && P.state == 2) { P.vy = 4.4; P.lockT = 0.15; enterAir(); }
    }
    else if (P.state == 3) {
        // --- bail: tumble, slide, get up ---
        P.stateT += dt;
        P.speed *= (1.0 - 4.0 * dt);
        P.pos.x += P.speed * std::cos(P.heading) * dt;
        P.pos.z += P.speed * std::sin(P.heading) * dt;
        P.tumbleYaw += dt * 7.0;
        P.y = groundY(P.pos.x, P.pos.z);
        if (P.stateT > 1.7 || (P.stateT > 0.4 && g_pressed[A_SPACE])) {
            P.state = 0; P.speed = 0; P.spinTarget = P.flipTarget = 0;
            P.spinYaw = P.flipRot = 0; P.lockT = 0.2;
        }
    }
    P.pos.x = clampd(P.pos.x, -WORLD_HALF + 1, WORLD_HALF - 1);
    P.pos.z = clampd(P.pos.z, -29, 61);
}

// ============================================================================
// SKATER MODEL — built every frame from pose parameters; readable silhouette:
// baggy shorts, tee, cap, wheels; the board flips independently during tricks.
// ============================================================================
static void buildSkater(std::vector<Poly3>& o) {
    if (P.state == 3) {
        // tumbled body sprawled + board slid away
        double ty = g_time * 0;
        (void)ty;
        double yaw = -P.heading + P.tumbleYaw;
        V3 c = P.pos; c.y += 0.22;
        addBox(o, c, v3(0.45, 0.14, 0.24), 0x2F5C8A, yaw);            // torso sprawled
        addBox(o, c + v3(std::cos(yaw) * 0.55, 0.08, -std::sin(yaw) * 0.55), v3(0.13, 0.12, 0.13), 0xE0AC84, yaw); // head
        limb(o, c, c + v3(std::cos(yaw + 1.2) * 0.6, -0.12, -std::sin(yaw + 1.2) * 0.6), 0.06, 0x22406A);
        limb(o, c, c + v3(std::cos(yaw - 1.2) * 0.6, -0.12, -std::sin(yaw - 1.2) * 0.6), 0.06, 0x22406A);
        double bx = P.pos.x + std::cos(P.heading + 2.4) * 2.4, bz = P.pos.z + std::sin(P.heading + 2.4) * 2.4;
        addBox(o, v3(bx, 0.03, bz), v3(0.4, 0.02, 0.10), 0x7A4A2B, P.tumbleYaw * 0.5);
        shadowBlob(o, P.pos.x, P.pos.z, P.y + 0.015, 0.7, 0.9);
        return;
    }
    double yaw = -P.heading + P.spinYaw * PI / 180.0;   // body frame (local +x = forward)
    auto toWorld = [&](V3 l) {
        double cy = std::cos(yaw), sy = std::sin(yaw);
        return P.pos + v3(l.x * cy + l.z * sy, l.y, -l.x * sy + l.z * cy);
    };
    auto lbox = [&](V3 c, V3 hs, uint32_t col) { addBox(o, toWorld(c), hs, col, yaw); };
    auto llimb = [&](V3 a, V3 b, double r, uint32_t col) { limb(o, toWorld(a), toWorld(b), r, col); };

    // pose parameters per state
    double hipY = 0.92, crouch = 0;
    double footZx = 0.16;
    double pushX = 0;
    bool pushing = (P.state == 0 && g_held[A_UP] && P.speed < MAX_SPEED - 0.6);
    if (pushing) {
        double ph = P.pushT * 6.5;
        double pushAmt = (std::sin(ph) > 0) ? std::sin(ph) : 0;
        pushX = -0.30 - 0.62 * pushAmt;
        crouch = 0.12 * pushAmt;
    }
    if (P.state == 1) { crouch = 0.17; }              // tucked in the air
    if (P.state == 2) { crouch = 0.10; }              // knees bent grinding
    hipY -= crouch;
    uint32_t skin = 0xE0AC84, tee = 0x2F5C8A, short_ = 0xD9D4C8, shoe = 0x33373B;

    V3 hipR = v3(0.02, hipY, -0.13), hipL = v3(0.02, hipY, 0.13);
    V3 footB = v3(pushX, 0.20, -0.10);     // back (pushing) foot
    V3 footF = v3(footZx, 0.20, 0.07);
    if (P.state == 1 || P.state == 2) {               // both feet on the board
        double pop = (P.state == 1 && P.airT < 0.16) ? -0.35 : 0;
        footB = v3(-0.30 + pop * 0.2, 0.20, -0.10);
    }
    // legs (hip -> knee bulge -> foot)
    for (int i = 0; i < 2; i++) {
        V3 hip = i ? hipL : hipR;
        V3 foot = i ? footF : footB;
        V3 knee = v3((hip.x + foot.x) / 2 + 0.06, (hip.y + foot.y) / 2, (hip.z + foot.z) / 2 + (i ? 0.10 : -0.10));
        llimb(hip, knee, 0.075, short_); llimb(knee, foot, 0.07, skin);
        lbox(v3(foot.x, foot.y - 0.03, foot.z), v3(0.12, 0.045, 0.06), shoe);
    }
    // torso, tee, head, cap
    lbox(v3(0.01, hipY + 0.30, 0), v3(0.14, 0.27, 0.17), tee);
    lbox(v3(0.05, hipY + 0.66, 0), v3(0.115, 0.115, 0.115), skin);
    lbox(v3(0.06, hipY + 0.77, 0), v3(0.125, 0.035, 0.125), 0xB23B2E);           // cap brim-ish
    // arms out for balance (bigger in the air / on rails)
    double spread = (P.state == 1 || P.state == 2) ? 0.55 : 0.28;
    double armY = hipY + 0.48 - (P.state == 1 ? 0.05 : 0);
    if (g_held[A_GRAB] && P.state == 1 && P.grabHeld > 0.02) {
        llimb(v3(0.01, armY, -0.17), v3(0.10, 0.30, -0.30), 0.055, skin);        // reach to board
        llimb(v3(0.01, armY, 0.17), v3(-0.25, armY + 0.25, 0.45), 0.055, skin);
    } else {
        llimb(v3(0.01, armY, -0.17), v3(-0.05, armY - 0.18, -0.17 - spread), 0.055, skin);
        llimb(v3(0.01, armY, 0.17), v3(-0.05, armY - 0.18, 0.17 + spread), 0.055, skin);
    }
    // --- board: own transform (flip roll about travel axis) ---
    double flip = P.flipRot * PI / 180.0;
    double boardY = 0.09, boardPitch = 0, boardTilt = 0;
    if (P.state == 1) {
        if (P.airT < 0.16) boardPitch = -0.30 * (1 - P.airT / 0.16);   // pop/tail-down
        if (P.grabHeld > 0.02 && P.flipTarget <= 0) { boardTilt = 0.45; boardY = 0.16; } // grab the nose up
    }
    if (P.state == 2 && !P.grindParallel) boardTilt = 0;   // board stays flat across rail
    double byaw = yaw;
    if (P.state == 2 && !P.grindParallel) byaw = yaw + PI / 2;          // boardslide: deck across
    double cby = std::cos(byaw), sby = std::sin(byaw);
    auto boardPt = [&](V3 l) {
        // roll (flip) about local x, then pitch, then yaw to world
        double y2 = l.y * std::cos(flip) - l.z * std::sin(flip);
        double z2 = l.y * std::sin(flip) + l.z * std::cos(flip);
        double x2 = l.x;
        double y3 = y2 * std::cos(boardPitch) + z2 * std::sin(boardPitch);
        double z3 = -y2 * std::sin(boardPitch) + z2 * std::cos(boardPitch);
        double zz = z3 * std::cos(boardTilt) - y3 * std::sin(boardTilt);
        double yy = z3 * std::sin(boardTilt) + y3 * std::cos(boardTilt);
        double gx = P.pos.x + x2 * cby + zz * sby;
        double gz = P.pos.z - x2 * sby + zz * cby;
        return v3(gx, P.pos.y + yy + boardY, gz);
    };
    auto bquad = [&](V3 a, V3 b, V3 c, V3 d, uint32_t col) { quad(boardPt(a), boardPt(b), boardPt(c), boardPt(d), col, o); };
    double bxH = 0.40, bwH = 0.095, bt = 0.022;
    uint32_t grip = 0x232323, deck = 0xC4622E, deckEdge = 0x9E4C20;
    bquad(v3(-bxH, bt, -bwH), v3(bxH, bt, -bwH), v3(bxH, bt, bwH), v3(-bxH, bt, bwH), grip);           // grip
    bquad(v3(-bxH, -bt, -bwH), v3(bxH, -bt, -bwH), v3(bxH, -bt, bwH), v3(-bxH, -bt, bwH), shade(deck, v3(0, -1, 0)));
    // concave-ish kicks
    bquad(v3(bxH, bt, -bwH), v3(bxH + 0.12, bt + 0.07, -bwH * 0.7), v3(bxH + 0.12, bt + 0.07, bwH * 0.7), v3(bxH, bt, bwH), grip);
    bquad(v3(-bxH, bt, -bwH), v3(-bxH - 0.12, bt + 0.07, -bwH * 0.7), v3(-bxH - 0.12, bt + 0.07, bwH * 0.7), v3(-bxH, bt, bwH), grip);
    // edges
    bquad(v3(-bxH, bt, bwH), v3(bxH, bt, bwH), v3(bxH, -bt, bwH), v3(-bxH, -bt, bwH), deckEdge);
    bquad(v3(-bxH, bt, -bwH), v3(bxH, bt, -bwH), v3(bxH, -bt, -bwH), v3(-bxH, -bt, -bwH), deckEdge);
    // trucks + wheels (white)
    for (int i = 0; i < 2; i++) {
        double wx = i ? 0.26 : -0.26;
        bquad(v3(wx - 0.05, -bt - 0.05, -0.02), v3(wx + 0.05, -bt - 0.05, -0.02),
              v3(wx + 0.05, -bt - 0.05, 0.02), v3(wx - 0.05, -bt - 0.05, 0.02), 0x555B61);
        for (int side = 0; side < 2; side++) {
            double wz = (side ? 1 : -1) * 0.10;
            // wheel as a short cube (fast) — good enough at this scale
            addBox(o, boardPt(v3(wx, -0.10, wz * 0.85)), v3(0.028, 0.05, 0.028), 0xE8E4DA);
        }
    }
    // shadow
    double hgt = clampd(P.y - groundY(P.pos.x, P.pos.z), 0, 3);
    shadowBlob(o, P.pos.x, P.pos.z, groundY(P.pos.x, P.pos.z) + 0.012, 0.42 + 0.25 * hgt, 1.0 / (1.0 + hgt));
}
static void buildNPC(std::vector<Poly3>& o, const NPC& n, double t) {
    double yaw = std::atan2(-n.hz, n.hx);
    V3 base = v3(n.x, groundY(n.x, n.z), n.z);
    auto toWorld = [&](V3 l) {
        double cy = std::cos(yaw), sy = std::sin(yaw);
        return base + v3(l.x * cy + l.z * sy, l.y, -l.x * sy + l.z * cy);
    };
    double sw = std::sin(t * 5.5 + n.phase) * 0.16;
    V3 hipR = v3(0, 0.72, -0.09), hipL = v3(0, 0.72, 0.09);
    limb(o, toWorld(hipR), toWorld(v3(sw, 0.06, -0.09)), 0.07, n.pants);
    limb(o, toWorld(hipL), toWorld(v3(-sw, 0.06, 0.09)), 0.07, n.pants);
    addBox(o, toWorld(v3(0, 1.05, 0)), v3(0.13, 0.29, 0.15), n.shirt, yaw);
    addBox(o, toWorld(v3(0, 1.44, 0)), v3(0.105, 0.105, 0.105), n.skin, yaw);
    double asw = std::sin(t * 5.5 + n.phase + PI) * 0.12;
    limb(o, toWorld(v3(0.02, 1.28, -0.16)), toWorld(v3(-asw, 1.05, -0.22)), 0.05, n.skin);
    limb(o, toWorld(v3(0.02, 1.28, 0.16)), toWorld(v3(asw, 1.05, 0.22)), 0.05, n.skin);
    shadowBlob(o, n.x, n.z, base.y + 0.012, 0.38, 1.0);
}

// ============================================================================
// FRAME RENDER
// ============================================================================
static void renderFrame(bool showPlayer, double camYaw, double camPitch, V3 eye) {
    camBasis(camYaw, camPitch);
    g_cam.eye = eye;
    // sky (sunset: hot near horizon, indigo up top)
    int horizon = R.h * 0.60;
    for (int y = 0; y < horizon && y < R.h; y++) {
        double t = (double)y / horizon;
        uint32_t c = rgb(mixd(58, 236, t * t * t * 1.4), mixd(66, 150, t * t * t * 1.6), mixd(110, 84, t));
        R.hline_blend(y, 0, R.w - 1, c, 1.0);
    }
    R.rect(0, std::max(0, std::min(horizon, R.h - 1)), R.w - 1, R.h - 1, 0x2E6E92);
    // sun low over the ocean (world point -> screen)
    {
        double sx, sy, zc;
        if (projectPoint(v3(6, 3.4, 120), sx, sy, zc)) {
            double rad = std::max(18.0, g_cam.focal * 2.4 / zc);
            R.disk((int)sx, (int)sy, (int)(rad * 1.55), 0xE98A4C);
            R.disk((int)sx, (int)sy, (int)rad, 0xFFD27A);
        }
    }
    g_staticS.clear();
    std::vector<Poly3> dyn;
    for (auto& p : g_world) projectPoly(p, g_staticS);

    // dynamic world: animated palms are baked static; clouds, gulls, waves below
    double t = g_time;
    for (auto& c : g_clouds) {
        double sx, sy, zc;
        V3 cw = v3(c.x, c.y, c.z);
        if (!projectPoint(cw, sx, sy, zc)) continue;
        double s = c.s * g_cam.focal / zc;
        uint32_t cc = rgb(250, 240, 226);
        for (int i = 0; i < 3; i++) {
            double ox = (i - 1) * 0.7 * s, oy = (i == 1 ? -0.18 : 0.05) * s, rr = (i == 1 ? 0.5 : 0.38) * s;
            R.disk((int)(sx + ox), (int)(sy + oy), (int)rr, i == 1 ? cc : 0xE6E0D6);
        }
    }
    for (auto& gu : g_gulls) {
        double a = gu.t * gu.spd * 0.35 + gu.ph;
        V3 gp = v3(std::cos(a) * gu.r, gu.y + std::sin(a * 3 + gu.ph) * 1.2, 20 + std::sin(a) * gu.r * 0.5);
        double sx, sy, zc;
        if (!projectPoint(gp, sx, sy, zc)) continue;
        double s = clampd(60.0 / zc * 3.4, 2, 26), flap = std::sin(t * 9 + gu.ph) * 0.45;
        uint32_t cc = 0xF2F0EA;
        R.line((int)(sx - s), (int)(sy - s * flap), (int)sx, (int)sy, cc);
        R.line((int)sx, (int)sy, (int)(sx + s), (int)(sy - s * flap), cc);
        R.px((int)sx, (int)sy + 1, 0x444444);
    }
    // wave stripes — thin moving quads on the ocean
    for (int i = 0; i < 9; i++) {
        double zz = 65 + i * 7.5 + std::sin(t * 0.7 + i) * 0.8;
        double off = std::sin(t * 0.5 + i * 1.7) * 8;
        Poly3 wq; wq.n = 4; wq.col = (i & 1) ? 0x69A8C4 : 0x4E8FAD;
        wq.v[0] = v3(-38 + off, -0.04, zz); wq.v[1] = v3(6 + off, -0.04, zz);
        wq.v[2] = v3(6 + off, -0.04, zz + 0.8); wq.v[3] = v3(-38 + off, -0.04, zz + 0.8);
        projectPoly(wq, g_staticS);
    }
    if (showPlayer) buildSkater(dyn);
    for (auto& n : g_npcs) buildNPC(dyn, n, t);
    for (auto& p : dyn) projectPoly(p, g_staticS);

    // painter sort
    std::stable_sort(g_staticS.begin(), g_staticS.end(), [](const PolyS& a, const PolyS& b) { return a.zc > b.zc; });
    for (auto& p : g_staticS) R.fillPoly(p.p, p.col);
}

// ============================================================================
// HUD — score / combo / speed / control reminder + trick feedback popups
// ============================================================================
static std::string fmtScore(double v) {
    long n = (long)std::round(v);
    std::string s = std::to_string(n), out;
    int c = 0;
    for (auto it = s.rbegin(); it != s.rend(); ++it) { out += *it; if (++c % 3 == 0 && it + 1 != s.rend()) out += ','; }
    std::reverse(out.begin(), out.end());
    return out;
}
static const char* currentTrick() {
    if (P.state == 1) {
        static std::string buf;
        std::string s;
        if (P.flipTarget > P.flipRot + 20) s = (P.flipDir > 0 ? "KICKFLIP" : "HEELFLIP");
        if (std::fabs(P.spinTarget) > 20) { if (!s.empty()) s += " "; s += "SPIN"; }
        if (P.grabHeld > 0.02) { if (!s.empty()) s += " "; s += "GRAB"; }
        if (s.empty()) s = "AIR";
        buf = s; return buf.c_str();
    }
    if (P.state == 2) return P.grindParallel ? "50-50" : "BOARDSLIDE";
    return nullptr;
}
static void renderHUD() {
    // top-left: score / combo
    R.rect(8, 8, 246, 58, 0x1A1E24 & 0xFFFFFF);
    char buf[128];
    snprintf(buf, sizeof buf, "SCORE %s", fmtScore(g_score).c_str());
    R.text(16, 16, buf, 0xFFD76A, 2);
    if (g_comboCount > 0)
        snprintf(buf, sizeof buf, "COMBO X%d  +%.0f", g_comboCount, g_comboPts);
    else
        snprintf(buf, sizeof buf, "COMBO ---");
    R.text(16, 44, buf, g_comboCount > 0 ? 0x8FE3C0 : 0x889199, 1);
    // bottom-left: speed
    snprintf(buf, sizeof buf, "%.1f MPH", P.speed * 2.23694);
    R.rect(8, R.h - 30, 140, R.h - 10, 0x1A1E24);
    R.text(16, R.h - 24, buf, P.speed > 10 ? 0xFF9B57 : 0xD8DEE6, 1);
    // bottom-right: controls
    const char* l1 = "W PUSH  S BRAKE  A D STEER";
    const char* l2 = "SPACE OLLIE  F FLIP  G HEELFLIP";
    const char* l3 = "Q E SPIN  SHIFT GRAB  LAND ON RAILS";
    const char* l4 = "R RESTART  P PAUSE  ESC QUIT";
    int w4 = std::max({R.textW(l1, 1), R.textW(l2, 1), R.textW(l3, 1), R.textW(l4, 1)});
    R.rect(R.w - w4 - 24, R.h - 58, R.w - 10, R.h - 10, 0x1A1E24);
    R.text(R.w - w4 - 16, R.h - 52, l1, 0x9AA4AF, 1);
    R.text(R.w - w4 - 16, R.h - 42, l2, 0x9AA4AF, 1);
    R.text(R.w - w4 - 16, R.h - 32, l3, 0x9AA4AF, 1);
    R.text(R.w - w4 - 16, R.h - 22, l4, 0x6E7681, 1);
    // in-air trick indicator
    const char* tr = currentTrick();
    if (tr) {
        int w = R.textW(tr, 2);
        R.textCenter(R.w / 2, R.h - 110, tr, 0xFFFFFF, 2);
        (void)w;
    }
    // landing feedback popups (fade by shrinking stack)
    int y = 92;
    for (auto& p : g_popups) {
        if (p.t <= 0) continue;
        double a = clampd(p.t / 0.6, 0, 1);
        int sc = p.t > 2.0 ? 2 : 2;
        if (p.msg.size() && (p.msg[0] == 'B')) sc = 2;
        int scale = (p.msg.find('+') != std::string::npos || p.msg[0] == 'B') ? 2 : 1;
        (void)a; (void)sc;
        R.textCenter(R.w / 2, y, p.msg.c_str(), p.col, scale);
        y += 7 * scale + 8;
    }
}
static void renderOverlays(bool paused) {
    if (paused) {
        for (int y = 0; y < R.h; y += 2) R.hline_blend(y, 0, R.w - 1, 0x0A0D12, 0.55);
        R.textCenter(R.w / 2, R.h / 2 - 20, "PAUSED", 0xFFFFFF, 3);
        R.textCenter(R.w / 2, R.h / 2 + 26, "P RESUME   R RESTART   ESC QUIT", 0xB9C2CC, 1);
    }
}
static void renderMenu() {
    double a = g_time * 0.12;
    V3 eye = v3(std::cos(a) * 26, 6.5, -2 + std::sin(a) * 26);
    double yaw = std::atan2(-(0 - eye.z), 0 - eye.x);
    camBasis(yaw, -0.16);
    g_cam.eye = eye;
    // reuse the world render minus player/HUD
    renderFrame(false, yaw, -0.16, eye);
    for (int y = 0; y < R.h; y += 1) R.hline_blend(y, 0, R.w - 1, 0x101226, 0.42);
    int cx = R.w / 2;
    R.textCenter(cx, R.h * 0.20, "BOARDWALK '98", 0xFFD27A, 6);
    R.textCenter(cx, R.h * 0.20 + 58, "STICK-SHIFT SKATE // VENICE ENERGY, ZERO ASSETS", 0xC9D3DD, 1);
    const char* lines[] = {
        "W PUSH   S BRAKE   A D STEER",
        "SPACE OLLIE   F KICKFLIP   G HEELFLIP   Q E SPIN 180",
        "HOLD SHIFT FOR A GRAB MID-AIR",
        "LAND ON RAILS TO GRIND - CHAIN TRICKS FOR COMBO POINTS",
        "LAND IT HALFWAY AND YOU EAT IT. BAILS COST THE COMBO.",
        "",
    };
    int y = R.h * 0.42;
    for (auto* s : lines) { R.textCenter(cx, y, s, 0xE6EBF2, 1); y += 18; }
    int bl = ((int)(g_time * 2) % 2) == 0;
    if (bl) R.textCenter(cx, R.h * 0.78, "PRESS ENTER TO SKATE", 0x8FE3C0, 2);
    R.textCenter(cx, R.h * 0.88, "R RESTARTS   P PAUSES   ESC QUITS", 0x889199, 1);
}

// ============================================================================
// MAIN LOOP + X11 plumbing (+ headless test modes)
// ============================================================================
enum GameState { GS_MENU, GS_PLAY };
static int g_state = GS_MENU;
static bool g_quit = false, g_paused = false;

// forward decl used inside physicsStep via resetRun (defined later)
static void clearPresses() { for (int i = 0; i < A_COUNT; i++) g_pressed[i] = false; }

static void updateGame(double dt) {
    g_time += dt;
    // popups
    for (auto& p : g_popups) p.t -= dt;
    g_popups.erase(std::remove_if(g_popups.begin(), g_popups.end(), [](Popup& p) { return p.t <= 0; }),
                   g_popups.end());
    if (g_state == GS_PLAY && !g_paused) {
        updateLife(dt, g_time, P.pos.x, P.pos.z, (float)P.speed);
        // reset per-jump air-best on ground
        if (P.state == 0) g_airBest = 0;
        double remaining = dt;
        while (remaining > 1e-6) {
            double h = std::min(DT, remaining);
            physicsStep(h);
            remaining -= h;
        }
    }
    for (auto& c : g_clouds) { c.x += c.spd * dt; if (c.x > 90) c.x = -90; }
}
static void updateCamera(double dt) {
    if (g_state != GS_PLAY) return;
    double want = -P.heading + P.spinYaw * PI / 360.0;   // trail the spin slightly
    double dyaw = wrapPi(want - g_camYaw);
    g_camYaw += dyaw * std::min(1.0, 6.0 * dt);
    double spd = std::fabs(P.speed);
    double dist = 4.6 + 0.10 * spd + (P.state == 2 ? 1.2 : 0);
    double height = 2.35 + 0.16 * (P.state == 1 ? 2 : 0) + 0.45 * clampd(P.y, 0, 3);
    V3 tgt = P.pos; tgt.y += 0.85;
    // forward dir of camera in world: (cos(camYaw), -sin(camYaw)) per camBasis
    V3 back = v3(-std::cos(g_camYaw), 0, std::sin(g_camYaw));
    V3 wantEye = tgt + back * dist + v3(0, height, 0);
    if (wantEye.y < groundY(wantEye.x, wantEye.z) + 0.9) wantEye.y = groundY(wantEye.x, wantEye.z) + 0.9;
    if (!g_camEyeReady) { g_camEye = wantEye; g_camEyeReady = true; }
    double k = std::min(1.0, 9.0 * dt);
    g_camEye = g_camEye + (wantEye - g_camEye) * k;
    g_camPitch = -0.24 - 0.012 * spd;
    if (g_shake > 0) {
        g_shake -= dt;
        g_camEye.y += std::sin(g_time * 70) * g_shake * 0.15;
    }
}

int main(int argc, char** argv) {
    bool forceHeadless = false;
    const char* dumpPath = nullptr;
    const char* scriptPath = nullptr;
    double quitAfter = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--headless")) forceHeadless = true;
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dumpPath = argv[++i];
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) scriptPath = argv[++i];
        else if (!strcmp(argv[i], "--quit-after") && i + 1 < argc) quitAfter = std::stod(argv[++i]);
    }
    R.resize(DEF_W, DEF_H);
    buildWorld(); seedLife();

    // --- scripted input for headless verification ---
    struct Ev { double at; int key; int kind; };   // kind: 0 press, 1 down, 2 up, 3 wait
    std::vector<Ev> evs; double scriptEnd = 1e9;
    if (scriptPath) {
        std::ifstream f(scriptPath);
        double cur = 0;
        char key[32];
        std::string line;
        auto keyToAct = [](const char* k) -> int {
            if (!strcmp(k, "w")) return A_UP;
            if (!strcmp(k, "s")) return A_DOWN;
            if (!strcmp(k, "a")) return A_LEFT;
            if (!strcmp(k, "d")) return A_RIGHT;
            if (!strcmp(k, "space")) return A_SPACE;
            if (!strcmp(k, "f")) return A_FLIP;
            if (!strcmp(k, "g")) return A_HEEL;
            if (!strcmp(k, "q")) return A_SPINL;
            if (!strcmp(k, "e")) return A_SPINR;
            if (!strcmp(k, "shift")) return A_GRAB;
            if (!strcmp(k, "enter")) return A_ENTER;
            return -1;
        };
        while (std::getline(f, line)) {
            if (line.empty()) continue;
            char kindc;
            if (line.substr(0, 4) == "wait") { double t2 = atof(line.c_str() + 4); cur += t2; continue; }
            if (sscanf(line.c_str(), "%31s %c", key, &kindc) == 2) {
                int act = keyToAct(key);
                if (act >= 0) evs.push_back({cur, act, kindc == 'd' ? 1 : (kindc == 'u' ? 2 : 0)});
            }
        }
        scriptEnd = cur + 0.5;
        forceHeadless = true;
    }

    // --- X11 window ---
    Display* dpy = nullptr; Window win = 0;
    Atom wmDelete = 0;
    std::vector<uint8_t> xbuf;
    if (!forceHeadless) {
        dpy = XOpenDisplay(nullptr);
        if (!dpy) {
            fprintf(stderr, "[boardwalk98] no DISPLAY — running headless. Use --dump out.ppm for a frame.\n");
            forceHeadless = true;
        }
    }
    if (dpy) {
        int scr = DefaultScreen(dpy);
        wmDelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
        win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), 0, 0, R.w, R.h, 1,
                                  BlackPixel(dpy, scr), WhitePixel(dpy, scr));
        XSelectInput(dpy, win, ExposureMask | KeyPressMask | KeyReleaseMask | StructureNotifyMask);
        XkbSetDetectableAutoRepeat(dpy, True, nullptr);   // one KeyPress per physical press
        XSetWMProtocols(dpy, win, &wmDelete, 1);
        XStoreName(dpy, win, "BOARDWALK '98");
        XMapWindow(dpy, win);
        XSync(dpy, False);
    }
    Visual* vis = dpy ? DefaultVisual(dpy, DefaultScreen(dpy)) : nullptr;
    int depth = dpy ? DefaultDepth(dpy, DefaultScreen(dpy)) : 24;
    if (dpy) xbuf.assign((size_t)R.w * R.h * 4, 0);
    // XImage wraps OUR xbuf; null its data pointer before destroy so libX11
    // never free()s memory it did not allocate.
    XImage* ximg = nullptr;
    auto killImg = [&]() { if (ximg) { ximg->data = nullptr; XDestroyImage(ximg); ximg = nullptr; } };
    if (dpy) ximg = XCreateImage(dpy, vis, depth, ZPixmap, 0, (char*)xbuf.data(), R.w, R.h, 32, 0);
    GC gc = dpy ? DefaultGC(dpy, DefaultScreen(dpy)) : nullptr;

    auto pollInput = [&]() {
        if (!dpy) return;
        while (XPending(dpy)) {
            XEvent e;
            XNextEvent(dpy, &e);
            if (e.type == KeyPress) {
                KeySym k = XLookupKeysym(&e.xkey, 0);
                Act a;
                if (actOfSym(k, a)) g_pressed[a] = true;
                if (k == XK_Escape) g_quit = true;
            } else if (e.type == KeyRelease) {
                // detectable autorepeat (set at startup) makes releases trustworthy
                KeySym k = XLookupKeysym(&e.xkey, 0);
                Act a;
                if (actOfSym(k, a)) g_held[a] = false;
            } else if (e.type == ClientMessage) {
                if ((Atom)e.xclient.data.l[0] == wmDelete) g_quit = true;
            } else if (e.type == ConfigureNotify) {
                int W = e.xconfigure.width, H = e.xconfigure.height;
                if (W > 320 && H > 240 && (W != R.w || H != R.h)) {
                    killImg();
                    R.resize(W, H);
                    xbuf.assign((size_t)R.w * R.h * 4, 0);
                    ximg = XCreateImage(dpy, vis, depth, ZPixmap, 0, (char*)xbuf.data(), R.w, R.h, 32, 0);
                }
            }
        }
        // held flags: X autorepeat fires Press events while held — mark held on press
        for (int i = 0; i < A_COUNT; i++) if (g_pressed[i] && i != A_SPACE && i != A_ENTER &&
                                              i != A_RESTART && i != A_PAUSE && i != A_SHOT &&
                                              i != A_FLIP && i != A_HEEL && i != A_SPINL && i != A_SPINR)
            g_held[i] = true;
    };
    // manual held-set tracking for held-style keys in scripted mode handled below

    // scripted input pumping: fire every event whose time has passed (once)
    size_t evNext = 0;
    auto pumpScript = [&](double dt) {
        double nowS = g_time + dt;
        while (evNext < evs.size() && evs[evNext].at <= nowS) {
            const Ev& e = evs[evNext++];
            if (e.kind == 0) g_pressed[e.key] = true;
            if (e.kind == 1) { g_pressed[e.key] = true; g_held[e.key] = true; }
            if (e.kind == 2) g_held[e.key] = false;
        }
    };

    // timing
    using CLK = std::chrono::steady_clock;
    auto tPrev = CLK::now();
    auto tRunStart = tPrev;
    bool firstDumped = false;

    while (!g_quit) {
        auto now = CLK::now();
        double dt = std::min(0.05, std::chrono::duration<double>(now - tPrev).count());
        tPrev = now;
        pollInput();
        if (scriptPath) { pumpScript(dt); }

        // global actions
        if (g_pressed[A_ENTER] && g_state == GS_MENU) { g_state = GS_PLAY; resetRun(); }
        if (g_pressed[A_RESTART]) {
            if (g_state == GS_MENU) { g_state = GS_PLAY; }
            resetRun();
        }
        if (g_pressed[A_PAUSE] && g_state == GS_PLAY) g_paused = !g_paused;
        if (g_pressed[A_SHOT] && dpy) { dumpPath = "screenshot.ppm"; firstDumped = false; }

        updateGame(dt);
        updateCamera(dt);

        // draw
        if (g_state == GS_MENU) {
            renderMenu();
        } else {
            double shake = 0;
            renderFrame(true, g_camYaw, g_camPitch, g_camEye);
            (void)shake;
            renderHUD();
            if (g_paused) renderOverlays(true);
        }

        // blit
        if (dpy) {
            for (size_t i = 0; i < R.fb.size(); i++) xbuf[i * 4 + 0] = R.fb[i] & 255,
                xbuf[i * 4 + 1] = (R.fb[i] >> 8) & 255, xbuf[i * 4 + 2] = (R.fb[i] >> 16) & 255,
                xbuf[i * 4 + 3] = 0;
            XPutImage(dpy, win, gc, ximg, 0, 0, 0, 0, R.w, R.h);
            XFlush(dpy);
        }
        if (dumpPath && !firstDumped && (!scriptPath || g_time > scriptEnd - 0.35)) {
            if (R.dumpPPM(dumpPath)) {
                printf("[boardwalk98] wrote %s (%dx%d)\n", dumpPath, R.w, R.h);
                fflush(stdout);
            }
            firstDumped = true;
            if (scriptPath) dumpPath = nullptr;   // only the requested frame
        }
        clearPresses();

        if (quitAfter >= 0 && std::chrono::duration<double>(now - tRunStart).count() > quitAfter) break;
        if (scriptPath && g_time > scriptEnd) break;
        struct timespec ts = {0, 8 * 1000 * 1000};
        nanosleep(&ts, nullptr);
    }

    killImg();
    if (dpy) XCloseDisplay(dpy);
    return 0;
}

// ============================================================================
// KNOWN LIMITATIONS & WHAT I'D DO NEXT
// ============================================================================
// 1. Geometry is height-field only: ramps/banks are single-plane wedges, so
//    quarterpipes, vert ramps and a real bowl with a transition curve aren't
//    rideable (the bowl is a 22-degree slab you can launch off). Next step: a
//    coarse polygonal collision mesh + raycast, letting the skater align to the
//    surface normal for true bowl riding and wallrides.
// 2. Painter's-algorithm sort can flicker on interpenetrating boxes (arm in
//    front of torso). A z-buffer per polygon or splitting the character into
//    depth-sorted chunks would fix it; at this scale it's cosmetically rare.
// 3. Physics is arcade: no wheelies, manuals, pivots, or coper/ledge landings,
//    and grinds assume rails are horizontal or nearly so (heights fixed along
//    each rail; the "angled" stub rail is only visually tilted). Next: grind
//    edges as line segments with per-point heights, manuals with balance meter.
// 4. Trick set is flip/spin/grab only, detected purely by rotation counters.
//    Real trick logic would key off board-vs-body orientation per axis and add
//    reverts, spins-out, and varials.
// 5. NPCs walk, dodge, and stop; they don't skate, talk, or react beyond
//    sidestepping. Seagulls and clouds are the only ambient life besides waves.
//    Next: skater NPCs, chatter barks (text), a push-broom old-timer.
// 6. No audio. A built-in WAV synthesizer (as done for the font) could add
//    board-pops, grind rasp and a lo-fi radio from PCM math alone.
// 7. Rendering is CPU scanline at the window resolution; big resolutions on
//    slow CPUs would want tile-based fill, span caching, or GL backing while
//    keeping the single-file spirit.
// 8. Camera is a fixed-distance chase rig; a lead-through-turns cam, rail
//    side-angles and a freecam replay mode would show tricks off better.
// ============================================================================
