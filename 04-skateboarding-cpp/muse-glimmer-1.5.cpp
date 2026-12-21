// ============================================================================
//  GOLDEN STATE SKATEPARK '97
//  A late-90s California boardwalk skateboarding game in a single C++ file.
//
//  BUILD (no external libraries or assets required -- only a C++17 compiler):
//      g++ -std=c++17 -O2 -Wall -Wextra -o skateboarding skateboarding.cpp
//
//  RUN:
//      ./skateboarding              interactive game (needs a terminal >= 80x24)
//      ./skateboarding --demo 12    scripted showcase, prints frames to stdout
//      ./skateboarding --selftest   headless physics/scoring tests, exit 0 = pass
//      ./skateboarding --help       usage
//
//  CONTROLS:
//      LEFT / RIGHT  or  A / D      push (accelerate) / turn around
//      UP / W / SPACE               ollie (crouch, then pop)
//      DOWN / S                     grind (press while falling onto a rail)
//      J / Z                        kickflip            K / X  heelflip
//      L / C                        360 shove-it        I  melon grab
//      O                            indy grab (press again to release)
//      P                            pause               R  restart run
//      ENTER                        start / restart     Q / ESC  quit (ESC pauses in play)
//
//  THE IDEA: push around the park, ollie onto rails to grind, chain flips,
//  spins and grabs into combos, and land clean to bank the points. Land a
//  trick half-finished, land while still holding a grab, or clip a tourist
//  at speed and you bail -- three bails ends the run.
// ============================================================================

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#define SKATE_POSIX 1
#endif

namespace {

// ---------------------------------------------------------------------------
// 1. UTILITIES
// ---------------------------------------------------------------------------

constexpr double kPi = 3.14159265358979323846;

double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
double lerp(double a, double b, double t) { return a + (b - a) * t; }
double signd(double v) { return (v < 0.0) ? -1.0 : 1.0; }

std::string padRight(const std::string &s, std::size_t w) {
    if (s.size() >= w) return s.substr(0, w);
    return s + std::string(w - s.size(), ' ');
}
std::string centered(const std::string &s, int w) {
    if (static_cast<int>(s.size()) >= w) return s.substr(0, static_cast<std::size_t>(w));
    return std::string(static_cast<std::size_t>((w - static_cast<int>(s.size())) / 2), ' ') + s;
}
std::string sixDigits(long v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%06ld", v);
    return std::string(buf);
}
std::string twoDecimals(double v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return std::string(buf);
}

// ANSI colour helpers. fg codes: 30-37 (dark), 90-97 (bright).
// bg codes: 40-47 (dark), 100-107 (bright), -1 = terminal default.
std::string fgCode(int fg) { return "\x1b[" + std::to_string(fg) + "m"; }
std::string bgCode(int bg) { return "\x1b[" + std::to_string(bg) + "m"; }

// ---------------------------------------------------------------------------
// 2. INPUT
// ---------------------------------------------------------------------------

struct Input {
    bool left = false, right = false, up = false, down = false;
    bool kickflip = false, heelflip = false, shoveit = false;
    bool melon = false, indy = false;
    bool start = false, restart = false, pause = false, quit = false;
};

// ---------------------------------------------------------------------------
// 3. WORLD DEFINITION
//    The park is a 3600-unit-long side-view concrete / boardwalk strip.
//    Ground height is a piecewise-linear profile (x, height in world units).
//    1 world unit renders as 0.1 cell (SX = SY = 10), so a 90-unit ramp is
//    9 rows tall and the board is about 5 cells long.
// ---------------------------------------------------------------------------

constexpr double kWorldW = 6400.0; // world width in world units (park authored to this)
constexpr double kSX = 10.0;  // world units per screen cell, horizontally
constexpr double kSY = 10.0;  // world units per screen cell, vertically

const std::array<std::pair<double, double>, 17> kGroundProfile = {{
    {0.0, 0.0},     {420.0, 0.0},    {560.0, 90.0},   // wedge ramp up
    {760.0, 90.0},  {850.0, 0.0},    // flat, quarter-pipe down
    {1500.0, 0.0},  {1640.0, 110.0}, // flatground, wedge up
    {1850.0, 110.0}, {1950.0, 0.0},  // funbox top, quarter-pipe down
    {2600.0, 0.0},  {2760.0, 90.0},  // flat, wedge up
    {2920.0, 90.0}, {3010.0, 0.0},   // platform, quarter-pipe down
    {3600.0, 0.0},
}};

double groundHeight(double x) {
    if (x <= kGroundProfile.front().first) return kGroundProfile.front().second;
    for (std::size_t i = 1; i < kGroundProfile.size(); ++i) {
        if (x <= kGroundProfile[i].first) {
            const double x0 = kGroundProfile[i - 1].first, x1 = kGroundProfile[i].first;
            const double h0 = kGroundProfile[i - 1].second, h1 = kGroundProfile[i].second;
            return h0 + (h1 - h0) * ((x - x0) / (x1 - x0));
        }
    }
    return kGroundProfile.back().second;
}
double groundSlope(double x) {  // dh/dx of the segment under x
    for (std::size_t i = 1; i < kGroundProfile.size(); ++i) {
        if (x <= kGroundProfile[i].first) {
            return (kGroundProfile[i].second - kGroundProfile[i - 1].second) /
                   (kGroundProfile[i].first - kGroundProfile[i - 1].first);
        }
    }
    return 0.0;
}
const char *zoneName(double x) {
    if (x < 850.0) return "Boardwalk";
    if (x < 1600.0) return "Flatground";
    if (x < 2100.0) return "Funbox";
    if (x < 3100.0) return "Quarter Pipe";
    return "Sunset Pier";
}

// A grindable rail: a straight segment above the ground. Sloped rails
// (e.g. the stair handrail) work the same way -- y is interpolated.
struct Rail {
    double x1, y1, x2, y2;
    double yAt(double x) const {
        if (x2 == x1) return y1;
        return y1 + (y2 - y1) * ((x - x1) / (x2 - x1));
    }
    bool contains(double x) const { return x >= std::min(x1, x2) && x <= std::max(x1, x2); }
};
const std::array<Rail, 5> kRails = {{
    {950.0, 85.0, 1350.0, 85.0},    // long flat rail
    {1680.0, 170.0, 1800.0, 170.0}, // funbox rail
    {1900.0, 160.0, 1960.0, 60.0},  // stair handrail (sloped)
    {2200.0, 85.0, 2550.0, 85.0},   // second flat rail
    {2800.0, 165.0, 2880.0, 165.0}, // platform rail
}};

// Decorative props standing on the ground, drawn behind the player.
struct Prop {
    double x;
    const char *kind;  // palm, bench, icecream, umbrella, flag, lamp, banner, trash, surfrack
};
const std::array<Prop, 14> kProps = {{
    {120.0, "palm"}, {300.0, "banner"}, {380.0, "bench"}, {620.0, "lamp"},
    {900.0, "icecream"}, {1100.0, "umbrella"}, {1420.0, "trash"},
    {1730.0, "flag"}, {2300.0, "palm"}, {2480.0, "bench"},
    {2650.0, "surfrack"}, {3100.0, "icecream"}, {3300.0, "palm"}, {3480.0, "flag"},
}};

// ---------------------------------------------------------------------------
// 4. TRICKS & SCORING
//    Flips and spins are timed: start them in the air and complete the
//    rotation before touchdown. Grabs are held: press to grab, press again
//    to release -- landing while still grabbing bails. Completed tricks
//    accumulate into a pending combo that is only banked on a clean landing.
// ---------------------------------------------------------------------------

struct TrickDef {
    const char *name;
    int points;
    double duration;  // seconds; 0 for holds
    bool isGrab;
};
const std::array<TrickDef, 6> kTricks = {{
    {"OLLIE", 10, 0.0, false},
    {"KICKFLIP", 50, 0.45, false},
    {"HEELFLIP", 60, 0.48, false},
    {"360 SHOVE-IT", 120, 0.70, false},
    {"MELON GRAB", 40, 0.0, true},
    {"INDY GRAB", 45, 0.0, true},
}};
constexpr int kOllie = 0, kKickflip = 1, kHeelflip = 2, kShoveIt = 3, kMelon = 4, kIndy = 5;

// ---------------------------------------------------------------------------
// 5. GAME STATE & PHYSICS
//    Movement: pushing accelerates, rolling friction slows you, gravity
//    along a slope slides you back down ramps. Ollie = crouch, then pop.
//    Tricks: timed flips/spins and held grabs (see section 4).
//    Grinding: press DOWN while falling onto a rail to lock on; grind
//    points tick up, ollie to exit, dropping off the end banks the combo.
//    Scoring: pending combo banks on a clean landing, with a multiplier
//    that grows with chain length. Bails lose the whole pending combo.
// ---------------------------------------------------------------------------

enum class GameState { kTitle, kPlaying, kPaused, kGameOver };
enum class PlayerMode { kGround, kCrouch, kAir, kGrind, kBail };

constexpr double kGravity = 1650.0;
constexpr double kPushAccel = 420.0;
constexpr double kMaxSpeed = 470.0;
constexpr double kMaxBackSpeed = 200.0;
constexpr double kJumpVel = 560.0;
constexpr double kCrouchTime = 0.12;
constexpr double kGrindSnap = 28.0;      // vertical tolerance for rail entry
constexpr double kGrindMinSpeed = 130.0; // must be moving to get on a rail
constexpr double kGrindTickTime = 0.10;  // seconds between grind score ticks
constexpr int kGrindTickPoints = 15;
constexpr int kMaxBails = 3;

struct Particle {
    double x, y, vx, vy, life, maxLife;
    char ch;
    int fg;
};
struct Popup {
    double x, y, age, maxAge;
    std::string text;
    int fg;
};

struct NPC {
    double x, dir, rangeMin, rangeMax, speed, phase, pauseTimer;
    int fg;     // torso / cap colour
    int type;   // 0 walker, 1 jogger, 2 tourist, 3 kid, 4 surfer
    bool update(double dt) {
        if (pauseTimer > 0.0) { pauseTimer -= dt; return false; }
        x += dir * speed * dt;
        if (x < rangeMin) { x = rangeMin; dir = 1.0; }
        if (x > rangeMax) { x = rangeMax; dir = -1.0; }
        phase += dt * speed * 0.06;
        return true;
    }
};

struct Player {
    double x = 160.0, y = 0.0, vx = 0.0, vy = 0.0;
    PlayerMode mode = PlayerMode::kGround;
    int facing = 1;
    double crouchTimer = 0.0, pushPhase = 0.0, bumpCooldown = 0.0;
    int activeTrick = -1;      // flip/spin currently in progress
    double trickProgress = 0.0; // 0..1
    int grab = -1;             // trick id of a held grab, or -1
    int grindRail = -1;
    double grindAccum = 0.0;
    double bailTimer = 0.0;
    std::string bailReason;
};

class Game {
  public:
    GameState state = GameState::kTitle;
    long score = 0, best = 0;
    int bails = 0;
    double time = 0.0;
    Player player;
    std::vector<NPC> npcs;
    std::vector<Particle> particles;
    std::vector<Popup> popups;
    std::vector<int> pending;      // completed trick ids awaiting banking
    int pendingGrindPoints = 0;
    std::string banner;
    double bannerTimer = 0.0;
    int bannerFg = 97;
    double camX = 0.0, camY = -60.0; // camY = world y of the bottom screen row
    double viewW = 1000.0, viewH = 350.0;
    bool quitRequested = false;

    Game() { spawnNpcs(); }

    void spawnNpcs() {
        npcs = {
            {200.0, 1.0, 90.0, 380.0, 35.0, 0.0, 0.0, 93, 0},
            {330.0, -1.0, 120.0, 390.0, 22.0, 1.3, 0.0, 95, 2},
            {1000.0, 1.0, 880.0, 1480.0, 40.0, 2.1, 0.0, 94, 0},
            {1250.0, -1.0, 880.0, 1480.0, 88.0, 0.4, 0.0, 91, 1},
            {2300.0, 1.0, 2050.0, 2580.0, 52.0, 0.9, 0.0, 93, 3},
            {2450.0, -1.0, 2050.0, 2580.0, 30.0, 1.7, 0.0, 96, 4},
            {3150.0, 1.0, 3080.0, 3500.0, 36.0, 2.6, 0.0, 92, 0},
            {3380.0, -1.0, 3080.0, 3500.0, 24.0, 0.2, 0.0, 93, 2},
        };
    }

    void startRun() {
        score = 0;
        bails = 0;
        pending.clear();
        pendingGrindPoints = 0;
        particles.clear();
        popups.clear();
        banner.clear();
        bannerTimer = 0.0;
        resetPlayer();
        spawnNpcs();
        state = GameState::kPlaying;
        snapCamera();
    }

    void resetPlayer() {
        player = Player();
        player.x = 160.0;
        player.y = groundHeight(player.x);
        player.vx = 0.0;
        player.vy = 0.0;
        player.mode = PlayerMode::kGround;
        snapCamera();
    }

    void snapCamera() {
        camX = clampd(player.x - viewW * 0.5, 0.0, std::max(0.0, kWorldW - viewW));
        camY = clampd(player.y - viewH * 0.55, -60.0, 120.0);
    }

    int comboCount() const {
        return static_cast<int>(pending.size()) + (pendingGrindPoints > 0 ? 1 : 0);
    }
    double comboMultiplier() const {
        const int n = comboCount();
        if (n <= 1) return 1.0;
        return 1.0 + 0.15 * std::min(n - 1, 8);
    }
    int pendingPoints() const {
        int sum = pendingGrindPoints;
        for (int id : pending) sum += kTricks[static_cast<std::size_t>(id)].points;
        return sum;
    }
    std::string pendingNames() const {
        std::string out;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            if (i > 0) out += " + ";
            out += kTricks[static_cast<std::size_t>(pending[i])].name;
        }
        if (pendingGrindPoints > 0) {
            if (!out.empty()) out += " + ";
            out += "GRIND";
        }
        return out;
    }

    void setBanner(const std::string &text, int fg, double duration) {
        banner = text;
        bannerFg = fg;
        bannerTimer = duration;
    }
    void addPopup(double x, double y, const std::string &text, int fg) {
        popups.push_back(Popup{x, y, 0.0, 1.4, text, fg});
    }

    // Bank the pending combo into the score (called on a clean landing).
    void bankCombo() {
        const int raw = pendingPoints();
        if (raw <= 0 && pending.empty()) return;
        const double mult = comboMultiplier();
        const long banked = static_cast<long>(std::lround(raw * mult));
        score += banked;
        best = std::max(best, score);
        setBanner("+" + std::to_string(banked) + "  " + pendingNames() +
                      "  x" + twoDecimals(mult) + "  CLEAN!",
                  93, 1.8);
        addPopup(player.x, player.y + 70.0, "+" + std::to_string(banked), 93);
        pending.clear();
        pendingGrindPoints = 0;
    }

    void bail(const std::string &reason) {
        if (player.mode == PlayerMode::kBail) return;
        player.mode = PlayerMode::kBail;
        player.bailTimer = 1.3;
        player.bailReason = reason;
        player.vy = -150.0;
        player.vx *= 0.35;
        player.activeTrick = -1;
        player.grab = -1;
        player.grindRail = -1;
        pending.clear();
        pendingGrindPoints = 0;
        ++bails;
        setBanner("BAILED! " + reason + "  (combo lost)", 91, 1.8);
        addPopup(player.x, player.y + 70.0, "BAIL!", 91);
        for (int i = 0; i < 10; ++i) {
            particles.push_back(Particle{player.x, player.y + 30.0, 60.0 * (i - 5), 120.0 + 20.0 * i,
                                         0.7, 0.7, '*', 93});
        }
    }

    void update(double dt, const Input &cur) {
        // Edge detection: pressed = held this step but not last step.
        const bool upP = cur.up && !prev_.up;
        const bool downP = cur.down && !prev_.down;
        const bool startP = cur.start && !prev_.start;
        const bool restartP = cur.restart && !prev_.restart;
        const bool pauseP = cur.pause && !prev_.pause;

        if (cur.quit) quitRequested = true;

        if (state == GameState::kTitle) {
            if (startP || restartP) startRun();
            prev_ = cur;
            return;
        }
        if (state == GameState::kGameOver) {
            if (startP || restartP) startRun();
            prev_ = cur;
            return;
        }
        if (state == GameState::kPaused) {
            if (pauseP) state = GameState::kPlaying;
            if (restartP) startRun();
            prev_ = cur;
            return;
        }

        // PLAYING
        time += dt;
        updateFx(dt);
        updateNpcs(dt);

        if (player.mode == PlayerMode::kBail) {
            updateBail(dt);
            updateCamera(dt);
            prev_ = cur;
            return;
        }

        // --- Movement (ground) ---
        if (player.mode == PlayerMode::kGround || player.mode == PlayerMode::kCrouch) {
            if (player.mode == PlayerMode::kCrouch) {
                player.crouchTimer -= dt;
                if (player.crouchTimer <= 0.0) {
                    player.mode = PlayerMode::kAir;
                    player.vy = kJumpVel;
                    pending.push_back(kOllie);
                    spawnDust();
                }
            }
            if (cur.left || cur.right) {
                const double dir = cur.left ? -1.0 : 1.0;
                player.vx += dir * kPushAccel * dt;
                player.facing = static_cast<int>(dir);
                player.pushPhase += dt * (4.0 + std::fabs(player.vx) * 0.012);
                if (std::fabs(player.vx) > 160.0 && rng_() % 5 == 0) spawnDust();
            } else {
                // Rolling friction when not pushing.
                player.vx -= player.vx * 1.1 * dt;
                if (std::fabs(player.vx) < 2.0) player.vx = 0.0;
            }
            // Gravity along the slope: ramps slide you back if you're slow.
            player.vx -= 520.0 * groundSlope(player.x) * dt;
            player.vx = clampd(player.vx, -kMaxBackSpeed, kMaxSpeed);
            player.x = clampd(player.x + player.vx * dt, 20.0, kWorldW - 20.0);
            const double gh = groundHeight(player.x);
            if (gh < player.y - 6.0) {
                // Rolled off an edge: become airborne with current momentum.
                player.mode = PlayerMode::kAir;
                player.vy = -50.0;
            } else {
                player.y = gh;
                if (upP && player.mode == PlayerMode::kGround) {
                    player.mode = PlayerMode::kCrouch;
                    player.crouchTimer = kCrouchTime;
                }
            }
        }

        // --- Movement (air): gravity, tricks, grind entry, landing ---
        if (player.mode == PlayerMode::kAir) {
            updateAirTricks(dt, cur, upP, downP);
            player.vy -= kGravity * dt;
            player.vx -= player.vx * 0.12 * dt; // light air drag
            player.x = clampd(player.x + player.vx * dt, 20.0, kWorldW - 20.0);
            player.y += player.vy * dt;
            if (player.vx < -20.0) player.facing = -1;
            if (player.vx > 20.0) player.facing = 1;

            // Grind entry: falling, fast enough, DOWN pressed over a rail.
            if (downP && player.vy < 200.0 && std::fabs(player.vx) > kGrindMinSpeed) {
                for (std::size_t i = 0; i < kRails.size(); ++i) {
                    if (kRails[i].contains(player.x) &&
                        std::fabs(player.y - kRails[i].yAt(player.x)) <= kGrindSnap) {
                        player.mode = PlayerMode::kGrind;
                        player.grindRail = static_cast<int>(i);
                        player.y = kRails[i].yAt(player.x);
                        player.vy = 0.0;
                        player.grindAccum = 0.0;
                        setBanner("GRINDING!  Ollie (UP) to exit", 93, 1.2);
                        addPopup(player.x, player.y + 50.0, "GRIND!", 93);
                        break;
                    }
                }
            }
            const double gh = groundHeight(player.x);
            if (player.vy <= 0.0 && player.y <= gh) {
                landOnGround(gh);
            }
        }

        // --- Movement (grind): locked to the rail, friction is low ---
        if (player.mode == PlayerMode::kGrind && player.grindRail >= 0) {
            const Rail &rail = kRails[static_cast<std::size_t>(player.grindRail)];
            if (upP) { // ollie off the grind -- combo carries into the air
                player.mode = PlayerMode::kAir;
                player.vy = kJumpVel;
                player.grindRail = -1;
                pending.push_back(kOllie);
            } else {
                player.x += player.vx * dt;
                player.vx -= player.vx * 0.35 * dt;
                player.y = rail.yAt(player.x);
                if (player.vx < -20.0) player.facing = -1;
                if (player.vx > 20.0) player.facing = 1;
                player.grindAccum += dt;
                while (player.grindAccum >= kGrindTickTime) {
                    player.grindAccum -= kGrindTickTime;
                    pendingGrindPoints += kGrindTickPoints;
                }
                if (rng_() % 2 == 0) {
                    particles.push_back(Particle{player.x, player.y - 5.0, -40.0 * signd(player.vx),
                                                 -60.0 - 30.0 * (rng_() % 3), 0.35, 0.35, '*', 93});
                }
                if (!rail.contains(player.x) || std::fabs(player.vx) < 40.0) {
                    // Ran off the end (or stalled): drop to the ground below.
                    player.mode = PlayerMode::kAir;
                    player.grindRail = -1;
                    player.vy = -80.0;
                    if (player.x < rail.x1 || player.x > rail.x2) {
                        player.x = clampd(player.x, std::min(rail.x1, rail.x2),
                                          std::max(rail.x1, rail.x2));
                        player.y = rail.yAt(player.x);
                    }
                }
            }
        }

        if (player.bumpCooldown > 0.0) player.bumpCooldown -= dt;
        checkNpcCollisions();
        updateCamera(dt);
        prev_ = cur;
    }

    void updateAirTricks(double dt, const Input &cur, bool upP, bool downP) {
        (void)upP; (void)downP;
        // Held grabs: press to grab, press the same key again to release.
        if (cur.melon && !prev_.melon) {
            if (player.grab == kMelon) {
                player.grab = -1;
                pending.push_back(kMelon);
            } else {
                player.grab = kMelon;
                setBanner("MELON GRAB -- release before landing!", 96, 0.8);
            }
            return;
        }
        if (cur.indy && !prev_.indy) {
            if (player.grab == kIndy) {
                player.grab = -1;
                pending.push_back(kIndy);
            } else {
                player.grab = kIndy;
                setBanner("INDY GRAB -- release before landing!", 96, 0.8);
            }
            return;
        }
        // Timed flips / spins. One at a time, and not while grabbing.
        if (player.activeTrick >= 0) {
            const TrickDef &def = kTricks[static_cast<std::size_t>(player.activeTrick)];
            player.trickProgress += dt / def.duration;
            if (player.trickProgress >= 1.0) {
                pending.push_back(player.activeTrick);
                addPopup(player.x, player.y + 55.0, std::string(def.name) + "!", 93);
                player.activeTrick = -1;
                player.trickProgress = 0.0;
            }
            return;
        }
        if (player.grab >= 0) return;
        auto startTrick = [&](int id) {
            player.activeTrick = id;
            player.trickProgress = 0.0;
        };
        if (cur.kickflip && !prev_.kickflip) startTrick(kKickflip);
        else if (cur.heelflip && !prev_.heelflip) startTrick(kHeelflip);
        else if (cur.shoveit && !prev_.shoveit) startTrick(kShoveIt);
    }

    // Clean vs. bad landing decides whether the combo banks or bails.
    void landOnGround(double gh) {
        player.y = gh;
        player.vy = 0.0;
        if (player.activeTrick >= 0) {
            bail(std::string("incomplete ") +
                 kTricks[static_cast<std::size_t>(player.activeTrick)].name + "!");
            return;
        }
        if (player.grab >= 0) {
            bail(std::string("landed in ") + kTricks[static_cast<std::size_t>(player.grab)].name + "!");
            return;
        }
        player.mode = PlayerMode::kGround;
        player.activeTrick = -1;
        player.grab = -1;
        bankCombo();
        spawnDust();
    }

    void updateBail(double dt) {
        player.bailTimer -= dt;
        player.vy -= kGravity * dt;
        player.vx -= player.vx * 2.0 * dt;
        player.x = clampd(player.x + player.vx * dt, 20.0, kWorldW - 20.0);
        const double gh = groundHeight(player.x);
        if (player.y > gh) player.y = std::max(gh, player.y + player.vy * dt);
        if (player.bailTimer <= 0.0) {
            if (bails >= kMaxBails) {
                best = std::max(best, score);
                state = GameState::kGameOver;
            } else {
                resetPlayer();
            }
        }
    }

    void updateNpcs(double dt) {
        for (NPC &npc : npcs) npc.update(dt);
    }

    void checkNpcCollisions() {
        if (player.mode == PlayerMode::kBail || player.bumpCooldown > 0.0) return;
        for (NPC &npc : npcs) {
            const double npcY = groundHeight(npc.x);
            if (std::fabs(player.x - npc.x) < 28.0 && std::fabs(player.y - npcY) < 42.0) {
                if (std::fabs(player.vx) > 180.0) {
                    bail("clipped a tourist!");
                } else {
                    player.vx = -player.vx * 0.3;
                    npc.pauseTimer = 1.0;
                    player.bumpCooldown = 0.6;
                    setBanner("Bump! Easy, skater...", 97, 1.0);
                }
                return;
            }
        }
    }

    void updateFx(double dt) {
        if (bannerTimer > 0.0) {
            bannerTimer -= dt;
            if (bannerTimer <= 0.0) banner.clear();
        }
        for (auto &p : particles) {
            p.life -= dt;
            p.vy -= 300.0 * dt;
            p.x += p.vx * dt;
            p.y += p.vy * dt;
        }
        particles.erase(std::remove_if(particles.begin(), particles.end(),
                                       [](const Particle &p) { return p.life <= 0.0; }),
                        particles.end());
        for (auto &p : popups) {
            p.age += dt;
            p.y += 25.0 * dt;
        }
        popups.erase(std::remove_if(popups.begin(), popups.end(),
                                    [](const Popup &p) { return p.age >= p.maxAge; }),
                     popups.end());
    }

    void updateCamera(double dt) {
        const double targetX = clampd(player.x - viewW * 0.5 + player.vx * 0.35,
                                      0.0, std::max(0.0, kWorldW - viewW));
        const double targetY = clampd(player.y - viewH * 0.55, -60.0, 120.0);
        camX = lerp(camX, targetX, std::min(1.0, dt * 5.0));
        camY = lerp(camY, targetY, std::min(1.0, dt * 4.0));
    }

    void spawnDust() {
        for (int i = 0; i < 4; ++i) {
            particles.push_back(Particle{player.x, player.y + 2.0, 30.0 * (i - 2), 20.0,
                                         0.4, 0.4, '.', 90});
        }
    }

  private:
    Input prev_{};
    std::mt19937 rng_{1997};
};

// ---------------------------------------------------------------------------
// 6. RENDERING
//    The world is drawn into a character/cell buffer (char + fg + bg), then
//    flushed as one ANSI string. Background layers (sunset sky, sun, clouds,
//    ocean, Ferris wheel) use parallax; ground, rails, props, NPCs and the
//    player are drawn in world coordinates on top. A follow camera keeps
//    the player in view with velocity lookahead.
// ---------------------------------------------------------------------------

struct Cell {
    char ch = ' ';
    int fg = 37;
    int bg = -1;
    bool bold = false;
};
using Buffer = std::vector<std::vector<Cell>>;

void plot(Buffer &buf, int sx, int sy, char ch, int fg, int bg = -1, bool bold = false) {
    if (sy < 0 || sy >= static_cast<int>(buf.size())) return;
    if (sx < 0 || sx >= static_cast<int>(buf[sy].size())) return;
    buf[sy][sx] = Cell{ch, fg, bg, bold};
}
void drawText(Buffer &buf, int sx, int sy, const std::string &text, int fg,
              int bg = -1, bool bold = false) {
    for (std::size_t i = 0; i < text.size(); ++i)
        plot(buf, sx + static_cast<int>(i), sy, text[i], fg, bg, bold);
}
void drawLineScreen(Buffer &buf, int x0, int y0, int x1, int y1, char ch, int fg) {
    const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    for (int i = 0; i <= steps; ++i) {
        const double t = steps == 0 ? 0.0 : static_cast<double>(i) / steps;
        plot(buf, x0 + static_cast<int>(std::lround(lerp(x0, x1, t))),
             y0 + static_cast<int>(std::lround(lerp(y0, y1, t))), ch, fg);
    }
}

struct Renderer {
    int W, H, rows;  // rows = world area height (H - 5 reserved for HUD)
    const Game &g;

    Renderer(const Game &game, int w, int h) : W(w), H(h), rows(h - 5), g(game) {}

    int screenX(double wx) const { return static_cast<int>((wx - g.camX) / kSX); }
    int screenY(double wy) const {
        return (rows - 1) - static_cast<int>(std::lround((wy - g.camY) / kSY));
    }
};

void drawFerrisWheel(Renderer &r, Buffer &buf);
void drawBackground(Renderer &r, Buffer &buf) {
    // Sunset sky gradient (background bands by row fraction).
    for (int row = 0; row < r.rows; ++row) {
        const double f = r.rows > 1 ? static_cast<double>(row) / (r.rows - 1) : 0.0;
        const int bg = f < 0.45 ? 44 : (f < 0.65 ? 45 : (f < 0.82 ? 43 : 41));
        for (int col = 0; col < r.W; ++col) buf[row][col].bg = bg;
    }
    // Sun, fixed-ish on screen (slow parallax).
    const int sunX = r.W - 22 - static_cast<int>(r.g.camX * 0.02);
    const int sunY = 5;
    for (int dy = -3; dy <= 3; ++dy)
        for (int dx = -3; dx <= 3; ++dx)
            if (dx * dx + dy * dy <= 9) plot(buf, sunX + dx, sunY + dy, ' ', 93, 43, true);
    plot(buf, sunX, sunY, '*', 93, 43, true);
    // Drifting clouds (parallax 0.3).
    const int cloudY[4] = {2, 4, 3, 6};
    for (int i = 0; i < 4; ++i) {
        const double span = static_cast<double>(r.W) + 24.0;
        const double cx = std::fmod(200.0 * i + r.g.time * 14.0 - r.g.camX * 0.3, span);
        const int sx = static_cast<int>(cx) - 12;
        drawText(buf, sx, cloudY[i], "  ___   ", 37, 47);
        drawText(buf, sx, cloudY[i] + 1, " (___)  ", 37, 47);
    }
    // Ocean band behind the ground, animated foam.
    const int horizon = r.screenY(5.0);
    for (int row = horizon - 1; row <= horizon + 2 && row < r.rows; ++row) {
        if (row < 0) continue;
        for (int col = 0; col < r.W; ++col) {
            const bool wave = ((col + static_cast<int>(r.g.time * 4.0) + row * 2) % 3 == 0);
            buf[row][col].bg = 44;
            buf[row][col].ch = wave ? '~' : ' ';
            buf[row][col].fg = 96;
        }
    }
    // Distant Ferris wheel (rotating spokes = environmental motion).
    drawFerrisWheel(r, buf);
}

void drawFerrisWheel(Renderer &r, Buffer &buf) {
    const double cx = 3260.0, cy = 170.0, rad = 85.0;
    const int csx = r.screenX(cx), csy = r.screenY(cy);
    const int radCells = static_cast<int>(rad / kSY);
    for (int deg = 0; deg < 360; deg += 6) {
        const double a = deg * kPi / 180.0;
        plot(buf, csx + static_cast<int>(std::lround(std::cos(a) * radCells)),
             csy + static_cast<int>(std::lround(std::sin(a) * radCells)), '*', 93);
    }
    for (int k = 0; k < 8; ++k) {
        const double a = r.g.time * 0.35 + k * kPi / 4.0;
        drawLineScreen(buf, csx, csy,
                       csx + static_cast<int>(std::lround(std::cos(a) * radCells)),
                       csy + static_cast<int>(std::lround(std::sin(a) * radCells)), '.', 95);
    }
    plot(buf, csx, csy, 'O', 93, -1, true);
    const int groundRow = r.screenY(groundHeight(cx));
    drawLineScreen(buf, csx - 4, csy, csx, groundRow, '|', 90);
    drawLineScreen(buf, csx + 4, csy, csx, groundRow, '|', 90);
}

void drawGround(Renderer &r, Buffer &buf) {
    for (int sx = 0; sx < r.W; ++sx) {
        const double wx = r.g.camX + sx * kSX + kSX * 0.5;
        const int grow = r.screenY(groundHeight(wx));
        const bool wood = wx < 850.0 || wx > 3350.0;
        const int bg = wood ? 41 : 100;
        for (int row = grow; row < r.rows; ++row) {
            Cell &c = buf[row][sx];
            c.bg = bg;
            c.fg = 37;
            c.ch = ' ';
            if (row == grow) {
                c.ch = '-';
                c.fg = 97;
                c.bold = true;
            } else if (wood && sx % 4 == 0) {
                c.ch = '|';
            } else if (!wood && ((sx * 3 + row * 7) % 17 == 0)) {
                c.ch = '.';
                c.fg = 90;
            }
        }
    }
}

void drawRails(Renderer &r, Buffer &buf) {
    for (const Rail &rail : kRails) {
        const int steps = static_cast<int>(std::hypot(rail.x2 - rail.x1, rail.y2 - rail.y1) / 5.0);
        for (int i = 0; i < steps; i += 14) {  // support posts
            const double t = static_cast<double>(i) / std::max(1, steps);
            const double px = lerp(rail.x1, rail.x2, t);
            const int psx = r.screenX(px);
            const int top = r.screenY(rail.yAt(px));
            for (int row = top + 1; row <= top + 3; ++row) plot(buf, psx, row, '|', 90);
        }
        const char ch = std::fabs(rail.y2 - rail.y1) < 8.0 ? '='
                        : (rail.y2 > rail.y1 ? '/' : '\\');
        const int x0 = r.screenX(rail.x1), y0 = r.screenY(rail.y1);
        const int x1 = r.screenX(rail.x2), y1 = r.screenY(rail.y2);
        drawLineScreen(buf, x0, y0, x1, y1, ch, 93);
    }
}

void drawProps(Renderer &r, Buffer &buf) {
    for (const Prop &prop : kProps) {
        const int sx = r.screenX(prop.x);
        const int grow = r.screenY(groundHeight(prop.x));
        if (sx < -12 || sx >= r.W + 12) continue;
        const std::string &kind = prop.kind;
        if (kind == "palm") {
            const int sway = static_cast<int>(std::sin(r.g.time * 1.2 + prop.x * 0.01));
            for (int i = 1; i <= 5; ++i)
                plot(buf, sx + (i >= 4 ? sway : 0), grow - i, '|', 95);
            drawText(buf, sx - 3 + sway, grow - 6, "<*^^^*>", 42, -1, true);
        } else if (kind == "bench") {
            drawText(buf, sx - 2, grow - 2, "__|__", 37, -1, true);
            drawText(buf, sx - 2, grow - 1, "|___|", 37);
        } else if (kind == "icecream") {
            drawText(buf, sx - 3, grow - 5, "  _____  ", 37, 96);
            drawText(buf, sx - 3, grow - 4, " |     | ", 37, 47);
            drawText(buf, sx - 3, grow - 3, " | ICE | ", 93, 47, true);
            drawText(buf, sx - 3, grow - 2, " |     | ", 37, 47);
            drawText(buf, sx - 3, grow - 1, " |_____| ", 37, 47);
        } else if (kind == "umbrella") {
            plot(buf, sx, grow - 1, '|', 90);
            plot(buf, sx, grow - 2, '|', 90);
            drawText(buf, sx - 2, grow - 4, "/\\/\\/", 91, -1, true);
        } else if (kind == "flag") {
            for (int i = 1; i <= 4; ++i) plot(buf, sx, grow - i, '|', 90);
            const int wave = static_cast<int>(std::sin(r.g.time * 3.0 + prop.x)) > 0 ? 0 : 1;
            drawText(buf, sx + 1, grow - 4 + wave, "==>", 91, -1, true);
        } else if (kind == "lamp") {
            for (int i = 1; i <= 5; ++i) plot(buf, sx, grow - i, '|', 90);
            plot(buf, sx, grow - 6, '*', 93, -1, true);
        } else if (kind == "trash") {
            drawText(buf, sx - 1, grow - 1, "[]", 90);
        } else if (kind == "surfrack") {
            drawText(buf, sx - 1, grow - 3, "| |", 37);
            drawText(buf, sx - 1, grow - 2, "| |", 37);
            drawText(buf, sx - 1, grow - 1, "|_|", 37);
            plot(buf, sx - 3, grow - 4, '|', 96);
            plot(buf, sx - 3, grow - 3, '|', 96);
            plot(buf, sx - 3, grow - 2, '|', 96);
            plot(buf, sx - 3, grow - 1, '|', 96);
        } else if (kind == "banner") {
            drawText(buf, sx - 9, r.screenY(130.0), " GOLDEN STATE * 1997 * ", 93, 41, true);
        }
    }
}

void drawNpcs(Renderer &r, Buffer &buf) {
    for (const NPC &npc : r.g.npcs) {
        const int sx = r.screenX(npc.x);
        const int grow = r.screenY(groundHeight(npc.x));
        if (sx < -3 || sx >= r.W + 3) continue;
        const int f = npc.dir > 0 ? 1 : -1;
        const bool step = static_cast<int>(npc.phase * 6.0) % 2 == 0;
        const int headRow = npc.type == 3 ? grow - 3 : grow - 3;
        const int torsoRow = npc.type == 3 ? grow - 2 : grow - 2;
        plot(buf, sx, headRow, 'O', 93);                    // head
        plot(buf, sx, headRow - 1, '^', npc.fg, -1, true);  // cap
        plot(buf, sx, torsoRow, '|', npc.fg);               // torso
        if (step) {
            plot(buf, sx - 1, grow - 1, '/', 37);
            plot(buf, sx + 1, grow - 1, '\\', 37);
        } else {
            plot(buf, sx - 1, grow - 1, '\\', 37);
            plot(buf, sx + 1, grow - 1, '/', 37);
        }
        if (npc.type == 4) { // surfer carries a board
            for (int i = 1; i <= 4; ++i) plot(buf, sx + f * 2, grow - i, '|', 96);
        }
        if (npc.type == 2) plot(buf, sx + f, headRow, '*', 97); // camera flash
    }
}

void drawBoard(Renderer &r, Buffer &buf, int cx, int cy, double angle, int fg) {
    (void)r;
    const double dx = std::cos(angle), dy = -std::sin(angle); // screen y flips
    for (int t = -2; t <= 2; ++t) {
        const int px = cx + static_cast<int>(std::lround(dx * t));
        const int py = cy + static_cast<int>(std::lround(dy * t));
        char ch = '-';
        if (std::fabs(dy) > std::fabs(dx)) ch = '|';
        else if (dy < 0.0) ch = '/';
        else if (dy > 0.0) ch = '\\';
        plot(buf, px, py, ch, fg, -1, true);
    }
    if (std::fabs(dy) < 0.35) {
        plot(buf, cx - 2, cy + 1, '.', 37);
        plot(buf, cx + 2, cy + 1, '.', 37);
    }
}

void drawPlayer(Renderer &r, Buffer &buf) {
    const Player &p = r.g.player;
    const int sx = r.screenX(p.x);
    const int sy = r.screenY(p.y);
    if (sx < -8 || sx >= r.W + 8) return;
    const int f = p.facing;

    if (p.mode == PlayerMode::kBail) {
        // Fallen skater: body on the ground, board slid away.
        const int boardOff = static_cast<int>(std::lround((1.3 - p.bailTimer) * 8.0));
        drawBoard(r, buf, sx + boardOff, sy + 1, 0.4, 91);
        drawText(buf, sx - 2, sy, "O|\\", 96, -1, true);
        return;
    }

    // Board angle: slope when grinding, rotation when flipping/spinning.
    double angle = 0.0;
    if (p.mode == PlayerMode::kGrind && p.grindRail >= 0) {
        const Rail &rail = kRails[static_cast<std::size_t>(p.grindRail)];
        angle = std::atan2(rail.y2 - rail.y1, rail.x2 - rail.x1);
        if (p.vx < 0) angle = -angle;
    } else if (p.mode == PlayerMode::kAir && p.activeTrick >= 0) {
        angle = p.trickProgress * 2.0 * kPi;
    } else if (p.mode == PlayerMode::kGround || p.mode == PlayerMode::kCrouch) {
        angle = std::atan(groundSlope(p.x));
    }
    drawBoard(r, buf, sx, sy, angle, 91);

    const bool crouched = p.mode == PlayerMode::kCrouch || p.mode == PlayerMode::kGrind;
    const int legRow = sy - 1;
    const int torsoRow = crouched ? sy - 2 : sy - 2;
    const int headRow = crouched ? sy - 3 : sy - 4;
    if (crouched) {
        plot(buf, sx, legRow, 'v', 34, -1, true);   // bent knees
    } else {
        plot(buf, sx + f, legRow, '/', 34, -1, true);
        plot(buf, sx - f, legRow, '\\', 34, -1, true);
    }
    plot(buf, sx, torsoRow, '|', 96, -1, true);     // teal tank top
    if (p.mode == PlayerMode::kAir && p.grab >= 0) {
        plot(buf, sx + f, legRow, '*', 93, -1, true); // hand down to the board
        plot(buf, sx - f, torsoRow, '\\', 96);
    } else if (p.mode == PlayerMode::kAir) {
        plot(buf, sx + f, headRow, '*', 96, -1, true); // arms up
        plot(buf, sx - f, headRow, '*', 96, -1, true);
    } else {
        plot(buf, sx + f, torsoRow, '/', 96);
        plot(buf, sx - f, torsoRow, '\\', 96);
    }
    plot(buf, sx, headRow, 'O', 93, -1, true);      // head
    plot(buf, sx, headRow - 1, '^', 95, -1, true);  // backwards cap

    // Swirl marker while spinning a 360 shove-it.
    if (p.mode == PlayerMode::kAir && p.activeTrick == kShoveIt) {
        const double a = p.trickProgress * 2.0 * kPi;
        plot(buf, sx + static_cast<int>(std::lround(std::cos(a) * 3.0)),
             headRow - 1 + static_cast<int>(std::lround(std::sin(a) * 2.0)), '*', 93);
    }
}

void drawFx(Renderer &r, Buffer &buf) {
    for (const Particle &p : r.g.particles) plot(buf, r.screenX(p.x), r.screenY(p.y), p.ch, p.fg);
    for (const Popup &p : r.g.popups) {
        const int alpha = p.age < p.maxAge - 0.3 ? 97 : 90;
        (void)alpha;
        drawText(buf, r.screenX(p.x) - 3, r.screenY(p.y), p.text, p.fg, -1, true);
    }
}

// --- HUD -------------------------------------------------------------------

std::string hudLine(const Game &g, int which, int W) {
    std::string s;
    if (which == 0) {
        s = " GOLDEN STATE SKATEPARK '97 ";
        s += " | SCORE " + sixDigits(g.score);
        s += " | BEST " + sixDigits(g.best);
        s += " | BAILS " + std::to_string(g.bails) + "/" + std::to_string(kMaxBails);
        const char *st = g.state == GameState::kPaused ? "PAUSED"
                         : g.player.mode == PlayerMode::kAir ? "AIR"
                         : g.player.mode == PlayerMode::kGrind ? "GRIND"
                         : g.player.mode == PlayerMode::kBail ? "BAILED" : "GROUND";
        s += " | " + std::string(st);
    } else if (which == 1) {
        s = " COMBO: ";
        if (g.pending.empty() && g.pendingGrindPoints <= 0) {
            s += "-- chain tricks, then land clean to bank --";
        } else {
            s += g.pendingNames() + "  =" + std::to_string(g.pendingPoints()) +
                 "  x" + twoDecimals(g.comboMultiplier()) + "  (land to bank!)";
        }
        if (g.player.activeTrick >= 0) {
            const TrickDef &def = kTricks[static_cast<std::size_t>(g.player.activeTrick)];
            s += "   >>> " + std::string(def.name) + " " +
                 std::to_string(static_cast<int>(g.player.trickProgress * 100.0 + 0.5)) + "%";
        }
        if (g.player.grab >= 0) {
            s += "   >>> " + std::string(kTricks[static_cast<std::size_t>(g.player.grab)].name) +
                 " (release before landing!)";
        }
    } else if (which == 2) {
        const double mph = std::fabs(g.player.vx) * 0.0447;
        const double ft = std::max(0.0, g.player.y) * 0.0656;
        char buf[128];
        std::snprintf(buf, sizeof(buf), " SPEED %4.1f mph | HEIGHT %4.1f ft | ZONE: %s",
                      mph, ft, zoneName(g.player.x));
        s = buf;
    } else if (which == 3) { // banner / landing feedback
        if (!g.banner.empty()) {
            return centered(g.banner, W);
        }
        return " Clean landings bank your combo. Bailed landings lose it. "
               "Three bails end the run.";
    } else { // controls
        return " LEFT/RIGHT or A/D: push   UP/W/SPACE: ollie   DOWN/S: grind on a rail   "
               "J kickflip   K heelflip   L 360 shove-it   I melon   O indy   P pause   R restart   Q quit";
    }
    return std::string(); // unreachable: every which value returns above
}

std::string flushBuffer(const Buffer &buf) {
    std::string out;
    for (const auto &row : buf) {
        int curFg = -1, curBg = -2;
        bool curBold = false;
        for (const Cell &c : row) {
            if (c.fg != curFg) { out += fgCode(c.fg); curFg = c.fg; }
            if (c.bg != curBg) { out += (c.bg < 0 ? std::string("\x1b[49m") : bgCode(c.bg)); curBg = c.bg; }
            if (c.bold != curBold) { out += c.bold ? std::string("\x1b[1m") : std::string("\x1b[22m"); curBold = c.bold; }
            out += c.ch;
        }
        out += "\x1b[0m\n";
    }
    return out;
}

std::string renderWorld(const Game &g, int W, int H) {
    Renderer r(g, W, H);
    Buffer buf(static_cast<std::size_t>(r.rows), std::vector<Cell>(static_cast<std::size_t>(W)));
    drawBackground(r, buf);
    drawGround(r, buf);
    drawRails(r, buf);
    drawProps(r, buf);
    drawNpcs(r, buf);
    drawPlayer(r, buf);
    drawFx(r, buf);
    if (g.state == GameState::kPaused) {
        drawText(buf, (W - 26) / 2, r.rows / 2 - 1, "  == PAUSED ==  ", 97, 41, true);
        drawText(buf, (W - 30) / 2, r.rows / 2, "  P: resume   R: restart   Q: quit  ", 37, 41);
    }
    std::string out = fgCode(97) + padRight(hudLine(g, 0, W), W) + "\x1b[0m\n";
    out += fgCode(93) + padRight(hudLine(g, 1, W), W) + "\x1b[0m\n";
    out += fgCode(37) + padRight(hudLine(g, 2, W), W) + "\x1b[0m\n";
    out += flushBuffer(buf);
    out += (g.bannerTimer > 0.0 ? fgCode(g.bannerFg) : fgCode(90)) +
           padRight(hudLine(g, 3, W), W) + "\x1b[0m\n";
    out += fgCode(90) + padRight(hudLine(g, 4, W), W) + "\x1b[0m\n";
    return out;
}

std::string renderTitle(const Game &g, int W, int H) {
    std::string out;
    const char *art[] = {
        "        ^",
        "        O\\",
        "       /|*",
        "      / \\",
        "     ====",
        "     .  .",
    };
    struct RowText { int row; std::string text; int fg; bool bold; };
    const RowText texts[] = {
        {12, "GOLDEN STATE SKATEPARK", 93, true},
        {13, "*  1997  *  VENICE BOARDWALK  *  EST. 1997  *", 97, false},
        {15, "Push, ollie, grind and land it -- chain tricks into", 37, false},
        {16, "combos. Bail on a bad landing and you lose it all.", 37, false},
        {18, "LEFT/RIGHT or A/D   push   |   UP/W/SPACE   ollie", 96, false},
        {19, "DOWN/S   grind on a rail   |   J kickflip   K heelflip", 96, false},
        {20, "L   360 shove-it   |   I melon grab   O indy grab", 96, false},
        {21, "P   pause   |   R   restart   |   Q   quit", 96, false},
        {23, "Press ENTER or SPACE to drop in", 93, true},
        {24, "BEST SCORE: " + sixDigits(g.best), 90, false},
    };
    for (int row = 0; row < H; ++row) {
        const double f = H > 1 ? static_cast<double>(row) / (H - 1) : 0.0;
        const int bg = f < 0.4 ? 44 : (f < 0.6 ? 45 : (f < 0.8 ? 43 : 41));
        std::string line(W, ' ');
        if (row >= 4 && row < 4 + 6 && W > 30) {
            const std::string &a = art[row - 4];
            const int start = (W - 12) / 2;
            for (std::size_t i = 0; i < a.size() && start + static_cast<int>(i) < W; ++i)
                line[static_cast<std::size_t>(start + static_cast<int>(i))] = a[i];
        }
        out += bgCode(bg);
        bool wrote = false;
        for (const RowText &rt : texts) {
            if (rt.row != row) continue;
            out += fgCode(rt.fg);
            if (rt.bold) out += "\x1b[1m";
            out += padRight(centered(rt.text, W), W);
            if (rt.bold) out += "\x1b[22m";
            wrote = true;
            break;
        }
        if (!wrote) out += line;
        out += "\x1b[0m\n";
    }
    return out;
}

std::string renderGameOver(const Game &g, int W, int H) {
    std::string out;
    struct RowText { int row; std::string text; int fg; bool bold; };
    const RowText texts[] = {
        {H / 2 - 4, "WIPEOUT!", 91, true},
        {H / 2 - 2, "Three bails -- the park claims another legend.", 97, false},
        {H / 2, "FINAL SCORE: " + sixDigits(g.score), 93, false},
        {H / 2 + 1, "BEST SCORE: " + sixDigits(g.best), 90, false},
        {H / 2 + 4, "Press ENTER or R for a new run", 97, true},
    };
    for (int row = 0; row < H; ++row) {
        const int bg = row < H / 2 ? 41 : 100;
        out += bgCode(bg);
        bool wrote = false;
        for (const RowText &rt : texts) {
            if (rt.row != row) continue;
            out += fgCode(rt.fg);
            if (rt.bold) out += "\x1b[1m";
            out += padRight(centered(rt.text, W), W);
            if (rt.bold) out += "\x1b[22m";
            wrote = true;
            break;
        }
        if (!wrote) out += std::string(static_cast<std::size_t>(W), ' ');
        out += "\x1b[0m\n";
    }
    return out;
}

std::string renderScreen(const Game &g, int W, int H) {
    if (W < 40) W = 40;
    if (H < 24) H = 24;
    if (g.state == GameState::kTitle) return renderTitle(g, W, H);
    if (g.state == GameState::kGameOver) return renderGameOver(g, W, H);
    return renderWorld(g, W, H);
}

// ---------------------------------------------------------------------------
// 7. INTERACTIVE TERMINAL HANDLING (POSIX only; demo/selftest need none)
// ---------------------------------------------------------------------------

struct TermiosGuard {
#ifdef SKATE_POSIX
    struct termios saved{};
    bool active = false;
    TermiosGuard() {
        if (!isatty(STDIN_FILENO)) return;
        if (tcgetattr(STDIN_FILENO, &saved) != 0) return;
        struct termios raw = saved;
        raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO | ISIG));
        raw.c_iflag &= static_cast<tcflag_t>(~(IXON | ICRNL));
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) active = true;
    }
    ~TermiosGuard() {
        if (active) tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    }
#endif
};

void getTerminalSize(int &w, int &h) {
    w = 100;
    h = 36;
#ifdef SKATE_POSIX
    struct winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        w = ws.ws_col;
        h = ws.ws_row;
    }
#endif
}

// Decode one keypress (already read from the terminal) into `cur`.
// Direction keys are sticky for a short window (see runInteractive) because
// terminals have no key-release events; action keys are one-shot edges.
void decodeKey(const std::string &bytes, Input &cur, double &holdLeft, double &holdRight, double &holdDown) {
    if (bytes.empty()) return;
    const unsigned char c0 = static_cast<unsigned char>(bytes[0]);
    if (c0 == 3) { cur.quit = true; return; } // Ctrl+C
    if (c0 == 27) {                            // ESC or escape sequence
        if (bytes.size() >= 3 && bytes[1] == '[') {
            switch (bytes[2]) {
                case 'D': holdLeft = 0.18; break;
                case 'C': holdRight = 0.18; break;
                case 'A': cur.up = true; break;
                case 'B': holdDown = 0.18; break;
                default: break;
            }
        } else if (bytes.size() >= 3 && bytes[1] == 'O') {
            switch (bytes[2]) {
                case 'D': holdLeft = 0.18; break;
                case 'C': holdRight = 0.18; break;
                case 'A': cur.up = true; break;
                case 'B': holdDown = 0.18; break;
                default: break;
            }
        } else {
            cur.pause = true; // bare ESC = pause
        }
        return;
    }
    switch (c0) {
        case 'a': case 'A': holdLeft = 0.18; break;
        case 'd': case 'D': holdRight = 0.18; break;
        case 'w': case 'W': case ' ': cur.up = true; break;
        case 's': case 'S': holdDown = 0.18; break;
        case 'j': case 'J': case 'z': case 'Z': cur.kickflip = true; break;
        case 'k': case 'K': case 'x': case 'X': cur.heelflip = true; break;
        case 'l': case 'L': case 'c': case 'C': cur.shoveit = true; break;
        case 'i': case 'I': cur.melon = true; break;
        case 'o': case 'O': cur.indy = true; break;
        case 'p': case 'P': cur.pause = true; break;
        case 'r': case 'R': cur.restart = true; break;
        case 'q': case 'Q': cur.quit = true; break;
        case '\r': case '\n': cur.start = true; break;
        default: break;
    }
}

void pollInput(Input &cur, double &holdLeft, double &holdRight, double &holdDown) {
#ifndef SKATE_POSIX
    (void)cur; (void)holdLeft; (void)holdRight; (void)holdDown;
#else
    char buf[64];
    const ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
    if (n <= 0) return;
    std::string bytes(buf, static_cast<std::size_t>(n));
    // Decode escape sequences first, then single keys.
    for (std::size_t i = 0; i < bytes.size();) {
        if (static_cast<unsigned char>(bytes[i]) == 27 && i + 2 < bytes.size() &&
            (bytes[i + 1] == '[' || bytes[i + 1] == 'O')) {
            decodeKey(bytes.substr(i, 3), cur, holdLeft, holdRight, holdDown);
            i += 3;
        } else {
            decodeKey(bytes.substr(i, 1), cur, holdLeft, holdRight, holdDown);
            ++i;
        }
    }
#endif
}

void runInteractive() {
    TermiosGuard term;
    std::cout << "\x1b[?1049h\x1b[?25l\x1b[H"; // alt screen, hide cursor
    Game game;
    double holdLeft = 0.0, holdRight = 0.0, holdDown = 0.0;
    double accumulator = 0.0;
    constexpr double kDt = 1.0 / 60.0;
    auto last = std::chrono::steady_clock::now();
    while (!game.quitRequested) {
        int w, h;
        getTerminalSize(w, h);
        game.viewW = static_cast<double>(w) * kSX;
        game.viewH = static_cast<double>(std::max(20, h - 5)) * kSY;

        Input cur;
        pollInput(cur, holdLeft, holdRight, holdDown);
        holdLeft = std::max(0.0, holdLeft - kDt);
        holdRight = std::max(0.0, holdRight - kDt);
        holdDown = std::max(0.0, holdDown - kDt);
        cur.left = holdLeft > 0.0;
        cur.right = holdRight > 0.0;
        cur.down = holdDown > 0.0;

        const auto now = std::chrono::steady_clock::now();
        double frame = std::chrono::duration<double>(now - last).count();
        last = now;
        frame = clampd(frame, 0.0, 0.1);
        accumulator += frame;
        int steps = 0;
        while (accumulator >= kDt && steps < 4) {
            game.update(kDt, cur);
            accumulator -= kDt;
            ++steps;
        }
        std::cout << "\x1b[H" << renderScreen(game, w, h) << "\x1b[J" << std::flush;
        const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - last).count();
        if (elapsed < kDt) std::this_thread::sleep_for(std::chrono::duration<double>(kDt - elapsed));
    }
    std::cout << "\x1b[?25h\x1b[?1049l" << std::flush; // show cursor, restore screen
}

// ---------------------------------------------------------------------------
// 8. SELFTEST & DEMO (headless, deterministic)
// ---------------------------------------------------------------------------

Input makeInput(bool left = false, bool right = false, bool up = false, bool down = false) {
    Input in;
    in.left = left;
    in.right = right;
    in.up = up;
    in.down = down;
    return in;
}

void step(Game &g, const Input &in, double seconds) {
    const double dt = 1.0 / 60.0;
    for (double t = 0.0; t < seconds; t += dt) g.update(dt, in);
}

int runSelfTest() {
    int failures = 0;
    auto check = [&](const char *name, bool ok) {
        std::cout << (ok ? "PASS" : "FAIL") << ": " << name << "\n";
        if (!ok) ++failures;
    };

    // 1. Pushing accelerates and moves the player (start on a clear stretch,
    //    away from the pedestrian at x=320, so no NPC bail interrupts it).
    {
        Game g;
        g.startRun();
        g.player.x = 3800.0;
        step(g, makeInput(false, true), 1.5);
        check("push right accelerates", g.player.vx > 200.0);
        check("push right moves player", g.player.x > 4100.0);
    }
    // 2. Ollie + kickflip lands clean and banks points.
    {
        Game g;
        g.startRun();
        step(g, makeInput(false, true), 0.5);
        g.update(1.0 / 60.0, makeInput(false, true, true)); // ollie
        step(g, makeInput(false, true), 0.25);              // crouch + launch
        check("ollie leaves the ground", g.player.mode == PlayerMode::kAir);
        Input flip = makeInput(false, true);
        flip.kickflip = true;
        g.update(1.0 / 60.0, flip);
        step(g, makeInput(false, true), 3.0); // land
        check("kickflip banks score", g.score > 0);
        std::cout << "  (score after ollie+kickflip: " << g.score << ")\n";
    }
    // 3. Grinding a rail accrues points, then ollie off.
    {
        Game g;
        g.startRun();
        g.player.x = 1000.0;
        g.player.y = 110.0;
        g.player.vy = -50.0;
        g.player.vx = 320.0;
        g.player.mode = PlayerMode::kAir;
        g.update(1.0 / 60.0, makeInput(false, true, false, true)); // DOWN onto rail
        check("grind entry locks onto rail", g.player.mode == PlayerMode::kGrind);
        step(g, makeInput(false, true), 1.0);
        check("grind accrues points", g.pendingGrindPoints >= 100);
        g.update(1.0 / 60.0, makeInput(false, true, true)); // ollie off
        check("ollie exits grind", g.player.mode == PlayerMode::kAir);
    }
    // 4. Landing with an incomplete flip bails.
    {
        Game g;
        g.startRun();
        g.player.x = 1200.0;
        g.player.y = groundHeight(1200.0) + 40.0;
        g.player.vy = -100.0;
        g.player.vx = 200.0;
        g.player.mode = PlayerMode::kAir;
        Input flip = makeInput(false, true);
        flip.kickflip = true;
        g.update(1.0 / 60.0, flip);
        g.player.y = groundHeight(1200.0) + 3.0;
        g.player.vy = -700.0;
        g.update(1.0 / 60.0, makeInput(false, true));
        check("incomplete flip bails", g.player.mode == PlayerMode::kBail);
        check("bail is counted", g.bails == 1);
    }
    // 5. Landing while holding a grab bails.
    {
        Game g;
        g.startRun();
        g.player.x = 1200.0;
        g.player.y = groundHeight(1200.0) + 40.0;
        g.player.vy = -100.0;
        g.player.vx = 200.0;
        g.player.mode = PlayerMode::kAir;
        Input grab = makeInput(false, true);
        grab.melon = true;
        g.update(1.0 / 60.0, grab);
        g.player.y = groundHeight(1200.0) + 3.0;
        g.player.vy = -700.0;
        g.update(1.0 / 60.0, makeInput(false, true));
        check("landing in a grab bails", g.player.mode == PlayerMode::kBail);
    }
    // 6. Running into an NPC at speed bails.
    {
        Game g;
        g.startRun();
        if (!g.npcs.empty()) {
            g.player.x = g.npcs[0].x;
            g.player.y = groundHeight(g.npcs[0].x);
            g.player.vx = 420.0;
            g.player.mode = PlayerMode::kGround;
            g.update(1.0 / 60.0, makeInput());
            check("hitting an NPC at speed bails", g.player.mode == PlayerMode::kBail);
        } else {
            check("NPCs exist", false);
        }
    }
    // 7. Three bails end the run, and restart works.
    {
        Game g;
        g.startRun();
        for (int i = 0; i < 3; ++i) {
            g.player.x = 1200.0;
            g.player.y = groundHeight(1200.0) + 40.0;
            g.player.vy = -100.0;
            g.player.vx = 200.0;
            g.player.mode = PlayerMode::kAir;
            Input flip = makeInput(false, true);
            flip.kickflip = true;
            g.update(1.0 / 60.0, flip);
            g.player.y = groundHeight(1200.0) + 3.0;
            g.player.vy = -700.0;
            g.update(1.0 / 60.0, makeInput(false, true)); // bail
            step(g, makeInput(), 1.5);                     // respawn / game over
        }
        check("three bails end the run", g.state == GameState::kGameOver);
        Input start;
        start.start = true;
        g.update(1.0 / 60.0, start);
        check("restart from game over", g.state == GameState::kPlaying && g.bails == 0);
    }

    std::cout << (failures == 0 ? "ALL SELFTESTS PASSED" : "SELFTESTS FAILED") << "\n";
    return failures == 0 ? 0 : 1;
}

Input demoInput(double t) {
    Input in;
    in.right = true;
    auto pulse = [&](double a, double b) { return t >= a && t < b; };
    if (pulse(2.0, 2.05)) in.up = true;         // ollie
    if (pulse(2.3, 2.35)) in.kickflip = true;   // kickflip
    if (pulse(4.0, 4.05)) in.up = true;         // (teleport showcase below)
    if (pulse(4.08, 4.13)) in.down = true;       // grind the long rail
    if (pulse(5.5, 5.55)) in.up = true;         // ollie off the rail
    if (pulse(5.75, 5.8)) in.shoveit = true;    // 360 shove-it
    return in;
}

int runDemo(double seconds) {
    Game g;
    g.viewW = 100.0 * kSX;
    g.viewH = 31.0 * kSY;
    g.startRun();
    const double dt = 1.0 / 60.0;
    int frame = 0;
    for (double t = 0.0; t < seconds; t += dt, ++frame) {
        // Scripted showcase: at t=4 place the skater above the long rail
        // so the grind can be seen in a short demo.
        if (frame == 240) {
            g.player.x = 1000.0;
            g.player.y = 110.0;
            g.player.vy = -50.0;
            g.player.vx = 320.0;
            g.player.mode = PlayerMode::kAir;
            g.player.activeTrick = -1;
            g.player.grab = -1;
        }
        g.update(dt, demoInput(t));
        if (frame % 12 == 0) {
            std::cout << "\n===== demo frame " << frame << " (t=" << t << "s) =====\n";
            std::cout << renderScreen(g, 100, 36);
        }
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    if (argc > 1 && std::string(argv[1]) == "--help") {
        std::cout <<
            "Golden State Skatepark '97\n"
            "  ./skateboarding              interactive game\n"
            "  ./skateboarding --demo [sec] scripted showcase (default 12s)\n"
            "  ./skateboarding --selftest   headless physics/scoring tests\n"
            "Build: g++ -std=c++17 -O2 -Wall -Wextra -o skateboarding skateboarding.cpp\n";
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--selftest") return runSelfTest();
    if (argc > 1 && std::string(argv[1]) == "--demo") {
        double seconds = 12.0;
        if (argc > 2) seconds = std::atof(argv[2]);
        return runDemo(std::max(1.0, seconds));
    }
    runInteractive();
    return 0;
}

// ============================================================================
// KNOWN LIMITATIONS & NEXT IMPROVEMENTS
//   * Terminal rendering: the world is ASCII art, so slopes are staircases
//     and the skater is a handful of glyphs. A pixel renderer (SDL2 / OpenGL)
//     would allow smooth ramps, a quarter-pipe curve, and real animation.
//   * Single-file, single-threaded, 60 Hz fixed-step physics with no
//     interpolation; input is press-based (terminals have no key-release),
//     so pushing uses a short sticky window instead of true held keys.
//   * No audio. A tiny beeper (kick / land / bail) or generated WAV loop
//     would add a lot of 90s arcade feel without external assets.
//   * Ramps are piecewise-linear; there are no vert walls, banks with
//     momentum, or a bowl. Rails are straight segments only.
//   * NPCs are scenery with a bump/bail rule, not AI -- they walk fixed
//     ranges and never react beyond pausing after a bump.
//   * Scoring is flat per-trick with a chain multiplier; no style meter,
//     manual (nose/tail) system, or trick-linking bonuses like THPS.
//   * Best score lives only in memory; persisting it to a file, adding
//     gamepad support, and a proper level editor would be next steps.
// ============================================================================
