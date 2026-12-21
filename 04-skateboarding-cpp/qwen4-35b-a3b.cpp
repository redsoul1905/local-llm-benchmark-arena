// ============================================================================
//  BOARDWALK '96 — a late-90s California boardwalk skateboarding game
// ----------------------------------------------------------------------------
//  A complete, self-contained, single-file C++17 skateboarding game.
//  Renders entirely with ANSI terminal escape codes and ASCII art.
//  NO external assets, NO third-party libraries — only the C++ standard
//  library plus POSIX termios (a tiny Win32 fallback is included).
//
//  BUILD:   g++ -std=c++17 -O2 -o skateboarding skateboarding.cpp
//  RUN:     ./skateboarding        (must be run inside a terminal, >= 90x30)
//
//  CONTROLS:
//    Left/Right (or A/D) ... push / carve (press against motion to turn)
//    Space or Up/W ......... ollie (hold Down/S first to charge it higher)
//    Down/S (hold) .......... crouch & charge the ollie
//    K / H / Z / X / G ...... kickflip / heelflip / 360 spin / shuv-it / grab
//    Space while grinding ... pop off the rail
//    P pause · R restart · Esc or Q back to title
//
//  MAJOR SYSTEMS (search for the banner comments):
//    [1] TERMINAL & INPUT      raw-mode console, key decoding
//    [2] SCREEN BUFFER         char/color grid, ANSI flush
//    [3] WORLD & TERRAIN       heightmap park, rails, props, ambient life
//    [4] MOVEMENT / PHYSICS    acceleration, friction, gravity, ollie, grind
//    [5] TRICK SYSTEM          flips, spins, grabs, rotation bookkeeping
//    [6] SCORING & COMBO       trick points, chain multipliers, bails
//    [7] CAMERA                smoothed follow-cam with look-ahead + shake
//    [8] RENDERING             sky/sea/pier/terrain/sprites/HUD
//    [9] SCREENS + MAIN LOOP   title attract mode, game over, frame loop
// ============================================================================

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <chrono>
#include <cstdarg>
#include <random>
#include <vector>

#ifdef _WIN32
  #include <windows.h>
  #include <conio.h>
#else
  #include <termios.h>
  #include <unistd.h>
  #include <sys/ioctl.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ---------------------------------------------------------------------------
// Small utilities
// ---------------------------------------------------------------------------
static std::mt19937 g_rng(19960917u);  // fixed seed => reproducible park layout

static double rnd()  { return std::uniform_real_distribution<double>(0.0, 1.0)(g_rng); }
static double rndR(double a, double b) { return std::uniform_real_distribution<double>(a, b)(g_rng); }
static double clampd(double v, double a, double b) { return v < a ? a : (v > b ? b : v); }
static int    clampi(int v, int a, int b)          { return v < a ? a : (v > b ? b : v); }
static double lerp(double a, double b, double t)   { return a + (b - a) * t; }
static int    sgn(double v)                       { return v < 0 ? -1 : (v > 0 ? 1 : 0); }

static std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap; va_start(ap, f);
    std::vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return std::string(buf);
}

// ============================================================================
// [1] TERMINAL & INPUT
// ----------------------------------------------------------------------------
// Raw-mode console handling. On POSIX we use termios with VMIN=0/VTIME=0 so
// read() never blocks. On Windows we fall back to _kbhit/_getch and enable
// virtual-terminal processing so the ANSI renderer still works.
// ============================================================================

enum Key {
    K_NONE = 0, K_LEFT, K_RIGHT, K_UP, K_DOWN, K_JUMP,
    K_KICK, K_HEEL, K_SPIN, K_SHUV, K_GRAB,
    K_PAUSE, K_RESTART, K_TITLE, K_CONFIRM
};

namespace term {

#ifdef _WIN32
static HANDLE g_in = nullptr, g_out = nullptr;
static bool g_vt = false;

static void init() {
    g_in  = GetStdHandle(STD_INPUT_HANDLE);
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(g_out, &mode)) {
        SetConsoleMode(g_out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        g_vt = true;
    }
    std::printf("\x1b[2ht\x1b[?1049h\x1b[?25l");  // alt screen, hide cursor
    std::fflush(stdout);
}
static void shutdown() {
    std::printf("\x1b[?25h\x1b[?1049l");
    std::fflush(stdout);
}
static void size(int& w, int& h) {
    CONSOLE_SCREEN_BUFFER_INFO i;
    if (GetConsoleScreenBufferInfo(g_out, &i)) {
        w = i.srWindow.Right - i.srWindow.Left + 1;
        h = i.srWindow.Bottom - i.srWindow.Top + 1;
    }
}
static int pollKey() {  // returns one key event, K_NONE if nothing pending
    if (!_kbhit()) return K_NONE;
    int c = _getch();
    if (c == 0 || c == 224) {           // extended (arrow) key
        int k = _getch();
        switch (k) {
            case 72: return K_UP;  case 80: return K_DOWN;
            case 75: return K_LEFT; case 77: return K_RIGHT;
        }
        return K_NONE;
    }
    switch (c) {
        case 27: return K_TITLE;
        case '\r': case '\n': return K_CONFIRM;
        case ' ': return K_JUMP;
        case 'a': case 'A': return K_LEFT;
        case 'd': case 'D': return K_RIGHT;
        case 'w': case 'W': return K_UP;
        case 's': case 'S': return K_DOWN;
        case 'k': case 'K': return K_KICK;
        case 'h': case 'H': return K_HEEL;
        case 'z': case 'Z': return K_SPIN;
        case 'x': case 'X': return K_SHUV;
        case 'g': case 'G': return K_GRAB;
        case 'p': case 'P': return K_PAUSE;
        case 'r': case 'R': return K_RESTART;
        case 'q': case 'Q': return K_TITLE;
    }
    return K_NONE;
}
static void sleepMs(int ms) { Sleep(ms); }

#else  // ---------------- POSIX ----------------
static termios g_saved;
static bool g_raw = false;

static void init() {
    if (tcgetattr(STDIN_FILENO, &g_saved) == 0) {
        termios raw = g_saved;
        raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
        raw.c_iflag &= ~(IXON | ICRNL | INLCR | IGNCR);
        raw.c_oflag &= ~OPOST;
        raw.c_cc[VMIN] = 0;    // non-blocking reads
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) g_raw = true;
    }
    std::printf("\x1b[?1049h\x1b[?25l\x1b[2J");  // alt screen, hide cursor, clear
    std::fflush(stdout);
}
static void shutdown() {
    if (g_raw) { tcsetattr(STDIN_FILENO, TCSANOW, &g_saved); g_raw = false; }
    std::printf("\x1b[0m\x1b[?25h\x1b[?1049l");
    std::fflush(stdout);
}
static void size(int& w, int& h) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) {
        w = ws.ws_col; h = ws.ws_row;
    }
}
// char -> game key (shared by the plain-key path and the ESC-pushback path)
static int decodeChar(char c) {
    switch (c) {
        case '\r': case '\n': return K_CONFIRM;
        case ' ': return K_JUMP;
        case 'a': case 'A': return K_LEFT;
        case 'd': case 'D': return K_RIGHT;
        case 'w': case 'W': return K_UP;
        case 's': case 'S': return K_DOWN;
        case 'k': case 'K': return K_KICK;
        case 'h': case 'H': return K_HEEL;
        case 'z': case 'Z': return K_SPIN;
        case 'x': case 'X': return K_SHUV;
        case 'g': case 'G': return K_GRAB;
        case 'p': case 'P': return K_PAUSE;
        case 'r': case 'R': return K_RESTART;
        case 'q': case 'Q': return K_TITLE;
    }
    return K_NONE;
}
static int pollKey() {
    static std::string esc;             // partial escape sequence in flight
    static int pushback = K_NONE;       // one decoded key held for next call
    char c;
    if (pushback != K_NONE) { int k = pushback; pushback = K_NONE; return k; }
    if (read(STDIN_FILENO, &c, 1) != 1) {
        // no byte pending: if an ESC was seen alone, it was a plain ESC press
        if (!esc.empty()) { esc.clear(); return K_TITLE; }
        return K_NONE;
    }
    if (!esc.empty()) {                 // continuing an escape sequence
        esc += c;
        if (esc.size() >= 3) {          // complete CSI: ESC [ A-D = arrows
            char last = esc[2]; esc.clear();
            switch (last) {
                case 'A': return K_UP;   case 'B': return K_DOWN;
                case 'C': return K_RIGHT; case 'D': return K_LEFT;
            }
            return K_NONE;
        }
        if (esc.size() == 2 && esc[1] != '[') {
            // ESC followed by a plain char: it was a lone ESC press (go to
            // title); push the char back so the keystroke is not lost.
            esc.clear();
            pushback = decodeChar(c);
            return K_TITLE;
        }
        return K_NONE;                  // still waiting for more bytes
    }
    if (c == 27) { esc = "\x1b"; return K_NONE; }  // wait for more bytes
    return decodeChar(c);
}
static void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
#endif

}  // namespace term

static volatile bool g_running = true;
static void onSignal(int) { g_running = false; }

// ============================================================================
// [2] SCREEN BUFFER
// ----------------------------------------------------------------------------
// Double-buffered character grid with per-cell ANSI palette index. The whole
// frame is emitted as one write per row using cursor-positioning escapes, so
// there is no flicker. Cells store a char + palette index; palette entries may
// combine foreground, background and bold.
// ============================================================================

enum {
    C_RESET, C_YELLOW, C_BYELL, C_WHITE, C_BWHITE, C_RED, C_BRED,
    C_GREEN, C_BGREEN, C_CYAN, C_BCYAN, C_MAG, C_BMAG, C_GRAY,
    C_BLUE, C_BBLUE, C_ORANGE,
    C_SKY_TOP, C_SKY_MID, C_SKY_LOW, C_SKY_GLOW,   // sunset gradient bands
    C_SEA_BG, C_WAVE_A, C_WAVE_B, C_WAVE_C, C_SEA_GLIT,
    C_PANEL_BG, C_DIRT, C_DIRT2,
    C_COUNT
};

static const char* PAL[C_COUNT] = {
    "\x1b[0m",          // C_RESET
    "\x1b[33m",         // C_YELLOW
    "\x1b[1;93m",       // C_BYELL
    "\x1b[37m",         // C_WHITE
    "\x1b[1;97m",       // C_BWHITE
    "\x1b[31m",         // C_RED
    "\x1b[1;91m",       // C_BRED
    "\x1b[32m",         // C_GREEN
    "\x1b[1;92m",       // C_BGREEN
    "\x1b[36m",         // C_CYAN
    "\x1b[1;96m",       // C_BCYAN
    "\x1b[35m",         // C_MAG
    "\x1b[1;95m",       // C_BMAG
    "\x1b[90m",         // C_GRAY
    "\x1b[34m",         // C_BLUE
    "\x1b[94m",         // C_BBLUE
    "\x1b[1;33m",       // C_ORANGE
    "\x1b[44m",         // C_SKY_TOP   (bg blue)
    "\x1b[45m",         // C_SKY_MID   (bg magenta)
    "\x1b[105m",        // C_SKY_LOW   (bg bright magenta)
    "\x1b[103m",        // C_SKY_GLOW  (bg bright yellow, horizon)
    "\x1b[44m",         // C_SEA_BG
    "\x1b[96;44m",      // C_WAVE_A
    "\x1b[36;44m",      // C_WAVE_B
    "\x1b[37;44m",      // C_WAVE_C
    "\x1b[1;93;44m",    // C_SEA_GLIT
    "\x1b[40m",         // C_PANEL_BG
    "\x1b[100m",        // C_DIRT (dark asphalt fill)
    "\x1b[90;100m"      // C_DIRT2 (asphalt speckle)
};

struct Grid {
    int w = 0, h = 0;
    std::vector<char> ch;
    std::vector<int>  col;

    void resize(int nw, int nh) {
        if (nw == w && nh == h) return;
        w = nw; h = nh;
        ch.assign((size_t)w * h, ' ');
        col.assign((size_t)w * h, C_RESET);
    }
    void clear() {
        std::fill(ch.begin(), ch.end(), ' ');
        std::fill(col.begin(), col.end(), C_RESET);
    }
    void put(int x, int y, char c, int p) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        size_t i = (size_t)y * w + x;
        ch[i] = c; col[i] = p;
    }
    void text(int x, int y, const std::string& s, int p) {
        for (int i = 0; i < (int)s.size(); i++) put(x + i, y, s[i], p);
    }
    void textC(int cx, int y, const std::string& s, int p) {
        text(cx - (int)s.size() / 2, y, s, p);
    }
    void hline(int x, int y, int n, char c, int p) {
        for (int i = 0; i < n; i++) put(x + i, y, c, p);
    }
    void vline(int x, int y, int n, char c, int p) {
        for (int i = 0; i < n; i++) put(x, y + i, c, p);
    }
    void box(int x, int y, int bw, int bh, int p) {
        put(x, y, '+', p); put(x + bw - 1, y, '+', p);
        put(x, y + bh - 1, '+', p); put(x + bw - 1, y + bh - 1, '+', p);
        hline(x + 1, y, bw - 2, '-', p);
        hline(x + 1, y + bh - 1, bw - 2, '-', p);
        vline(x, y + 1, bh - 2, '|', p);
        vline(x + bw - 1, y + 1, bh - 2, '|', p);
    }
    void fill(int x, int y, int bw, int bh, char c, int p) {
        for (int j = 0; j < bh; j++)
            for (int i = 0; i < bw; i++) put(x + i, y + j, c, p);
    }
    void flush() {
        std::string out;
        out.reserve((size_t)w * h * 2 + 1024);
        out += "\x1b[H";                       // cursor home, overwrite frame
        for (int y = 0; y < h; y++) {
            if (y) out += "\r\n";
            int last = -1;
            for (int x = 0; x < w; x++) {
                size_t i = (size_t)y * w + x;
                if (col[i] != last) {
                    last = col[i];
                    out += "\x1b[0m";       // full reset: no bg/fg bleed between cells
                    out += PAL[last];
                }
                out += ch[i];
            }
            out += "\x1b[0m";
        }
        std::fwrite(out.data(), 1, out.size(), stdout);
    }
};

static Grid g_grid;

// ============================================================================
// [3] WORLD & TERRAIN
// ----------------------------------------------------------------------------
// The park is a side-view heightmap: ground[i] = terrain height (world units,
// y grows upward) at world column i. The world is WW columns wide and WH tall;
// the camera window is SW x SH cells. Features: quarter pipes at both ends,
// pump bumps, a mini-rise/fall roller, a kicker-to-gap jump over a gully,
// three grind rails, plus boardwalk-pier background (deck, pilings, palms,
// string lights, sign), animated ocean, NPCs walking the promenade, gulls,
// a sailboat and drifting clouds.
// ============================================================================

static const int WW = 320;          // world width in columns
static const int WH = 40;           // world height in rows
static const double BASE = 8.0;     // baseline terrain height

struct Rail { double x1, x2, y1, y2; };
struct Obstacle { double x; int kind; double w, h; };   // kind: 0 bench 1 trash 2 hydrant 3 lamp
struct NPC { double x, y, speed; int dir; int col; int kind; double phase; };
struct Gull { double x, y, vx; double ph; };
struct Particle { double x, y, vx, vy; double life; char c; int col; };
struct Popup { double x, y; std::string s; double life; int col; };
struct LooseBoard { double x, y, vx, vy, ang, av; };

static std::vector<double> g_ground(WW + 2, BASE);
static std::vector<Rail>     g_rails;
static std::vector<Obstacle> g_obs;
static std::vector<double>   g_palms, g_lampsPark, g_benches;
static std::vector<NPC>      g_npcs;
static std::vector<Gull>     g_gulls;
static std::vector<double>   g_clouds;      // x positions
static double g_boatX = 40.0;

static double groundAt(double x) {
    int i = clampi((int)std::lround(x), 0, WW);
    return g_ground[i];
}
static double slopeAt(double x) {
    int i = clampi((int)std::lround(x), 1, WW - 1);
    return (g_ground[i + 1] - g_ground[i - 1]) * 0.5;
}
static double railY(const Rail& r, double x) {
    double t = (x - r.x1) / (r.x2 - r.x1);
    return lerp(r.y1, r.y2, clampd(t, 0, 1));
}

// Build the terrain heightmap from piecewise features, then smooth it.
static void buildTerrain() {
    std::vector<double> h(WW + 2, BASE);

    auto qpLeft = [&](int x0, int x1, double H) {   // wall at x0, transition to flat
        double len = x1 - x0;
        for (int x = x0; x <= x1; x++) {
            double t = (x - x0) / len;              // 0 at wall, 1 at flat
            h[x] = std::max(h[x], BASE + H * std::pow(1.0 - t, 2.5));
        }
    };
    auto qpRight = [&](int x0, int x1, double H) {  // flat to wall at x1
        double len = x1 - x0;
        for (int x = x0; x <= x1; x++) {
            double t = (x - x0) / len;              // 0 at flat, 1 at wall
            h[x] = std::max(h[x], BASE + H * std::pow(t, 2.5));
        }
    };
    auto bump = [&](double cx, double w, double H) {
        for (int x = 0; x <= WW; x++) {
            double d = (x - cx) / w;
            h[x] += H * std::exp(-d * d);
        }
    };
    auto rise = [&](int x0, int x1, double H) {     // smooth ease-in ramp up
        for (int x = x0; x <= x1; x++) {
            double t = (double)(x - x0) / (x1 - x0);
            h[x] = std::max(h[x], BASE + H * t * t);
        }
    };
    auto fall = [&](int x0, int x1, double H) {     // smooth ease-out ramp down
        for (int x = x0; x <= x1; x++) {
            double t = (double)(x - x0) / (x1 - x0);
            h[x] = std::max(h[x], BASE + H * (1.0 - t) * (1.0 - t));
        }
    };
    auto gully = [&](int x0, int x1, double D) {    // bowl-shaped dip
        double mid = (x0 + x1) * 0.5, half = (x1 - x0) * 0.5;
        for (int x = x0; x <= x1; x++) {
            double t = (x - mid) / half;            // -1 .. 1
            h[x] = std::min(h[x], BASE - D * std::cos(t * 1.35));
        }
    };
    (void)gully; // (kept for reference; the gap below uses its own profile)
    auto smoothstep = [](double t) { t = clampd(t, 0, 1); return t * t * (3 - 2 * t); };

    qpLeft(0, 14, 13.0);                            // big left quarter pipe
    bump(48, 7, 2.6);                               // pump bump
    rise(92, 104, 6.0); fall(104, 116, 6.0);        // mini roller (pump for speed)
    bump(142, 6, 2.2); bump(154, 6, 2.6);           // pump section
    // Big kicker -> gap -> landing bank (the signature jump of the park):
    // lip at x=172 (BASE+5), gap bowl 173..184 (floor BASE-1.2),
    // rising landing bank 185..190, then ease back to flat by x=204.
    for (int x = 158; x <= 172; x++) {
        double t = (double)(x - 158) / 14.0;
        h[x] = std::max(h[x], BASE + 5.0 * std::pow(t, 1.8));  // steep lip => launchable
    }
    for (int x = 173; x <= 177; x++) {
        double t = (double)(x - 172) / 5.0;
        h[x] = std::min(h[x], lerp(BASE + 5.0, BASE - 1.2, smoothstep(t)));
    }
    for (int x = 178; x <= 184; x++) h[x] = std::min(h[x], BASE - 1.2);
    for (int x = 185; x <= 190; x++) {
        double t = (double)(x - 184) / 6.0;
        h[x] = std::max(h[x], BASE - 1.2 + 4.2 * smoothstep(t));   // rising landing bank
    }
    for (int x = 191; x <= 204; x++) {
        double t = (double)(x - 190) / 14.0;
        h[x] = std::max(h[x], BASE + 3.0 * (1.0 - smoothstep(t)));
    }
    bump(260, 5, 2.0); bump(270, 5, 2.4);           // bumps near right side
    qpRight(306, WW, 13.0);                         // big right quarter pipe

    // Smooth the heightmap a few times for rounded transitions.
    for (int pass = 0; pass < 3; pass++) {
        std::vector<double> s = h;
        for (int x = 1; x <= WW; x++)
            h[x] = 0.25 * s[x - 1] + 0.5 * s[x] + 0.25 * s[x + 1];
        h[0] = s[0]; h[WW + 1] = s[WW];
    }
    g_ground = h;
}

static void buildWorld() {
    buildTerrain();

    // --- grind rails (above flat ground segments) --------------------------
    g_rails = {
        { 58.0,  70.0, BASE + 2.2, BASE + 2.2 },    // flat rail after first bump
        {118.0,  132.0, BASE + 3.4, BASE + 1.8 },   // downhill rail
        {212.0,  230.0, BASE + 2.6, BASE + 2.6 },   // long flat rail
    };

    // --- obstacles (collision: bail if hit fast) ---------------------------
    g_obs = {
        { 78.0, 0, 4.0, 1.6 },                      // bench
        {126.0, 1, 2.0, 1.8 },                      // trash can (on rail run-in)
        {196.0, 2, 1.6, 1.6 },                      // fire hydrant (landing zone!)
        {236.0, 0, 4.0, 1.6 },                      // bench
        {244.0, 1, 2.0, 1.8 },                      // trash can
        {250.0, 3, 1.2, 5.0 },                      // lamp post
        { 34.0, 3, 1.2, 5.0 },                      // lamp post
    };

    // --- decorative placement ----------------------------------------------
    g_palms     = {18, 66, 108, 150, 196, 246, 290};
    g_lampsPark = {34, 250};
    g_benches   = {86, 220};

    // --- NPCs: promenade walkers & joggers on the pier deck ----------------
    g_npcs.clear();
    int cols[] = {C_BCYAN, C_BYELL, C_BMAG, C_BGREEN, C_BWHITE, C_ORANGE};
    for (int i = 0; i < 11; i++) {
        NPC n;
        n.x = rndR(4, WW - 4);
        n.dir = rnd() < 0.5 ? -1 : 1;
        n.kind = (i % 5 == 4) ? 1 : 0;              // every 5th is a jogger
        n.speed = n.kind ? rndR(5.5, 7.0) : rndR(1.6, 3.4);
        n.col = cols[i % 6];
        n.phase = rndR(0, 6.28);
        g_npcs.push_back(n);
    }

    // --- gulls, clouds, boat -----------------------------------------------
    g_gulls.clear();
    for (int i = 0; i < 5; i++)
        g_gulls.push_back({rndR(10, WW - 10), rndR(26.5, 29.5), rnd() < 0.5 ? -1.0 : 1.0, rndR(0, 6.28)});
    g_clouds = {30.0, 120.0, 230.0};
    g_boatX = rndR(0, WW);
}

// Ambient life updates run in every game state (title screen included).
static void updateAmbient(double dt, double t) {
    (void)t;   // ambient motion is driven purely by dt (phases carry their own state)
    for (auto& n : g_npcs) {
        n.x += n.dir * n.speed * dt;
        n.phase += dt * n.speed * 2.2;
        if (n.x < -4) { n.x = -4; n.dir = 1; }
        if (n.x > WW + 4) { n.x = WW + 4; n.dir = -1; }
        if (rnd() < dt * 0.02) n.dir = -n.dir;     // occasional direction change
    }
    for (auto& b : g_gulls) {
        b.x += b.vx * 4.5 * dt;
        b.ph += dt * 9;
        b.y += std::sin(b.ph * 0.4) * 0.4 * dt;
        if (b.x < -6) b.x = WW + 6;
        if (b.x > WW + 6) b.x = -6;
    }
    for (auto& c : g_clouds) {
        c += 0.55 * dt;
        if (c > WW + 20) c = -20;
    }
    g_boatX += 1.1 * dt;
    if (g_boatX > WW + 10) g_boatX = -10;
}

// ============================================================================
// [4] MOVEMENT / PHYSICS  +  [5] TRICK SYSTEM  +  [6] SCORING & COMBO
// ----------------------------------------------------------------------------
// Arcade skateboard physics on the heightmap, in four states:
//   RIDE  – push acceleration, rolling friction, slope gravity, carve-brake
//           turning (press against your motion), crouch-charged ollies, and
//           ramp launches (leaving a lip converts slope*speed into vertical
//           velocity).
//   AIR   – gravity + light air control; trick bookkeeping lives below.
//   GRIND – snap onto a rail, ride its slope, accrue rail points.
//   BAIL  – the fail state: tumble away, drop the combo, get back up.
//
// TRICKS: each airborne trick (kickflip / heelflip / 360 / shuv-it / grab)
//   has a fixed rotation duration. It must COMPLETE before touchdown or you
//   eat it. Completed tricks stack into a chain; the chain banks on a clean
//   landing and feeds the combo multiplier.
//
// SCORING: total = trick points + airtime bonus + grind points, times the
//   combo multiplier (1 + consecutive clean trick landings, capped at x8).
//   The combo decays after 3.5 s without a trick and is lost on a bail.
// ============================================================================

static const double GRAV = 30.0;       // world units / s^2

enum GState { G_TITLE, G_PLAY, G_OVER };
static GState g_state = G_TITLE;
static bool   g_paused = false;

static double g_time   = 0;            // global animation clock
static double g_score  = 0;
static double g_timer  = 120;          // seconds per session run
static int    g_chain  = 0;            // consecutive clean trick landings
static double g_comboT = 0;            // combo decay timer
static int    g_bestChain = 0;
static int    g_tricks = 0, g_bails = 0;
static double g_topSpeed = 0;
static double g_shake = 0;             // screen-shake magnitude
static double g_camX = 0, g_camY = 0;
static int    g_sw = 100, g_sh = 30;   // screen size in cells

static std::vector<Particle>   g_parts;
static std::vector<Popup>      g_pops;
static std::vector<LooseBoard> g_boards;

static std::string g_msg;
static double g_msgT = 0;
static int    g_msgCol = C_BWHITE;

static void setMsg(const std::string& s, int col, double dur) {
    g_msg = s; g_msgCol = col; g_msgT = dur;
}
static void addPopup(double x, double y, const std::string& s, int col) {
    g_pops.push_back({x, y, s, 1.5, col});
}
static void addPart(double x, double y, double vx, double vy, double life, char c, int col) {
    g_parts.push_back({x, y, vx, vy, life, c, col});
}

// ---------------------------------------------------------------------------
// [5] TRICK SYSTEM
// ---------------------------------------------------------------------------
enum TrickId { T_NONE = 0, T_KICK, T_HEEL, T_SHUV, T_SPIN, T_GRAB };
struct TrickInfo { const char* name; int pts; double dur; };
static const TrickInfo TRICK_DEFS[] = {
    {"—",          0,   0     },   // T_NONE
    {"KICKFLIP", 150, 0.45},
    {"HEELFLIP", 175, 0.50},
    {"SHUV-IT",  120, 0.40},
    {"360 SPIN", 250, 0.70},
    {"INDY GRAB",100, 0.35},
};

enum PState { P_RIDE, P_AIR, P_GRIND, P_BAIL };

struct Player {
    double x = 22, y = BASE, vx = 0, vy = 0;
    int    facing = 1;                 // 1 = right, -1 = left
    PState st = P_RIDE;
    double crouch = 0;                 // ollie charge 0..1
    double prevSlope = 0;
    double airT = 0;                   // time since leaving the ground
    // trick state
    TrickId active = T_NONE; double trickT = 0;
    TrickId buffered = T_NONE;         // next trick pressed mid-rotation
    std::vector<int> chain;            // completed trick ids this air
    double chainPts = 0;
    // grind state
    int rail = -1; double grindPend = 0, sparkT = 0;
    // bail state
    double bailT = 0, bailSpin = 0, invuln = 0;
    double pushT = 0;                  // leg-push animation phase
};
static Player P;

static const char* OBS_NAME[] = {"THE BENCH", "THE TRASH CAN", "THE HYDRANT", "THE LAMP POST"};

static double g_keyT[16] = {};       // last press time per key (for "held" detection)

static void startRun() {
    P = Player{};
    P.x = 22; P.y = groundAt(22); P.facing = 1;
    g_score = 0; g_timer = 120; g_chain = 0; g_comboT = 0;
    g_bestChain = 0; g_tricks = 0; g_bails = 0; g_topSpeed = 0;
    g_parts.clear(); g_pops.clear(); g_boards.clear();
    g_shake = 0;
    g_state = G_PLAY; g_paused = false;
    setMsg("DROP IN!", C_BYELL, 1.5);
}

// --- fail state: bail ------------------------------------------------------
static void doBail(const std::string& reason) {
    if (P.invuln > 0 || P.st == P_BAIL) return;
    P.st = P_BAIL; P.bailT = 1.35; P.bailSpin = 0;
    P.vx *= 0.35; P.y = groundAt(P.x);
    g_chain = 0; g_comboT = 0;
    P.grindPend = 0; P.active = T_NONE; P.buffered = T_NONE;
    P.chain.clear(); P.chainPts = 0; P.rail = -1;
    g_bails++; g_shake = 1.0;
    setMsg("BAILED! " + reason, C_BRED, 1.7);
    g_boards.push_back({P.x, P.y + 0.6, P.vx + rndR(-3, 3), rndR(5, 9), 0, rndR(-10, 10)});
    for (int i = 0; i < 10; i++)
        addPart(P.x + rndR(-1, 1), P.y + rndR(0, 2), rndR(-4, 4), rndR(1, 5), 0.8, '*', C_BYELL);
}

// --- actions ----------------------------------------------------------------
static void doJump() {
    if (P.st == P_RIDE) {
        P.vy = 10.5 + 7.0 * P.crouch;          // charged ollie
        P.st = P_AIR; P.airT = 0; P.crouch = 0;
        for (int i = 0; i < 6; i++)
            addPart(P.x + rndR(-1, 1), P.y, rndR(-2, 2), rndR(0.5, 2.5), 0.35, '.', C_GRAY);
    } else if (P.st == P_GRIND) {
        P.st = P_AIR; P.rail = -1; P.airT = 0; P.vy = 11.5;
        setMsg("POP OUT!", C_BCYAN, 0.6);
    }
}

static void doTrick(int id) {
    if (P.st != P_AIR) return;
    if (P.active == T_NONE) { P.active = (TrickId)id; P.trickT = 0; }
    else if ((int)P.chain.size() < 3) P.buffered = (TrickId)id;  // buffer the next one
}

static void checkObstacles() {
    if (P.invuln > 0) return;
    for (auto& o : g_obs) {
        double og = groundAt(o.x);
        if (std::fabs(P.x - o.x) < o.w * 0.5 + 0.7 && P.y < og + o.h) {
            if (std::fabs(P.vx) > 7) doBail(OBS_NAME[o.kind]);
            else { P.vx = -P.vx * 0.25; P.x += (P.x < o.x ? -0.6 : 0.6); }
            return;
        }
    }
}

// --- landing: bank the chain or eat it --------------------------------------
static void evalLanding() {
    P.st = P_RIDE;
    double impact = -P.vy;
    P.y = groundAt(P.x); P.vy = 0;

    bool incomplete = (P.active != T_NONE) &&
                      (P.trickT < TRICK_DEFS[P.active].dur * 0.9);
    if (incomplete) {
        // post-bail invulnerability: mercy landing — just drop the trick
        if (P.invuln > 0) { P.active = T_NONE; P.trickT = 0; P.chain.clear(); P.chainPts = 0; }
        else { doBail("UNDER-ROTATED!"); return; }
    }

    int nTricks = (int)P.chain.size();
    double pts = P.chainPts;
    double airBonus = (P.airT > 0.4) ? std::floor(P.airT * 12.0) * 10.0 : 0.0;
    double total = pts + airBonus + P.grindPend;

    std::string names;
    for (int id : P.chain) { if (!names.empty()) names += " + "; names += TRICK_DEFS[id].name; }

    if (nTricks > 0 || P.grindPend >= 5) {
        int mult = std::min(8, 1 + g_chain);
        int gained = (int)(total * mult);
        g_score += gained;
        g_chain += std::max(1, nTricks);
        g_comboT = 3.5;
        g_bestChain = std::max(g_bestChain, g_chain);
        g_tricks += nTricks;
        addPopup(P.x, P.y + 4.5, "+" + std::to_string(gained), C_BYELL);
        setMsg(names + (mult > 1 ? "  x" + std::to_string(mult) : ""), C_BGREEN, 1.4);
        if (impact > 15) g_shake = 0.5;
    } else if (P.airT > 0.6) {
        setMsg("CLEAN LANDING", C_WHITE, 0.8);
    }
    for (int i = 0; i < 8; i++)
        addPart(P.x + rndR(-1.2, 1.2), P.y, rndR(-3, 3), rndR(1, 4), 0.4, '.', C_GRAY);

    P.airT = 0; P.active = T_NONE; P.trickT = 0; P.buffered = T_NONE;
    P.chain.clear(); P.chainPts = 0; P.grindPend = 0; P.rail = -1;
}

// --- main player physics step ------------------------------------------------
static void updatePlayer(double dt) {
    P.invuln = std::max(0.0, P.invuln - dt);
    int dir = 0;
    if (g_time - g_keyT[K_LEFT]  < 0.22) dir -= 1;
    if (g_time - g_keyT[K_RIGHT] < 0.22) dir += 1;
    if (dir) P.facing = dir;

    switch (P.st) {
    case P_RIDE: {
        // pushing / carve-brake turning
        if (dir != 0) {
            if (sgn(P.vx) == dir || std::fabs(P.vx) < 0.5) {
                P.vx += dir * 15.0 * dt;
                P.pushT += dt * (2 + std::fabs(P.vx));
            } else {
                P.vx *= (1.0 - 2.6 * dt);          // carving against motion = brake/turn
            }
        }
        // slope gravity (dh/dx > 0 uphill to the right slows rightward motion)
        double s = slopeAt(P.x);
        P.vx += -GRAV * s * 0.9 * dt;
        // rolling friction + soft top-speed drag
        P.vx -= P.vx * 0.5 * dt;
        if (std::fabs(P.vx) > 20) P.vx *= (1.0 - 0.9 * dt);
        if (std::fabs(P.vx) < 0.08 && dir == 0) P.vx = 0;
        P.vx = clampd(P.vx, -24, 24);

        // crouch charge for the ollie
        if (g_time - g_keyT[K_DOWN] < 0.22) P.crouch = clampd(P.crouch + dt * 1.4, 0, 1);
        else P.crouch = std::max(0.0, P.crouch - dt * 3);

        double nx = P.x + P.vx * dt;
        double ng = groundAt(nx);
        if (ng < P.y - 0.03 && P.prevSlope > 0.3 && std::fabs(P.vx) > 5) {
            // launched off a lip/crest: convert slope*speed into vertical velocity
            P.x = nx; P.st = P_AIR; P.airT = 0;
            P.vy = P.prevSlope * P.vx * 0.95;
        } else {
            P.x = nx; P.y = ng;
        }
        P.prevSlope = slopeAt(P.x);
        if (P.x < 2)     { P.x = 2;     P.vx =  std::fabs(P.vx) * 0.3; }
        if (P.x > WW-2)  { P.x = WW-2;  P.vx = -std::fabs(P.vx) * 0.3; }
        checkObstacles();
        break;
    }
    case P_AIR: {
        P.airT += dt;
        P.vy -= GRAV * dt;
        if (dir != 0) P.vx += dir * 4.5 * dt;     // light air control
        P.vx = clampd(P.vx, -24, 24);

        // trick rotation bookkeeping
        if (P.active != T_NONE) {
            P.trickT += dt;
            if (P.trickT >= TRICK_DEFS[P.active].dur) {
                P.chain.push_back(P.active);
                P.chainPts += TRICK_DEFS[P.active].pts;
                P.active = P.buffered;             // chained trick starts instantly
                P.buffered = T_NONE;
                P.trickT = 0;
            }
        }
        double py = P.y;
        P.x += P.vx * dt; P.y += P.vy * dt;
        if (P.x < 2)    { P.x = 2;    P.vx =  std::fabs(P.vx) * 0.3; }
        if (P.x > WW-2) { P.x = WW-2; P.vx = -std::fabs(P.vx) * 0.3; }

        // rail catch: falling across a rail with a level board
        if (P.vy < 0 && P.active == T_NONE) {
            for (int i = 0; i < (int)g_rails.size(); i++) {
                const Rail& r = g_rails[i];
                if (P.x >= r.x1 && P.x <= r.x2) {
                    double ry = railY(r, P.x);
                    if (py >= ry - 0.05 && P.y <= ry + 0.3) {
                        P.st = P_GRIND; P.rail = i; P.y = ry; P.vy = 0;
                        P.grindPend = 0; P.airT = 0;
                        setMsg("GRIND!", C_BCYAN, 0.7);
                        break;
                    }
                }
            }
        }
        // ground touchdown
        if (P.st == P_AIR && P.y <= groundAt(P.x) && P.vy <= 0) evalLanding();
        if (P.st == P_AIR) checkObstacles();
        break;
    }
    case P_GRIND: {
        const Rail& r = g_rails[P.rail];
        double rs = (r.y2 - r.y1) / (r.x2 - r.x1);
        P.vx += -GRAV * rs * 0.6 * dt;             // rail slope gravity
        P.vx -= P.vx * 0.22 * dt;                  // low rail friction
        if (dir != 0) P.vx += dir * 2.0 * dt;
        P.x += P.vx * dt;
        P.y = railY(r, clampd(P.x, r.x1, r.x2));
        P.grindPend += 45.0 * dt;                  // rail points accrue while grinding
        P.sparkT -= dt;
        if (P.sparkT <= 0 && std::fabs(P.vx) > 1) {
            P.sparkT = 0.03;
            addPart(P.x - sgn(P.vx) * 0.8, P.y - 0.3,
                    -sgn(P.vx) * rndR(1, 4), rndR(0.5, 3), 0.35,
                    rnd() < 0.5 ? '*' : '+', rnd() < 0.5 ? C_BYELL : C_ORANGE);
        }
        if (P.x < r.x1 || P.x > r.x2) {            // ran off the end of the rail
            P.st = P_AIR; P.rail = -1; P.airT = 0;
            P.vy = rs * P.vx * 0.8 + 1.5;
        }
        break;
    }
    case P_BAIL: {
        P.bailT -= dt;
        P.bailSpin += dt * 11;
        P.vx *= (1.0 - 2.5 * dt);
        P.x += P.vx * dt;
        P.y = groundAt(P.x);
        if (P.bailT <= 0) {
            P.st = P_RIDE; P.vx = 0; P.invuln = 1.2; P.crouch = 0;
            setMsg("GET UP...", C_GRAY, 0.9);
        }
        break;
    }
    }
    g_topSpeed = std::max(g_topSpeed, std::fabs(P.vx));
}

// --- particles / popups / loose boards ---------------------------------------
static void updateFX(double dt) {
    for (auto& p : g_parts) {
        p.x += p.vx * dt; p.y += p.vy * dt;
        p.vy -= 14.0 * dt;
        p.life -= dt;
    }
    g_parts.erase(std::remove_if(g_parts.begin(), g_parts.end(),
                    [](const Particle& p) { return p.life <= 0; }), g_parts.end());
    for (auto& p : g_pops) { p.y += 2.0 * dt; p.life -= dt; }
    g_pops.erase(std::remove_if(g_pops.begin(), g_pops.end(),
                    [](const Popup& p) { return p.life <= 0; }), g_pops.end());
    for (auto& b : g_boards) {
        b.x += b.vx * dt; b.y += b.vy * dt;
        b.vy -= GRAV * dt; b.ang += b.av * dt;
        double g = groundAt(b.x);
        if (b.y < g) { b.y = g; b.vy *= -0.4; b.vx *= 0.7; b.av *= 0.6; }
    }
    g_boards.erase(std::remove_if(g_boards.begin(), g_boards.end(),
                    [](const LooseBoard&) { return false; }), g_boards.end());
    if (g_boards.size() > 4) g_boards.erase(g_boards.begin());
    g_msgT = std::max(0.0, g_msgT - dt);
    g_shake = std::max(0.0, g_shake - dt * 2.2);
}

// --- [7] CAMERA: smoothed follow with look-ahead and clamping ---------------
// ----------------------------------------------------------------------------
// [7] CAMERA — smoothed follow-cam. Lags behind the rider, looks ahead in the
// direction of travel, and shakes on bails. The vertical target trails the
// player so big airs stay framed.
// ----------------------------------------------------------------------------
static void updateCamera(double dt) {
    double look = P.facing * clampd(std::fabs(P.vx) * 0.35, 0, 6);
    double tx = P.x - g_sw * 0.45 + look;
    double ty = P.y - g_sh * 0.52;
    g_camX += (tx - g_camX) * std::min(1.0, dt * 3.5);
    g_camY += (ty - g_camY) * std::min(1.0, dt * 2.2);
    g_camX = clampd(g_camX, 0, std::max(0.0, (double)(WW - g_sw)));
    g_camY = clampd(g_camY, 0, std::max(0.0, (double)(WH - g_sh)));
}

// --- input -------------------------------------------------------------------
static void handleInput() {
    int k;
    while ((k = term::pollKey()) != K_NONE) {
        if (k > 0 && k < 16) g_keyT[k] = g_time;
        switch (g_state) {
        case G_TITLE:
            if (k == K_CONFIRM || k == K_JUMP) startRun();
            else if (k == K_RESTART) startRun();
            break;
        case G_PLAY:
            if (k == K_PAUSE) g_paused = !g_paused;
            else if (k == K_RESTART) startRun();
            else if (k == K_TITLE) g_state = G_TITLE;
            else if (!g_paused) {
                if (k == K_JUMP || k == K_UP) doJump();
                else if (k == K_KICK)  doTrick(T_KICK);
                else if (k == K_HEEL)  doTrick(T_HEEL);
                else if (k == K_SPIN)  doTrick(T_SPIN);
                else if (k == K_SHUV)  doTrick(T_SHUV);
                else if (k == K_GRAB)  doTrick(T_GRAB);
            }
            break;
        case G_OVER:
            if (k == K_RESTART || k == K_CONFIRM) startRun();
            else if (k == K_TITLE) g_state = G_TITLE;
            break;
        }
    }
}

static void updatePlay(double dt) {
    g_timer -= dt;
    if (g_timer <= 0) {
        g_timer = 0; g_state = G_OVER;
        setMsg("SESSION OVER", C_BYELL, 2.0);
        return;
    }
    updatePlayer(dt);
    if (g_comboT > 0) {
        g_comboT -= dt;
        if (g_comboT <= 0 && g_chain > 0) {
            g_chain = 0;
            addPopup(P.x, P.y + 3, "combo lost", C_GRAY);
        }
    }
    updateCamera(dt);
}

// ============================================================================
// [8] RENDERING
// ----------------------------------------------------------------------------
// Everything draws into the char grid, back to front:
//   sky gradient + sun + clouds + gulls  ->  ocean with waves + sailboat
//   ->  background pier promenade (parallax 0.45: deck, railing, string
//       lights, sign, palms, benches, NPC walkers)  ->  foreground park
//       (heightmap terrain, rails, props, skater)  ->  FX  ->  HUD.
// ============================================================================

static const double HORIZON = 26.0;   // top of the ocean band
static const double SEA_BOT = 16.5;   // ocean meets the pier deck
static const double DECK_Y  = 16.0;   // promenade deck surface (NPC feet)
static const double RAIL_Y  = 18.0;   // promenade railing top

static double g_rox = 0, g_roy = 0;   // effective camera incl. shake

static int sxOf(double wx) { return (int)std::lround(wx - g_rox); }
static int syOf(double wy) { return g_sh - 1 - (int)std::lround(wy - g_roy); }
static void putW(double wx, double wy, char c, int col) {
    g_grid.put(sxOf(wx), syOf(wy), c, col);
}
static void textW(double wx, double wy, const std::string& s, int col) {
    g_grid.text(sxOf(wx) - (int)s.size() / 2, syOf(wy), s, col);
}
// parallax helper: screen x of a background object at world x, factor p
static int parX(double wx, double p) {
    double span = (double)g_sw + 24.0;
    double sx = std::fmod(wx - g_rox * p + 12.0, span);
    if (sx < 0) sx += span;
    return (int)std::lround(sx) - 12;
}
static char mirr(char c) {
    switch (c) {
        case '/': return '\\';  case '\\': return '/';
        case '(': return ')';  case ')': return '(';
        case '<': return '>';  case '>': return '<';
        case '[': return ']';  case ']': return '[';
        default: return c;
    }
}

// --- sky / sun / clouds / gulls ----------------------------------------------
static void drawSky() {
    for (int y = 0; y < g_sh; y++) {
        double wy = g_roy + (g_sh - 1 - y);
        int col;
        if (wy >= 34) col = C_SKY_TOP;
        else if (wy >= 30) col = C_SKY_MID;
        else if (wy >= HORIZON + 1.5) col = C_SKY_LOW;
        else if (wy >= HORIZON) col = C_SKY_GLOW;
        else continue;                       // below: sea / pier / park cover it
        g_grid.hline(0, y, g_sw, ' ', col);
    }
    // setting sun (parallax ~0: effectively at infinity), half-kiss the horizon
    int scx = (int)(g_sw * 0.74), scy = syOf(27.5);
    for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > 5) continue;
            g_grid.put(scx + dx, scy + dy, (d2 <= 2) ? 'O' : '*',
                       (d2 <= 2) ? C_BYELL : C_ORANGE);
        }
    // clouds
    for (double c : g_clouds) {
        int cx = parX(c, 0.15);
        int cy = syOf(29.0 + std::sin(c) * 0.8);
        g_grid.text(cx - 2, cy, ".oOo.", C_BWHITE);
    }
    // gulls
    for (auto& b : g_gulls) {
        int gx = parX(b.x, 0.3);
        int gy = syOf(b.y);
        if ((int)b.ph % 2 == 0) g_grid.text(gx - 1, gy, "\\_/", C_BWHITE);
        else                    g_grid.text(gx - 1, gy, " ~ ", C_BWHITE);
    }
}

// --- ocean + sailboat ---------------------------------------------------------
static void drawSea() {
    int y0 = syOf(HORIZON - 0.4), y1 = syOf(SEA_BOT);
    for (int y = y0; y <= y1; y++) {
        if (y < 0 || y >= g_sh) continue;
        double wy = g_roy + (g_sh - 1 - y);
        g_grid.hline(0, y, g_sw, ' ', C_SEA_BG);
        for (int x = 0; x < g_sw; x++) {
            double bx = x + g_rox * 0.25;
            double v = std::sin(bx * 0.9 + wy * 2.3 + g_time * 1.7)
                     + std::sin(bx * 0.37 - g_time * 1.1 + wy);
            char c = 0; int col = C_SEA_BG;
            if (v > 1.15)       { c = '~'; col = C_WAVE_C; }
            else if (v > 0.35)  { c = '~'; col = C_WAVE_A; }
            else if (v > -0.5)  { c = '.'; col = C_WAVE_B; }
            if (c && (int)(bx * 0.5 + wy + g_time * 3) % 19 == 0) {
                c = '*'; col = C_SEA_GLIT;   // sun glints
            }
            if (c) g_grid.put(x, y, c, col);
        }
    }
    // sailboat
    int bx = parX(g_boatX, 0.25);
    int by = syOf(21.0);
    g_grid.put(bx,     by,     '\\', C_WHITE);
    g_grid.put(bx + 1, by,     '_',  C_WHITE);
    g_grid.put(bx + 2, by,     '/',  C_WHITE);
    g_grid.put(bx + 1, by - 1, '|',  C_BWHITE);
    g_grid.put(bx + 2, by - 1, '>',  C_BWHITE);
    g_grid.put(bx + 1, by - 2, '|',  C_BWHITE);
}

// --- background pier promenade (parallax 0.45) --------------------------------
static void drawPier() {
    int deckR = syOf(DECK_Y);       // deck surface row (NPC feet stand here)
    int railR = syOf(RAIL_Y);       // railing top row
    // 1) dark substructure below the deck, down to where terrain takes over
    for (int y = deckR + 1; y < g_sh; y++)
        g_grid.hline(0, y, g_sw, ' ', C_DIRT);
    for (int x = 0; x < g_sw; x++) {
        double bx = x + g_rox * 0.45;
        if ((int)bx % 10 == 0)                       // support pylons
            for (int y = deckR + 1; y <= deckR + 7 && y < g_sh; y++)
                g_grid.put(x, y, '|', C_GRAY);
    }
    // 2) deck planks
    for (int x = 0; x < g_sw; x++) {
        double bx = x + g_rox * 0.45;
        g_grid.put(x, deckR, ((int)bx % 4 == 0) ? '=' : '-', C_ORANGE);
    }
    // 3) railing + posts
    g_grid.hline(0, railR, g_sw, '-', C_BWHITE);
    for (int x = 0; x < g_sw; x++) {
        double bx = x + g_rox * 0.45;
        if ((int)bx % 7 == 0 && deckR - 1 >= 0) g_grid.put(x, deckR - 1, '|', C_GRAY);
    }
    // 4) string lights on poles every 30 bg-units
    for (int x = 0; x < g_sw; x++) {
        double bx = x + g_rox * 0.45;
        double local = std::fmod(bx, 30.0);
        if (local < 0) local += 30.0;
        if (local < 1.0) {
            for (int y = deckR - 4; y <= deckR - 1; y++)
                if (y >= 0) g_grid.put(x, y, '|', C_GRAY);
        } else {
            double sag = std::sin(local / 30.0 * M_PI) * 1.8;
            int row = deckR - 4 + (int)std::lround(sag);
            if ((int)bx % 3 == 0 && row >= 0)
                g_grid.put(x, row, '*', ((int)bx / 3) % 2 ? C_BYELL : C_ORANGE);
        }
    }
    // 5) the boardwalk sign
    int sgx = parX(172.0, 0.45);
    if (sgx > -20 && sgx < g_sw + 20) {
        int sy = deckR - 9;
        if (sy >= 0) {
            std::string st = " BOARDWALK '96 ";
            g_grid.text(sgx - 8, sy,     "+" + std::string(15, '-') + "+", C_ORANGE);
            g_grid.text(sgx - 8, sy + 1, "|" + st + "|", C_BYELL);
            g_grid.text(sgx - 8, sy + 2, "+" + std::string(15, '-') + "+", C_ORANGE);
            for (int y = sy + 3; y < deckR; y++) {   // sign posts
                g_grid.put(sgx - 8, y, '|', C_GRAY);
                g_grid.put(sgx + 8, y, '|', C_GRAY);
            }
        }
    }
    // 6) palms
    for (double pxw : g_palms) {
        int px = parX(pxw, 0.45);
        if (px < -4 || px > g_sw + 4) continue;
        int L = deckR - 7;                     // frond row
        if (L >= 0) {
            g_grid.put(px - 2, L, '\\', C_BGREEN);
            g_grid.put(px - 1, L, '\\', C_BGREEN);
            g_grid.put(px,     L, '_',  C_BGREEN);
            g_grid.put(px + 1, L, '/',  C_BGREEN);
            g_grid.put(px + 2, L, '/',  C_BGREEN);
        }
        for (int y = deckR - 6; y <= deckR - 1; y++)
            if (y >= 0) g_grid.put(px, y, '|', C_YELLOW);
    }
    // 7) promenade benches
    for (double b : g_benches) {
        int sx = parX(b, 0.45);
        if (sx < -3 || sx > g_sw + 3) continue;
        g_grid.hline(sx - 1, deckR - 1, 3, '=', C_YELLOW);
        g_grid.put(sx - 1, deckR, '|', C_YELLOW);
        g_grid.put(sx + 1, deckR, '|', C_YELLOW);
    }
    // 8) NPC walkers (drawn last: they stand in front of the railing)
    for (auto& n : g_npcs) {
        int nx = parX(n.x, 0.45);
        if (nx < -3 || nx > g_sw + 3) continue;
        int fr = ((int)n.phase) % 2;
        int lean = (n.kind == 1) ? n.dir : 0;   // joggers lean into it
        g_grid.put(nx + lean, deckR - 3, 'o', C_BWHITE);
        g_grid.put(nx,        deckR - 2, '|', n.col);
        if (fr == 0) {
            g_grid.put(nx - 1, deckR - 1, '/', C_BBLUE);
            g_grid.put(nx + 1, deckR - 1, '\\', C_BBLUE);
        } else {
            g_grid.put(nx - 1, deckR - 1, '\\', C_BBLUE);
            g_grid.put(nx + 1, deckR - 1, '/', C_BBLUE);
        }
    }
}

// --- foreground park terrain ---------------------------------------------------
static void drawTerrain() {
    for (int x = 0; x < g_sw; x++) {
        double wx = g_rox + x;
        if (wx < 0 || wx > WW) continue;
        double h = groundAt(wx);
        int r = syOf(h);
        double s = slopeAt(wx);
        char surf = (s > 0.35) ? '/' : (s < -0.35) ? '\\' : '_';
        if (r >= 0 && r < g_sh) g_grid.put(x, r, surf, C_BWHITE);
        for (int yy = r + 1; yy < g_sh; yy++) {
            // scattered speckle (sin-hash noise, not a regular grid pattern)
            double hv = std::sin(wx * 12.9898 + yy * 78.233) * 43758.5453;
            double h = hv - std::floor(hv);
            char c = (h < 0.035) ? ':' : (h < 0.065) ? '.' : ' ';
            g_grid.put(x, yy, c, (c == ' ') ? C_DIRT : C_DIRT2);
        }
    }
}

// --- rails ---------------------------------------------------------------------
static void drawRails() {
    for (int i = 0; i < (int)g_rails.size(); i++) {
        const Rail& r = g_rails[i];
        int col = (P.st == P_GRIND && P.rail == i) ? C_BYELL : C_BCYAN;
        for (double wx = r.x1; wx <= r.x2 + 0.01; wx += 0.4)
            putW(wx, railY(r, wx), '=', col);
        for (double wx = r.x1 + 1; wx < r.x2; wx += 4) {   // support posts
            int y0 = syOf(railY(r, wx)), y1 = syOf(groundAt(wx));
            for (int yy = y0 + 1; yy < y1; yy++)
                g_grid.put(sxOf(wx), yy, '|', C_GRAY);
        }
    }
}

// --- crashable props -------------------------------------------------------------
static void drawObstacles() {
    for (auto& o : g_obs) {
        int r = syOf(groundAt(o.x));       // ground surface row
        int cx = sxOf(o.x);
        switch (o.kind) {
        case 0: // bench
            g_grid.hline(cx - 2, r - 1, 5, '=', C_ORANGE);
            g_grid.put(cx - 2, r, '|', C_ORANGE);
            g_grid.put(cx + 2, r, '|', C_ORANGE);
            g_grid.put(cx - 2, r - 2, '|', C_ORANGE);   // backrest
            break;
        case 1: // trash can
            g_grid.fill(cx - 1, r - 2, 2, 2, '#', C_GRAY);
            g_grid.put(cx - 1, r - 3, '_', C_BWHITE);
            g_grid.put(cx,     r - 3, '_', C_BWHITE);
            break;
        case 2: // hydrant
            g_grid.put(cx,     r - 1, 'o',  C_BRED);
            g_grid.put(cx - 1, r,     '/',  C_BRED);
            g_grid.put(cx,     r,     '|',  C_BRED);
            g_grid.put(cx + 1, r,     '\\', C_BRED);
            break;
        case 3: // lamp post
            for (int yy = r - 1; yy >= r - 4; yy--) g_grid.put(cx, yy, '|', C_GRAY);
            g_grid.put(cx,     r - 5, '*', C_BYELL);
            g_grid.put(cx - 1, r - 5, '.', C_YELLOW);
            g_grid.put(cx + 1, r - 5, '.', C_YELLOW);
            g_grid.put(cx,     r - 6, '.', C_YELLOW);
            break;
        }
    }
}

// --- tumbling loose boards (bail feedback) ---------------------------------------
static void drawLooseBoards() {
    for (auto& b : g_boards) {
        int cx = sxOf(b.x), cy = syOf(b.y);
        double a = std::fabs(std::fmod(b.ang, M_PI));
        for (double t = -1.8; t <= 1.81; t += 0.3) {
            double dx = t * std::cos(b.ang), dy = t * std::sin(b.ang) * 0.55;
            char c = '_';
            if (a > 0.42 && a < 1.15)      c = '/';
            else if (a > 2.0 && a < 2.72)  c = '\\';
            else if (a >= 1.15)            c = '|';
            g_grid.put(cx + (int)std::lround(dx), cy - (int)std::lround(dy), c, C_ORANGE);
        }
    }
}

// --- particles + score popups -------------------------------------------------------
static void drawFX() {
    for (auto& p : g_parts) putW(p.x, p.y, p.c, p.col);
    for (auto& p : g_pops)  textW(p.x, p.y, p.s, p.col);
}

// --- the skateboarder ------------------------------------------------------------------
// Pose-based sprite. dx = cells toward facing, dy = rows above the board deck.
// The board is rasterized separately so it can flip / shuv / foreshorten
// independently of the rider (trick animation).
static void drawPlayer() {
    if (g_state == G_TITLE) return;
    int sx0 = sxOf(P.x);
    int rB = syOf(P.y + 0.75);              // board deck row
    int f = P.facing;
    auto pput = [&](int dx, int dy, char c, int col) {
        g_grid.put(sx0 + (f == 1 ? dx : -dx), rB - dy, f == 1 ? c : mirr(c), col);
    };
    bool vis = !(P.invuln > 0 && ((int)(g_time * 12) % 2 == 0));   // invuln blink

    // --- pick pose + animation params from state
    double boardAng = 0, boardSquash = 1, riderSquash = 1;
    int pose = 0;   // 0 ride 1 push 2 crouch 3 air 4 grind 5 bail 6 grab 7 spin
    if (P.st == P_BAIL) pose = 5;
    else if (P.st == P_GRIND) pose = 4;
    else if (P.st == P_AIR) {
        double ph = (P.active != T_NONE)
                    ? clampd(P.trickT / TRICK_DEFS[P.active].dur, 0, 1) : 0;
        switch (P.active) {
        case T_KICK: boardAng =  ph * 2 * M_PI; pose = 3; break;
        case T_HEEL: boardAng = -ph * 2 * M_PI; pose = 3; break;
        case T_SPIN: riderSquash = boardSquash =
                        std::max(0.35, std::fabs(std::cos(ph * 2 * M_PI)));
                    pose = 7; break;
        case T_SHUV: boardSquash = std::max(0.15, std::fabs(std::cos(ph * 2 * M_PI)));
                    pose = 3; break;
        case T_GRAB: pose = 6; break;
        default:     pose = 3; break;
        }
    }
    else if (P.crouch > 0.05) pose = 2;
    else if (std::fabs(P.vx) > 1 &&
             (g_time - g_keyT[K_LEFT] < 0.22 || g_time - g_keyT[K_RIGHT] < 0.22))
        pose = 1;

    // --- board (rasterized, rotatable, foreshorten-able)
    if (pose != 5) {                          // on bail the board is already loose
        for (double t = -2.2; t <= 2.21; t += 0.22) {
            double dx = t * std::cos(boardAng) * boardSquash;
            double dy = t * std::sin(boardAng) * 0.55;
            char c;
            double a = std::fabs(std::fmod(boardAng, M_PI));
            if (a < 0.42 || a > M_PI - 0.42) {         // flat: kicktails up at the ends
                c = '_';
                if (std::fabs(t) > 1.65) c = (t > 0) ? '/' : '\\';
            }
            else if (a < 1.15) c = '/';
            else if (a < 2.0)  c = '\\';
            else               c = '|';
            if (f == -1) c = mirr(c);
            g_grid.put(sx0 + (int)std::lround(f * dx),
                       rB - (int)std::lround(dy), c, C_ORANGE);
        }
        if (std::fabs(std::sin(boardAng)) < 0.35 && boardSquash > 0.6) {  // wheels
            int wo = (int)std::lround(1.2 * boardSquash);
            g_grid.put(sx0 - wo * f, rB + 1, 'o', C_GRAY);
            g_grid.put(sx0 + wo * f, rB + 1, 'o', C_GRAY);
        }
    }
    if (!vis) return;                          // blink frame: board only

    // --- rider poses
    switch (pose) {
    case 0: // cruise
        pput(0, 3, 'o', C_BWHITE);
        pput(-1, 2, '\\', C_BWHITE); pput(0, 2, '|', C_BCYAN); pput(1, 2, '/', C_BWHITE);
        pput(-1, 1, '/', C_BBLUE);   pput(1, 1, '\\', C_BBLUE);
        break;
    case 1: { // pushing (leg cycle)
        int fr = ((int)(P.pushT * 1.5)) % 2;
        pput(0, 3, 'o', C_BWHITE);
        pput(-1, 2, '\\', C_BWHITE); pput(0, 2, '|', C_BCYAN); pput(1, 2, '/', C_BWHITE);
        if (fr == 0) { pput(-2, 1, '\\', C_BBLUE); pput(1, 1, '|', C_BBLUE); }
        else         { pput(-1, 1, '/', C_BBLUE);  pput(1, 1, '\\', C_BBLUE); }
        break;
    }
    case 2: // crouch / charge
        pput(0, 2, 'o', C_BWHITE); pput(-1, 2, '\\', C_BWHITE); pput(1, 2, '/', C_BWHITE);
        pput(0, 1, '|', C_BCYAN);  pput(-1, 1, '/', C_BBLUE);    pput(1, 1, '\\', C_BBLUE);
        break;
    case 3: // air tuck
        pput(0, 3, 'o', C_BWHITE);
        pput(-1, 2, '\\', C_BWHITE); pput(0, 2, '|', C_BCYAN); pput(1, 2, '/', C_BWHITE);
        pput(-1, 1, '|', C_BBLUE);   pput(1, 1, '|', C_BBLUE);
        break;
    case 4: // grind: balance, arms straight out
        pput(0, 3, 'o', C_BWHITE);
        pput(-2, 2, '-', C_BWHITE); pput(0, 2, '|', C_BCYAN); pput(2, 2, '-', C_BWHITE);
        pput(0, 1, '|', C_BBLUE);
        break;
    case 5: { // bail: tumbling star + head
        for (int k = 0; k < 4; k++) {
            double ang = P.bailSpin + k * M_PI / 2;
            int dx = (int)std::lround(std::cos(ang) * 1.7 * f);
            int dy = (int)std::lround(std::sin(ang) * 1.1);
            g_grid.put(sx0 + dx, rB - 2 + dy, (k % 2) ? '*' : '+',
                       (k % 2) ? C_BYELL : C_BWHITE);
        }
        g_grid.put(sx0, rB - 2, 'o', C_BWHITE);
        break;
    }
    case 6: // indy grab: reach down and grab the board
        pput(0, 3, 'o', C_BWHITE);
        pput(-1, 2, '/', C_BWHITE); pput(0, 2, '|', C_BCYAN); pput(1, 2, '\\', C_BWHITE);
        pput(2, 1, '\\', C_BWHITE);
        pput(-1, 1, '|', C_BBLUE);  pput(1, 1, '|', C_BBLUE);
        break;
    case 7: { // 360 spin: whole body foreshortens, arms straight out
        int aw = (int)std::lround(2.0 * riderSquash);
        pput(0, 3, 'o', C_BWHITE);
        pput(-aw, 2, '-', C_BWHITE); pput(0, 2, '|', C_BCYAN); pput(aw, 2, '-', C_BWHITE);
        pput(0, 1, '|', C_BBLUE);
        break;
    }
    }

    // --- charge meter while crouching
    if (P.st == P_RIDE && P.crouch > 0.03) {
        int bx = sx0 - 4, by = rB - 5;
        int n = (int)std::lround(P.crouch * 8);
        g_grid.put(bx - 1, by, '[', C_GRAY);
        g_grid.hline(bx, by, 8, '.', C_GRAY);
        if (n > 0) g_grid.hline(bx, by, n, '#', P.crouch >= 1 ? C_BRED : C_BYELL);
        g_grid.put(bx + 8, by, ']', C_GRAY);
    }
    // --- live grind meter
    if (P.st == P_GRIND && P.grindPend >= 5)
        g_grid.text(sx0 + 3, rB - 4, "+" + fmt("%.0f", P.grindPend), C_BCYAN);
}

// --- HUD -------------------------------------------------------------------------
static void drawHUD() {
    // score (top-left)
    g_grid.text(1, 0, "SCORE " + fmt("%d", (int)g_score), C_BYELL);
    // timer (top-right)
    int t = (int)std::ceil(g_timer);
    std::string ts = fmt("%d:%02d", t / 60, t % 60);
    g_grid.text(g_sw - 6 - (int)ts.size(), 0, "TIME " + ts,
                (t <= 10) ? C_BRED : C_BWHITE);
    // chain + decay bar (row 2)
    if (g_chain > 0) {
        std::string cb = fmt("CHAIN %d  x%d  ", g_chain, std::min(8, 1 + g_chain));
        g_grid.text(1, 1, cb, C_BMAG);
        int bx = 1 + (int)cb.size();
        int filled = clampi((int)std::lround(10.0 * g_comboT / 3.5), 0, 10);
        for (int i = 0; i < 10; i++)
            g_grid.put(bx + i, 1, (i < filled) ? '#' : '.',
                       (i < filled) ? C_BMAG : C_GRAY);
    }
    // speed (bottom-left)
    int mph = (int)(std::fabs(P.vx) * 1.6);
    std::string sb = fmt("SPD %2d MPH ", mph);
    g_grid.text(1, g_sh - 1, sb, C_BCYAN);
    int bx = 1 + (int)sb.size();
    int n = clampi((int)(std::fabs(P.vx) / 24 * 12), 0, 12);
    for (int i = 0; i < 12; i++)
        g_grid.put(bx + i, g_sh - 1, (i < n) ? '>' : '-', (i < n) ? C_BCYAN : C_GRAY);
    // controls hint (bottom-right)
    std::string hint = "<> PUSH  S CHARGE  SPACE OLLIE  K/H/Z/X/G TRICKS  P PAUSE  R RESET  Q TITLE";
    if ((int)hint.size() < g_sw - 2)
        g_grid.text(g_sw - 2 - (int)hint.size(), g_sh - 1, hint, C_GRAY);
    // transient centre message (trick feedback, warnings...)
    if (g_msgT > 0) g_grid.textC(g_sw / 2, g_sh / 3, g_msg, g_msgCol);
}

static void drawTitle();      // defined in section [9]
static void drawGameOver();   // defined in section [9]

// --- frame assembly -------------------------------------------------------------------
static void render() {
    g_grid.clear();
    g_rox = g_camX + std::sin(g_time * 67.0) * g_shake * 1.2;
    g_roy = g_camY + std::cos(g_time * 53.0) * g_shake * 0.6;
    drawSky();
    drawSea();
    drawPier();
    drawTerrain();
    drawRails();
    drawObstacles();
    drawLooseBoards();
    drawFX();
    drawPlayer();
    if (g_state != G_TITLE) drawHUD();
    if (g_state == G_TITLE) drawTitle();          // defined in section [9]
    else if (g_state == G_OVER) drawGameOver();   // defined in section [9]
    if (g_state == G_PLAY && g_paused) {
        int bw = 40, bh = 5;
        int bx = g_sw / 2 - bw / 2, by = g_sh / 2 - bh / 2;
        g_grid.fill(bx, by, bw, bh, ' ', C_PANEL_BG);
        g_grid.box(bx, by, bw, bh, C_BCYAN);
        g_grid.textC(g_sw / 2, by + 1, "PAUSED", C_BWHITE);
        g_grid.textC(g_sw / 2, by + 2, "P resume · R restart · Q title", C_GRAY);
    }
    g_grid.flush();
}

// ============================================================================
// [9] SCREENS + MAIN LOOP
// ----------------------------------------------------------------------------
// Title screen (attract mode: the park drifts by behind the logo), the
// game-over / restart flow, and the frame loop: poll input -> step the
// simulation -> render one flicker-free ANSI frame at ~60 FPS.
// ============================================================================

static void drawTitle() {
    int cx = g_sw / 2;
    int top = std::max(2, g_sh / 2 - 7);
    // sparkle field (deterministic positions so it doesn't strobe)
    for (int i = 0; i < 40; i++) {
        int x = (i * 37 + 11) % g_sw;
        int y = (i * 23 + 5) % std::max(1, top - 1);
        if (((int)(g_time * 3) + i) % 4 == 0)
            g_grid.put(x, y, (i % 3) ? '.' : '*', C_BWHITE);
    }
    // logo box floats over the drifting attract-mode park
    int bw = std::min(44, g_sw - 2);
    int lx = std::max(0, cx - bw / 2);
    g_grid.fill(lx, top, bw, 6, ' ', C_PANEL_BG);
    g_grid.box(lx, top, bw, 6, C_ORANGE);
    g_grid.textC(cx, top + 1, "B O A R D W A L K", C_BYELL);
    g_grid.textC(cx, top + 2, "' 9 6", C_ORANGE);
    g_grid.textC(cx, top + 3, "a late-90s california boardwalk session", C_BCYAN);
    g_grid.textC(cx, top + 4, "one file . no assets . pure C++17 + ANSI", C_GRAY);
    // blinking drop-in prompt
    if (((int)(g_time * 2)) % 2 == 0)
        g_grid.textC(cx, top + 7, ">> PRESS SPACE TO DROP IN <<", C_BWHITE);
    // controls
    int cy = std::max(top + 9, g_sh - 6);
    g_grid.textC(cx, cy,     "<> / AD  push & turn         SPACE  ollie", C_GRAY);
    g_grid.textC(cx, cy + 1, "S (hold)  charge the ollie  K/H/Z/X/G  kick/heel/360/shuv/grab", C_GRAY);
    g_grid.textC(cx, cy + 2, "SPACE on a rail pops off    P pause   R restart   ESC/Q title", C_GRAY);
    g_grid.textC(cx, cy + 3, "land tricks clean to chain combos — bail and the chain is gone!", C_BMAG);
}

static void drawGameOver() {
    int cx = g_sw / 2;
    int bw = std::min(46, g_sw - 2), bh = 13;
    int bx = std::max(0, cx - bw / 2);
    int by = std::max(1, g_sh / 2 - bh / 2 - 1);
    g_grid.fill(bx, by, bw, bh, ' ', C_PANEL_BG);
    g_grid.box(bx, by, bw, bh, C_BRED);
    g_grid.textC(cx, by + 1, "*  S E S S I O N   O V E R  *", C_BRED);
    g_grid.hline(bx + 2, by + 2, bw - 4, '-', C_GRAY);
    int mph = (int)(g_topSpeed * 1.6);
    int vx0 = bx + 4, vr0 = bx + bw - 13;
    g_grid.text(vx0, by + 3, "FINAL SCORE", C_BWHITE);
    g_grid.text(vr0, by + 3, fmt("%d", (int)g_score), C_BYELL);
    g_grid.text(vx0, by + 4, "BEST CHAIN", C_BWHITE);
    g_grid.text(vr0, by + 4, fmt("x%d", std::min(8, 1 + g_bestChain)), C_BMAG);
    g_grid.text(vx0, by + 5, "TRICKS LANDED", C_BWHITE);
    g_grid.text(vr0, by + 5, fmt("%d", g_tricks), C_BCYAN);
    g_grid.text(vx0, by + 6, "TOP SPEED", C_BWHITE);
    g_grid.text(vr0, by + 6, fmt("%d MPH", mph), C_BCYAN);
    g_grid.text(vx0, by + 7, "BAILS", C_BWHITE);
    g_grid.text(vr0, by + 7, fmt("%d", g_bails), C_BRED);
    g_grid.hline(bx + 2, by + 8, bw - 4, '-', C_GRAY);
    std::string rank = (g_score >= 25000) ? "PIER MAGNATE"
                     : (g_score >= 12000) ? "LOCAL LEGEND"
                     : (g_score >= 6000)  ? "COPPER CREW"
                     : (g_score >= 2500)  ? "GROM MET"
                     :                     "PLANK PUSHER";
    g_grid.textC(cx, by + 9, "RANK: " + rank, C_BGREEN);
    g_grid.textC(cx, by + 10, "[R] RIDE AGAIN        [Q] TITLE", C_BYELL);
    g_grid.textC(cx, by + 11, "the pier closes at dusk — see you tomorrow", C_GRAY);
}

// ---------------------------------------------------------------------------
// main — frame loop: input -> simulation -> one ANSI frame, ~60 FPS
// ---------------------------------------------------------------------------
int main() {
    term::init();
    std::atexit(term::shutdown);            // restore the terminal, whatever happens
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
#ifdef _WIN32
    std::signal(SIGBREAK, onSignal);
#endif

    buildWorld();

    int w = 0, h = 0;
    term::size(w, h);
    if (w >= 60 && h >= 20) { g_sw = w; g_sh = h; }
    g_grid.resize(g_sw, g_sh);

    auto tPrev = std::chrono::steady_clock::now();
    while (g_running) {
        auto tNow = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(tNow - tPrev).count();
        tPrev = tNow;
        if (dt > 0.05) dt = 0.05;           // clamp (tab-out / debugger pauses)
        if (dt < 0) dt = 0;
        g_time += dt;

        // follow terminal resizes
        term::size(w, h);
        if (w >= 60 && h >= 20 && (w != g_sw || h != g_sh)) {
            g_sw = w; g_sh = h; g_grid.resize(w, h);
        }

        handleInput();

        if (g_state == G_TITLE) {
            // attract mode: slow ping-pong camera drift across the park
            double span = std::max(1.0, (double)WW - g_sw);
            double tri = std::fmod(g_time * 7.0, span * 2.0);
            g_camX = (tri < span) ? tri : span * 2.0 - tri;
            g_camY = 4.0;
        } else if (g_state == G_PLAY && !g_paused) {
            updatePlay(dt);
        }
        // FX + ambient life keep moving on every screen (title / game-over too)
        updateFX(dt);
        updateAmbient(dt, g_time);

        render();
        term::sleepMs(16);
    }
    return 0;
}

// ============================================================================
// KNOWN LIMITATIONS & WHAT TO IMPROVE NEXT
// ----------------------------------------------------------------------------
// Rendering
//  * ASCII/ANSI only: 1-cell resolution, no alpha or smoothing, and the
//    palette assumes a 256-color-capable terminal. Next step: an optional
//    SDL2 sprite backend sharing the exact same simulation core.
//  * Parallax is horizontal-only; the vertical camera shifts every layer
//    together, which is fine at low speeds but sells depth poorly on big airs.
// Simulation
//  * The rider is a point mass on a 1D heightmap: no wheel/suspension model,
//    no deck-angle dynamics, and no collision with props or NPCs (you skate
//    through bench backs and walkers). Rails are single 1D segments.
//  * Trick rotation is timer-based, not angular-velocity based; landings are
//    judged by completion percentage rather than actual rotation angle vs.
//    the landing slope, so a perfectly-timed kickflip onto a steep bank still
//    counts as clean.
//  * NPC walkers follow a fixed promenade loop and never react to the player.
//  * The camera is a smoothed 1D follow with fixed lag; no speed-based
//    look-ahead easing or zoom.
// Presentation
//  * No audio at all (terminal-only). Event hooks at land / bail / grind-start
//    would be trivial to add for a tiny beep sequencer or an ALSA layer.
//  * Scores are per-run only; nothing persists between sessions.
//  * Terminals below ~90x30 squeeze the HUD; resize handling assumes >= 60x20.
// ============================================================================