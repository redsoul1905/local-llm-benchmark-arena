// ============================================================================
//  SKATEPARK '98 -- a late-90s California boardwalk skateboarding game
// ----------------------------------------------------------------------------
//  Build (Linux / macOS, no external assets or libraries needed):
//
//      g++ -std=c++17 -O2 -Wall -Wextra -o skateboarding skateboarding.cpp
//      ./skateboarding
//
//  The game renders to the terminal using ANSI 256-colour escape codes and
//  reads raw keypresses via termios. Everything -- physics, tricks, rails,
//  NPCs, scenery and HUD -- lives in this one file.
//
//  CONTROLS
//    A / D  or  Left / Right   move / turn (in the air: spin 180 deg)
//    W / Up                    pump (accelerate in facing direction)
//    S / Down                  brake (in the air: drop off a grind early)
//    SPACE                     ollie (in the air / on a grind: jump off)
//    J                         kickflip          (airborne only)
//    K                         heelflip          (airborne only)
//    L                         pop shove-it      (airborne only)
//    G                         grab (toggle)     (airborne only)
//    Q / E                     spin left / right (airborne only)
//    P / Esc                   pause             (Esc also quits from menus)
//    R                         restart run
//    Ctrl+C                    quit
// ============================================================================

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <map>
#include <poll.h>
#include <set>
#include <sstream>
#include <string>
#include <sys/ioctl.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <vector>

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------
static const float WORLD_WIDTH   = 240.0f;   // world width, in screen columns
static const float GRAVITY       = 55.0f;    // rows / second^2
static const float JUMP_VELOCITY = 26.0f;    // ollie launch speed (up)
static const float MAX_SPEED     = 28.0f;    // columns / second
static const float ACCEL         = 42.0f;    // ground acceleration
static const float BRAKE_DECEL   = 48.0f;
static const float GROUND_FRICTION = 16.0f;  // deceleration when coasting
static const float AIR_DRAG      = 2.0f;
static const float FLIP_SPEED    = 900.0f;   // board flip, degrees / second
static const float SPIN_SPEED    = 540.0f;   // rider spin, degrees / second
static const float SHOVE_SPEED   = 720.0f;   // shove-it rotation, deg / second
static const float RUN_TIME_SECONDS = 90.0f; // length of one run

static const int HUD_TOP = 3;    // rows reserved at the top for the HUD
static const int HUD_BOTTOM = 3; // rows reserved at the bottom for controls

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
static float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

static std::string padScore(int v, int width) {
    std::string s = std::to_string(std::max(0, v));
    if (static_cast<int>(s.size()) < width) s = std::string(width - s.size(), '0') + s;
    return s;
}

static std::string formatTime(float seconds) {
    int total = std::max(0, static_cast<int>(std::ceil(seconds)));
    std::ostringstream oss;
    oss << (total / 60) << ':';
    oss.width(2);
    oss.fill('0');
    oss << (total % 60);
    return oss.str();
}

static std::chrono::steady_clock::time_point g_programStart =
    std::chrono::steady_clock::now();

static double nowSeconds() {
    return std::chrono::duration<double>(
               std::chrono::steady_clock::now() - g_programStart)
        .count();
}

// ---------------------------------------------------------------------------
// Terminal handling (POSIX raw mode + size). Rendering uses ANSI codes, so
// no graphics library is required.
// ---------------------------------------------------------------------------
struct TerminalGuard {
    termios orig{};
    bool active = false;

    TerminalGuard() {
        if (::tcgetattr(STDIN_FILENO, &orig) == 0) {
            termios raw = orig;
            raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO | ISIG));
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            if (::tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) active = true;
        }
        std::cout << "\033[?25l" << std::flush; // hide cursor
    }
    ~TerminalGuard() {
        if (active) ::tcsetattr(STDIN_FILENO, TCSANOW, &orig);
        std::cout << "\033[?25h\033[0m" << std::flush; // show cursor, reset colours
    }
    TerminalGuard(const TerminalGuard&) = delete;
    TerminalGuard& operator=(const TerminalGuard&) = delete;
};

static void getTerminalSize(int &cols, int &rows) {
    winsize ws{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        cols = ws.ws_col;
        rows = ws.ws_row;
    } else {
        const char *c = std::getenv("COLUMNS");
        const char *r = std::getenv("LINES");
        cols = c ? std::atoi(c) : 80;
        rows = r ? std::atoi(r) : 24;
    }
}

// ---------------------------------------------------------------------------
// Input
//
// Terminals deliver key *presses* only -- there is no key-release event.
// We therefore keep a key "held" for a short window after its last press
// and rely on the OS key-repeat to refresh it. That makes held movement
// keys feel natural while pressed[] gives clean edge-triggered actions
// (ollie, tricks, pause, ...).
// ---------------------------------------------------------------------------
enum class Key { Left, Right, Up, Down, Space, Enter, Escape, Q, W, A, S, D,
                 E, J, K, L, G, P, R, Unknown };

static std::set<Key> g_held;
static std::vector<Key> g_pressed;
static std::map<Key, double> g_keyLastSeen;
static bool g_quitRequested = false;

static void pressKey(Key k) {
    if (k == Key::Unknown) return;
    g_held.insert(k);
    g_keyLastSeen[k] = nowSeconds();
    g_pressed.push_back(k);
}

static bool wasPressed(Key k) {
    return std::find(g_pressed.begin(), g_pressed.end(), k) != g_pressed.end();
}
static bool isHeld(Key k) { return g_held.count(k) > 0; }

static void expireHeldKeys() {
    double now = nowSeconds();
    for (auto it = g_keyLastSeen.begin(); it != g_keyLastSeen.end();) {
        if (now - it->second > 0.15) {
            g_held.erase(it->first);
            it = g_keyLastSeen.erase(it);
        } else {
            ++it;
        }
    }
}

static void pollInput() {
    struct pollfd pfd;
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (::poll(&pfd, 1, 0) <= 0) return;

    char buf[128];
    ssize_t n = ::read(STDIN_FILENO, buf, sizeof(buf));
    if (n <= 0) return;

    for (ssize_t i = 0; i < n;) {
        unsigned char c = static_cast<unsigned char>(buf[i]);
        if (c == 27 && i + 2 < n && (buf[i + 1] == '[' || buf[i + 1] == 'O')) {
            Key k = Key::Unknown;
            switch (buf[i + 2]) {
                case 'A': k = Key::Up; break;
                case 'B': k = Key::Down; break;
                case 'C': k = Key::Right; break;
                case 'D': k = Key::Left; break;
            }
            pressKey(k);
            i += 3;
        } else if (c == '\n' || c == '\r') {
            pressKey(Key::Enter);
            ++i;
        } else if (c == ' ') {
            pressKey(Key::Space);
            ++i;
        } else if (c == 3) { // Ctrl+C
            g_quitRequested = true;
            ++i;
        } else if (c >= 32 && c < 127) {
            switch (std::tolower(static_cast<char>(c))) {
                case 'q': pressKey(Key::Q); break;
                case 'w': pressKey(Key::W); break;
                case 'a': pressKey(Key::A); break;
                case 's': pressKey(Key::S); break;
                case 'd': pressKey(Key::D); break;
                case 'e': pressKey(Key::E); break;
                case 'j': pressKey(Key::J); break;
                case 'k': pressKey(Key::K); break;
                case 'l': pressKey(Key::L); break;
                case 'g': pressKey(Key::G); break;
                case 'p': pressKey(Key::P); break;
                case 'r': pressKey(Key::R); break;
            }
            ++i;
        } else {
            ++i;
        }
    }
}

// ---------------------------------------------------------------------------
// World geometry: terrain height, rails, decorations, NPCs
// ---------------------------------------------------------------------------
struct Rail {
    float x0, x1;   // world span
    float height;   // above the base ground line
};

struct Npc {
    float x = 0, dir = 1, speed = 3, bob = 0, startleTimer = 0;
    int colour = 208;
};

static std::vector<Rail> g_rails;
static std::vector<Npc> g_npcs;
static std::vector<float> g_palmX = {15, 65, 130, 185, 230};
static std::vector<float> g_benchX = {25, 90, 150, 210};
static std::vector<float> g_umbrellaX = {45, 140, 195};
static std::vector<float> g_flagX = {35, 110, 170, 220};
static std::vector<std::pair<float, const char*>> g_signs = {
    {30, "SKATEPARK"}, {100, "PISMO BEACH"}, {200, "EST. 1998"}};

// Terrain: base flat ground with two kick ramps and one raised deck.
// Returns height above the base ground line, in screen rows.
static float groundHeightAt(float x) {
    if (x < 6.0f || x > WORLD_WIDTH - 6.0f) return 0.0f; // fenced-off ends
    // Raised deck: 4 rows high, with 4-column entry/exit slopes.
    if (x >= 86 && x < 90) return (x - 86.0f) / 4.0f * 4.0f;
    if (x >= 90 && x <= 120) return 4.0f;
    if (x > 120 && x <= 124) return 4.0f - (x - 120.0f) / 4.0f * 4.0f;
    // Big ramp pair: up 40->50, down 50->60 (peak 3 rows).
    if (x >= 40 && x < 50) return (x - 40.0f) / 10.0f * 3.0f;
    if (x >= 50 && x <= 60) return 3.0f - (x - 50.0f) / 10.0f * 3.0f;
    // Small ramp pair: up 160->170, down 170->180 (peak 2.5 rows).
    if (x >= 160 && x < 170) return (x - 160.0f) / 10.0f * 2.5f;
    if (x >= 170 && x <= 180) return 2.5f - (x - 170.0f) / 10.0f * 2.5f;
    return 0.0f;
}

static void initWorld() {
    g_rails = {
        {20, 55, 3.2f},   // long flat rail over the big ramp
        {80, 110, 5.5f},  // rail above the deck
        {135, 165, 3.2f}, // mid-park rail
        {190, 225, 3.6f}, // far rail
    };
    const float starts[] = {18, 45, 75, 115, 150, 200};
    const int colours[] = {208, 75, 220, 47, 213, 202};
    g_npcs.clear();
    for (int i = 0; i < 6; ++i) {
        Npc n;
        n.x = starts[i];
        n.dir = (i % 2 == 0) ? 1.0f : -1.0f;
        n.speed = 2.0f + 0.4f * static_cast<float>(i % 3);
        n.colour = colours[i];
        g_npcs.push_back(n);
    }
}

// ---------------------------------------------------------------------------
// Player state
// ---------------------------------------------------------------------------
struct Player {
    float x = 18, y = 0, vx = 0, vy = 0; // y = height above local ground
    int facing = 1;                       // -1 left, +1 right
    bool grounded = true;
    bool grinding = false;
    const Rail *rail = nullptr;
    float grindTime = 0;
    bool grindBanked = true;
    bool bailing = false;
    float bailTimer = 0;
    float flipAngle = 0, flipTarget = 0;   // board flip
    float spinAngle = 0, spinTarget = 0;   // rider spin
    float shoveAngle = 0, shoveTarget = 0; // shove-it rotation
    bool grabHeld = false;
};

static Player g_player;

// ---------------------------------------------------------------------------
// Game state, scoring
// ---------------------------------------------------------------------------
enum class GameState { Title, Playing, Paused, GameOver };

static GameState g_state = GameState::Title;
static int g_score = 0, g_bestScore = 0;
static int g_tricksLanded = 0, g_bailCount = 0;
static float g_runTimer = RUN_TIME_SECONDS;
static float g_camX = 0;
static float g_animTime = 0;
static std::string g_feedback;
static float g_feedbackTimer = 0;

// Pending (unbanked) combo: tricks done since the last landing.
static std::vector<std::string> g_pendingNames;
static float g_pendingPoints = 0;

static void setFeedback(const std::string &text) {
    g_feedback = text;
    g_feedbackTimer = 2.5f;
}

static void resetPlayer() {
    g_player = Player();
    g_pendingNames.clear();
    g_pendingPoints = 0;
}

static void startGame() {
    resetPlayer();
    g_score = 0;
    g_tricksLanded = 0;
    g_bailCount = 0;
    g_runTimer = RUN_TIME_SECONDS;
    g_camX = 0;
    initWorld(); // also resets walkers to their start spots
    setFeedback("DROP IN!  Have a good session.");
    g_state = GameState::Playing;
}

// ===========================================================================
// SCORING & COMBOS
// Tricks accumulate into a pending chain while airborne / grinding. A clean
// landing banks the whole chain, multiplied by 1 + 0.25 per extra trick.
// Bailing throws the pending chain away. Grind time is converted to points
// when the grind ends and rides along in the pending chain.
// ===========================================================================
static void addPendingTrick(const std::string &name, float points) {
    g_pendingNames.push_back(name);
    g_pendingPoints += points;
}

static std::string joinNames() {
    std::ostringstream oss;
    for (size_t i = 0; i < g_pendingNames.size(); ++i) {
        if (i) oss << " + ";
        oss << g_pendingNames[i];
    }
    return oss.str();
}

static void bankPendingTricks() {
    if (g_pendingNames.empty()) return;
    float multiplier = 1.0f + 0.25f * static_cast<float>(g_pendingNames.size() - 1);
    int points = static_cast<int>(std::lround(g_pendingPoints * multiplier));
    g_score += points;
    g_bestScore = std::max(g_bestScore, g_score);
    g_tricksLanded += static_cast<int>(g_pendingNames.size());
    std::ostringstream oss;
    oss << joinNames() << "  +" << points << " PTS";
    if (g_pendingNames.size() > 1)
        oss << "  (x" << g_pendingNames.size() << " COMBO!)";
    setFeedback(oss.str());
    g_pendingNames.clear();
    g_pendingPoints = 0;
}

static void bankGrind() {
    if (g_player.grindBanked) return;
    g_player.grindBanked = true;
    if (g_player.grindTime > 0.25f) {
        std::ostringstream oss;
        oss << "Rail Grind " << std::fixed << std::setprecision(1)
            << g_player.grindTime << "s";
        addPendingTrick(oss.str(), 150.0f + g_player.grindTime * 120.0f);
    }
}

// ===========================================================================
// TRICKS
// Spins, flips and shove-its are tracked as target angles that animate
// toward completion while airborne. Landing with an unfinished flip, or
// with a spin that is not a multiple of 360 degrees, is a bail. Grabs are
// toggled and simply ride along in the pending chain.
// ===========================================================================
static bool angleIncomplete(float current, float target) {
    return std::fabs(current - target) > 6.0f;
}
static bool angleUnaligned(float angle) {
    float rem = std::fmod(std::fabs(angle), 360.0f);
    return rem > 6.0f && rem < 354.0f;
}

static void startBail(const std::string &reason) {
    g_player.bailing = true;
    g_player.bailTimer = 1.2f;
    g_player.grinding = false;
    g_player.grabHeld = false;
    g_player.vy = 6.0f;
    g_player.vx *= 0.3f;
    ++g_bailCount;
    g_pendingNames.clear();
    g_pendingPoints = 0;
    setFeedback("BAILED! " + reason + "  Combo lost.");
}

static void respawnPlayer() {
    g_player.x = 18;
    g_player.y = 0;
    g_player.vx = 0;
    g_player.vy = 0;
    g_player.facing = 1;
    g_player.grounded = true;
    g_player.grinding = false;
    g_player.bailing = false;
    g_player.flipAngle = g_player.flipTarget = 0;
    g_player.spinAngle = g_player.spinTarget = 0;
    g_player.shoveAngle = g_player.shoveTarget = 0;
    g_player.grabHeld = false;
    g_player.grindTime = 0;
    g_player.grindBanked = true;
    g_player.rail = nullptr;
}

// Called when the board touches the ground after being airborne.
static void land() {
    g_player.y = 0;
    g_player.vy = 0;
    g_player.grounded = true;
    if (!g_pendingNames.empty()) {
        if (angleIncomplete(g_player.flipAngle, g_player.flipTarget) ||
            angleUnaligned(g_player.flipAngle)) {
            startBail("Incomplete flip!");
            return;
        }
        if (angleIncomplete(g_player.spinAngle, g_player.spinTarget) ||
            angleUnaligned(g_player.spinAngle)) {
            startBail("You didn't land the spin!");
            return;
        }
        bankPendingTricks();
    }
    // Reset rotation bookkeeping for the next ollie.
    g_player.flipAngle = g_player.flipTarget = 0;
    g_player.spinAngle = g_player.spinTarget = 0;
    g_player.shoveAngle = g_player.shoveTarget = 0;
    g_player.grabHeld = false;
}

// ===========================================================================
// MOVEMENT & PHYSICS
// Ground: A/D (or arrows) accelerate and set facing; W pumps in the facing
// direction; S brakes; coasting applies friction. Ramps raise the ground
// under you; fast downhill drops launch you into the air. Airborne: gravity
// acts, A/D give air control, and rails can be caught. Grinding: speed is
// kept, friction is low, SPACE ollies off and S drops off early.
// ===========================================================================
static void doOllie() {
    if (g_player.grinding) {
        bankGrind();
        g_player.grinding = false;
        g_player.rail = nullptr;
        g_player.vy = JUMP_VELOCITY * 0.9f;
        g_player.y = std::max(g_player.y, 0.1f);
        g_player.grounded = false;
        return;
    }
    if (g_player.grounded) {
        g_player.vy = JUMP_VELOCITY;
        g_player.y = 0.01f;
        g_player.grounded = false;
    }
}

static void enterGrind(const Rail &rail) {
    g_player.grinding = true;
    g_player.grounded = false;
    g_player.rail = &rail;
    g_player.grindTime = 0;
    g_player.grindBanked = false;
    g_player.vy = 0;
    g_player.y = rail.height - groundHeightAt(g_player.x);
    setFeedback("GRINDING!  SPACE to jump off, S to drop.");
}

static void updatePlayer(float dt) {
    Player &p = g_player;

    // --- Bail tumble: physics only, no input, then respawn. ---
    if (p.bailing) {
        p.bailTimer -= dt;
        p.vy -= GRAVITY * dt;
        p.y += p.vy * dt;
        p.x = clampf(p.x + p.vx * dt, 4.0f, WORLD_WIDTH - 4.0f);
        if (p.y <= 0) { p.y = 0; p.vy = 0; }
        if (p.bailTimer <= 0) respawnPlayer();
        return;
    }

    // --- Ollie (ground) / jump off (grind). ---
    if (wasPressed(Key::Space)) doOllie();

    // --- Grinding. ---
    if (p.grinding && p.rail) {
        p.grindTime += dt;
        if (isHeld(Key::Left)) p.vx -= ACCEL * 0.4f * dt;
        if (isHeld(Key::Right)) p.vx += ACCEL * 0.4f * dt;
        p.vx -= p.vx * 0.25f * dt; // low rolling friction on the rail
        p.vx = clampf(p.vx, -MAX_SPEED, MAX_SPEED);
        if (wasPressed(Key::Down)) { // drop off early, keep the grind points
            bankGrind();
            p.grinding = false;
            p.rail = nullptr;
            p.grounded = false;
            p.vy = 0;
            return;
        }
        p.x += p.vx * dt;
        p.y = p.rail->height - groundHeightAt(p.x);
        if (p.x < p.rail->x0 - 0.5f || p.x > p.rail->x1 + 0.5f) { // ran off the end
            bankGrind();
            p.grinding = false;
            p.rail = nullptr;
            p.grounded = false;
            p.vy = 0;
        }
        return;
    }

    // --- Airborne. ---
    if (!p.grounded) {
        // Tricks (edge-triggered).
        if (wasPressed(Key::J)) {
            p.flipTarget += 360.0f;
            addPendingTrick("Kickflip", 100.0f);
        }
        if (wasPressed(Key::K)) {
            p.flipTarget += 360.0f;
            addPendingTrick("Heelflip", 120.0f);
        }
        if (wasPressed(Key::L)) {
            p.shoveTarget += 180.0f;
            addPendingTrick("Pop Shove-It", 80.0f);
        }
        if (wasPressed(Key::G)) {
            if (!p.grabHeld) {
                p.grabHeld = true;
                addPendingTrick("Indie Grab", 90.0f);
            } else {
                p.grabHeld = false;
            }
        }
        if (wasPressed(Key::A) || wasPressed(Key::Left) || wasPressed(Key::Q)) {
            p.spinTarget -= 180.0f;
            addPendingTrick("180 Spin", 60.0f);
        }
        if (wasPressed(Key::D) || wasPressed(Key::Right) || wasPressed(Key::E)) {
            p.spinTarget += 180.0f;
            addPendingTrick("180 Spin", 60.0f);
        }
        // Animate rotations toward their targets.
        if (p.flipAngle < p.flipTarget)
            p.flipAngle = std::min(p.flipTarget, p.flipAngle + FLIP_SPEED * dt);
        if (p.spinAngle < p.spinTarget)
            p.spinAngle = std::min(p.spinTarget, p.spinAngle + SPIN_SPEED * dt);
        else if (p.spinAngle > p.spinTarget)
            p.spinAngle = std::max(p.spinTarget, p.spinAngle - SPIN_SPEED * dt);
        if (p.shoveAngle < p.shoveTarget)
            p.shoveAngle = std::min(p.shoveTarget, p.shoveAngle + SHOVE_SPEED * dt);

        // Air control.
        if (isHeld(Key::Left)) p.vx -= ACCEL * 0.45f * dt;
        if (isHeld(Key::Right)) p.vx += ACCEL * 0.45f * dt;
        if (isHeld(Key::Up)) p.vx += p.facing * ACCEL * 0.3f * dt;
        p.vx -= p.vx * AIR_DRAG * dt * 0.1f;
        p.vx = clampf(p.vx, -MAX_SPEED, MAX_SPEED);

        float prevY = p.y;
        p.vy -= GRAVITY * dt;
        p.y += p.vy * dt;
        p.x += p.vx * dt;

        // Rail catch: falling through the rail's height while over its span.
        if (p.vy < 0) {
            for (const Rail &rail : g_rails) {
                float localH = rail.height - groundHeightAt(p.x);
                if (p.x >= rail.x0 && p.x <= rail.x1 &&
                    prevY >= localH - 0.01f && p.y <= localH &&
                    std::fabs(p.vx) > 3.0f) {
                    enterGrind(rail);
                    return;
                }
            }
        }
        if (p.y <= 0) { land(); return; }
        p.x = clampf(p.x, 4.0f, WORLD_WIDTH - 4.0f);
        return;
    }

    // --- Grounded. ---
    float prevGroundH = groundHeightAt(p.x);
    if (isHeld(Key::Left)) { p.vx -= ACCEL * dt; p.facing = -1; }
    if (isHeld(Key::Right)) { p.vx += ACCEL * dt; p.facing = 1; }
    if (isHeld(Key::Up)) p.vx += p.facing * ACCEL * 0.6f * dt; // pump
    if (isHeld(Key::Down)) {
        if (p.vx > 0) p.vx = std::max(0.0f, p.vx - BRAKE_DECEL * dt);
        else p.vx = std::min(0.0f, p.vx + BRAKE_DECEL * dt);
    } else {
        // Rolling friction when no drive input.
        if (p.vx > 0) p.vx = std::max(0.0f, p.vx - GROUND_FRICTION * dt);
        else if (p.vx < 0) p.vx = std::min(0.0f, p.vx + GROUND_FRICTION * dt);
    }
    p.vx = clampf(p.vx, -MAX_SPEED, MAX_SPEED);
    p.x += p.vx * dt;
    if (p.x < 4.0f) { p.x = 4.0f; p.vx = 0; }
    if (p.x > WORLD_WIDTH - 4.0f) { p.x = WORLD_WIDTH - 4.0f; p.vx = 0; }

    // Fast downhill drop (e.g. off the deck) launches you.
    float newGroundH = groundHeightAt(p.x);
    if (prevGroundH - newGroundH > 1.2f && std::fabs(p.vx) > 9.0f) {
        p.grounded = false;
        p.vy = std::fabs(p.vx) * 0.30f;
        p.y = 0.01f;
        setFeedback("LAUNCH!");
    }
}

static void updateNpcs(float dt) {
    for (Npc &n : g_npcs) {
        if (n.startleTimer > 0) {
            n.startleTimer -= dt;
            continue;
        }
        n.bob += dt * 8.0f;
        n.x += n.dir * n.speed * dt;
        if (n.x < 8.0f) { n.x = 8.0f; n.dir = 1; }
        if (n.x > WORLD_WIDTH - 8.0f) { n.x = WORLD_WIDTH - 8.0f; n.dir = -1; }
    }
    // Bump: running into a pedestrian costs speed (and a startled walker).
    for (Npc &n : g_npcs) {
        if (n.startleTimer > 0) continue;
        if (std::fabs(g_player.x - n.x) < 1.2f && g_player.y < 2.0f &&
            !g_player.bailing) {
            n.startleTimer = 0.7f;
            g_player.vx *= (std::fabs(g_player.vx) > 18.0f) ? 0.4f : 0.7f;
            if (std::fabs(g_player.vx) > 8.0f) setFeedback("OUCH!  Watch the walkers.");
        }
    }
}

// Screen dimensions, refreshed from the terminal every frame.
static int g_scrW = 80, g_scrH = 24;

static void updateGame(float dt) {
    if (g_feedbackTimer > 0) g_feedbackTimer -= dt;

    if (g_state == GameState::Playing) {
        g_runTimer -= dt;
        if (g_runTimer <= 0) {
            g_runTimer = 0;
            g_state = GameState::GameOver;
            return;
        }
        updatePlayer(dt);
        updateNpcs(dt);
    } else {
        updateNpcs(dt); // keep the boardwalk alive behind menus
    }

    // Follow camera: smooth chase, clamped to the world.
    float target = g_player.x - static_cast<float>(g_scrW) / 2.0f;
    float maxCam = std::max(0.0f, WORLD_WIDTH - static_cast<float>(g_scrW));
    g_camX += (clampf(target, 0.0f, maxCam) - g_camX) * std::min(1.0f, dt * 5.0f);
    g_camX = clampf(g_camX, 0.0f, maxCam);
}

// ===========================================================================
// RENDERING
// The scene is drawn into a character + 256-colour cell buffer, then flushed
// with one ANSI pass. Layers, back to front: sunset sky, shimmering ocean,
// pier and distant palms (parallax), foreground ground (ramps/deck shaped by
// groundHeightAt), decorations, rails, NPCs, player, HUD.
// ===========================================================================
struct Cell {
    char ch = ' ';
    int fg = 250;
    int bg = 16;
};

static std::vector<std::vector<Cell>> g_buf;

static void setCell(int x, int y, char ch, int fg, int bg) {
    if (x >= 0 && x < g_scrW && y >= 0 && y < g_scrH)
        g_buf[static_cast<size_t>(y)][static_cast<size_t>(x)] = {ch, fg, bg};
}

static void drawText(int x, int y, const std::string &text, int fg, int bg) {
    for (size_t i = 0; i < text.size(); ++i)
        setCell(x + static_cast<int>(i), y, text[i], fg, bg);
}

static void drawCentered(int y, const std::string &text, int fg, int bg) {
    drawText((g_scrW - static_cast<int>(text.size())) / 2, y, text, fg, bg);
}

static int playTop() { return HUD_TOP; }
static int playBottom() { return g_scrH - HUD_BOTTOM; }
static int groundRow() { return playBottom() - 4; }
static int horizonRow() { return groundRow() - 7; }

static int worldToScreenX(float wx) {
    return static_cast<int>(std::lround(wx - g_camX));
}

static void flushScreen() {
    std::cout << "\033[H";
    int curFg = -1, curBg = -1;
    for (int y = 0; y < g_scrH; ++y) {
        for (int x = 0; x < g_scrW; ++x) {
            const Cell &c = g_buf[static_cast<size_t>(y)][static_cast<size_t>(x)];
            if (c.fg != curFg || c.bg != curBg) {
                std::cout << "\033[38;5;" << c.fg << "m\033[48;5;" << c.bg << "m";
                curFg = c.fg;
                curBg = c.bg;
            }
            std::cout << c.ch;
        }
        if (y + 1 < g_scrH) std::cout << '\n';
    }
    std::cout << std::flush;
}

static void fillSkyGradient(int top, int bottom) {
    static const int palette[] = {53, 89, 125, 135, 165, 203, 209, 210};
    for (int y = top; y < bottom; ++y) {
        float t = (bottom <= top) ? 0.0f
                                  : static_cast<float>(y - top) / static_cast<float>(bottom - top);
        int idx = std::min(static_cast<int>(t * 7.999f), 7);
        for (int x = 0; x < g_scrW; ++x)
            setCell(x, y, ' ', 250, palette[idx]);
    }
}

static void renderBackground() {
    int top = playTop(), horizon = horizonRow(), ground = groundRow();
    fillSkyGradient(top, horizon);

    // Low sun over the ocean (parallax: barely moves with the camera).
    int sunX = 35 - static_cast<int>(g_camX * 0.1f);
    int sunY = horizon - 3;
    for (int dy = -3; dy <= 3; ++dy)
        for (int dx = -3; dx <= 3; ++dx)
            if (dx * dx + dy * dy <= 9) setCell(sunX + dx, sunY + dy, ' ', 220, 220);

    // Drifting clouds.
    for (int i = 0; i < 4; ++i) {
        int cx = static_cast<int>(std::fmod(
            i * 47.0f - g_camX * 0.25f + g_animTime * 1.2f, g_scrW + 40.0f)) - 20;
        int cy = top + 2 + (i * 2) % 5;
        drawText(cx, cy, "   _--_   ", 255, 255);
        drawText(cx + 1, cy + 1, " _------_ ", 255, 255);
    }

    // Shimmering ocean band between horizon and ground.
    for (int y = horizon; y < ground; ++y) {
        for (int x = 0; x < g_scrW; ++x) {
            int bg = (y % 2 == 0) ? 17 : 24;
            char ch = ((x * 3 + static_cast<int>(g_animTime * 2) + y * 5) % 7 == 0)
                          ? '~' : ' ';
            setCell(x, y, ch, 31, bg);
        }
    }

    // Distant pier silhouette on the horizon.
    int pierOffset = -static_cast<int>(g_camX * 0.2f) % 8;
    for (int x = pierOffset; x < g_scrW; x += 8) {
        drawText(x, horizon - 1, "____", 17, 17);
        for (int d = 0; d < 3; ++d) setCell(x + 1, horizon + d, '|', 17, 17);
    }

    // Seagulls drifting on parallax.
    for (int i = 0; i < 5; ++i) {
        float gx = std::fmod(i * 53.0f + g_animTime * 6.0f - g_camX * 0.5f,
                             WORLD_WIDTH + 40.0f) - 20.0f;
        int row = top + 3 + (i * 2) % 5 + static_cast<int>(std::sin(g_animTime * 1.7f + i * 2.0f));
        const char *flap = (static_cast<int>(g_animTime * 5 + i) % 2 == 0) ? "v" : "/\\";
        drawText(static_cast<int>(gx), row, flap, 255, 255);
    }
}

static void renderGround() {
    int ground = groundRow();
    for (int x = 0; x < g_scrW; ++x) {
        float wx = g_camX + static_cast<float>(x);
        int top = ground - static_cast<int>(std::lround(groundHeightAt(wx)));
        for (int y = top; y < playBottom(); ++y) {
            if (y == top) {
                // Surface row: lighter concrete, marked edge on slopes.
                setCell(x, y, '_', 180, 240);
            } else {
                char ch = ((x * 5 + y * 3) % 11 == 0) ? '.' : ' ';
                setCell(x, y, ch, 244, 236);
            }
        }
    }
}

static void renderDecorations() {
    int ground = groundRow();

    for (float px : g_palmX) { // palms sway gently with the breeze
        int sx = worldToScreenX(px);
        int base = ground - static_cast<int>(std::lround(groundHeightAt(px)));
        for (int i = 1; i <= 9; ++i) {
            int sway = (i > 6) ? static_cast<int>(std::sin(g_animTime * 1.5f + px) * 1.0f) : 0;
            setCell(sx + sway, base - i, '|', 130, 240);
        }
        int top = base - 10;
        int sway = static_cast<int>(std::sin(g_animTime * 1.5f + px) * 1.0f);
        drawText(sx - 3 + sway, top, "*\\/  \\/*", 48, 240);
        drawText(sx - 2 + sway, top - 1, "  *  ", 48, 240);
    }
    for (float bx : g_benchX) {
        int sx = worldToScreenX(bx);
        int base = ground - static_cast<int>(std::lround(groundHeightAt(bx)));
        drawText(sx, base - 1, "=====", 166, 240);
        setCell(sx + 1, base, '|', 166, 236);
        setCell(sx + 3, base, '|', 166, 236);
    }
    for (float ux : g_umbrellaX) {
        int sx = worldToScreenX(ux);
        int base = ground - static_cast<int>(std::lround(groundHeightAt(ux)));
        setCell(sx, base - 1, '|', 250, 240);
        setCell(sx, base - 2, '|', 250, 240);
        drawText(sx - 3, base - 3, "/\\/\\/\\/\\", 203, 240);
    }
    for (float fx : g_flagX) {
        int sx = worldToScreenX(fx);
        int base = ground - static_cast<int>(std::lround(groundHeightAt(fx)));
        setCell(sx, base - 4, '|', 250, 240);
        const char *flag = (static_cast<int>(g_animTime * 4) % 2 == 0) ? ">>>" : " >>";
        drawText(sx + 1, base - 5, flag, 196, 240);
    }
    for (auto &sign : g_signs) {
        int sx = worldToScreenX(sign.first);
        int base = ground - static_cast<int>(std::lround(groundHeightAt(sign.first)));
        setCell(sx + 2, base - 1, '|', 250, 240);
        drawText(sx, base - 3, sign.second, 16, 220);
    }
}

static void renderRails() {
    int ground = groundRow();
    for (const Rail &rail : g_rails) {
        int y = ground - static_cast<int>(std::lround(rail.height));
        for (float wx = rail.x0; wx <= rail.x1; wx += 1.0f) {
            int sx = worldToScreenX(wx);
            setCell(sx, y, '=', 220, 240);
            if (static_cast<int>(wx) % 6 == 0) {
                int bottom = ground - static_cast<int>(std::lround(groundHeightAt(wx)));
                for (int yy = y + 1; yy < bottom; ++yy) setCell(sx, yy, '|', 250, 240);
            }
        }
    }
}

static void renderNpcs() {
    int ground = groundRow();
    for (const Npc &n : g_npcs) {
        int sx = worldToScreenX(n.x);
        int base = ground - static_cast<int>(std::lround(groundHeightAt(n.x)));
        setCell(sx, base - 2, 'o', n.colour, 240); // head
        setCell(sx, base - 1, '|', n.colour, 240); // body
        char leg = (static_cast<int>(n.bob) % 2 == 0) ? '/' : '\\';
        setCell(sx - 1, base, leg, n.colour, 236);
        setCell(sx + 1, base, n.dir > 0 ? '\\' : '/', n.colour, 236);
        if (n.startleTimer > 0) setCell(sx, base - 3, '!', 196, 240);
    }
}

static void renderPlayer() {
    const Player &p = g_player;
    int sx = worldToScreenX(p.x);
    int feet = groundRow() -
               static_cast<int>(std::lround(p.y + groundHeightAt(p.x)));

    // Bail tumble: a flailing rider and a board flying off separately.
    if (p.bailing) {
        setCell(sx, feet - 2, 'X', 196, 240);
        setCell(sx, feet - 1, '*', 196, 240);
        setCell(sx - 1, feet, '*', 196, 236);
        drawText(sx + 3, feet - 1, "===", 220, 240);
        return;
    }

    // Board shape from flip angle (horizontal / diagonal / vertical).
    std::string board;
    float flipRem = std::fmod(std::fabs(p.flipAngle), 360.0f);
    int phase = static_cast<int>(flipRem / 45.0f) % 8;
    bool flipping = std::fabs(p.flipAngle - p.flipTarget) > 0.5f;
    bool shoving = std::fmod(std::fabs(p.shoveAngle), 360.0f) > 6.0f &&
                   std::fmod(std::fabs(p.shoveAngle), 360.0f) < 354.0f;
    int boardOffset = 0;
    if (flipping) {
        board = (phase == 0 || phase == 4) ? "====" :
                (phase == 2 || phase == 6) ? "  | " : "/\\  ";
        if (phase == 3 || phase == 7) board = "\\/  ";
    } else if (shoving) {
        board = "/\\  ";
        boardOffset = (p.facing > 0) ? -1 : 1;
    } else {
        board = (p.facing > 0) ? "===>" : "<===";
    }
    drawText(sx - 2 + boardOffset, feet, board, 220, 240);
    if (p.grounded || p.grinding) { // wheels
        setCell(sx - 1, feet + 1, 'o', 250, 236);
        setCell(sx + 1, feet + 1, 'o', 250, 236);
    }

    // Legs.
    std::string legs;
    if (p.grinding) legs = "||";
    else if (!p.grounded) legs = (p.facing > 0) ? "/\\" : "\\/";
    else legs = (p.facing > 0) ? "/\\" : "\\/";
    drawText(sx - 1, feet - 1, legs, 214, 240);

    // Torso + arms (grab reaches down to the board).
    setCell(sx, feet - 2, '|', 39, 240);
    if (p.grabHeld) {
        setCell(sx + (p.facing > 0 ? 1 : -1), feet - 1, '/', 39, 240);
        setCell(sx, feet - 1, '|', 39, 240);
    } else {
        setCell(sx + (p.facing > 0 ? 1 : -1), feet - 2, '\\', 39, 240);
    }

    // Head.
    setCell(sx, feet - 3, 'o', 214, 240);
}

static void renderHud() {
    // Top bar.
    for (int x = 0; x < g_scrW; ++x) {
        setCell(x, 0, ' ', 250, 16);
        setCell(x, 1, ' ', 250, 16);
        setCell(x, 2, '-', 90, 16);
    }
    drawText(1, 0, "SCORE " + padScore(g_score, 6), 220, 16);
    drawText(18, 0, "BEST " + padScore(g_bestScore, 6), 93, 16);
    std::ostringstream combo;
    if (!g_pendingNames.empty())
        combo << "COMBO x" << g_pendingNames.size() << "  +" << static_cast<int>(g_pendingPoints) << " PENDING";
    else
        combo << "COMBO -";
    drawText(40, 0, combo.str(), 96, 16);
    drawText(g_scrW - 34, 0, "SPEED " + std::to_string(static_cast<int>(std::fabs(g_player.vx) * 2.2f)) + " mph", 94, 16);
    drawText(g_scrW - 16, 0, "TIME " + formatTime(g_runTimer), 196, 16);

    if (g_feedbackTimer > 0 && !g_feedback.empty()) {
        drawCentered(1, g_feedback, 220, 17);
    } else if (!g_pendingNames.empty()) {
        drawCentered(1, "PENDING: " + joinNames(), 93, 16);
    } else {
        drawCentered(1, "PISMO BEACH SKATEPARK  -  EST. 1998", 96, 16);
    }

    // Bottom controls bar.
    for (int y = g_scrH - HUD_BOTTOM; y < g_scrH; ++y)
        for (int x = 0; x < g_scrW; ++x) setCell(x, y, ' ', 250, 16);
    drawText(1, g_scrH - 3,
             "A/D or Arrows: move/turn    W/Up: pump    S/Down: brake    SPACE: ollie",
             250, 16);
    std::string stateStr = g_player.grinding ? "GRINDING"
                           : g_player.bailing ? "BAILED!"
                           : g_player.grounded ? "GROUND" : "AIR";
    drawText(1, g_scrH - 2,
             "AIR: J kickflip  K heelflip  L shove-it  G grab  A/D or Q/E spin    P pause  R restart",
             250, 16);
    drawText(g_scrW - 12, g_scrH - 2, "STATE: " + stateStr, 220, 16);
}

static void renderTitle() {
    fillSkyGradient(0, g_scrH * 2 / 3);
    int oceanTop = g_scrH * 2 / 3;
    for (int y = oceanTop; y < g_scrH; ++y)
        for (int x = 0; x < g_scrW; ++x)
            setCell(x, y, ((x * 3 + static_cast<int>(g_animTime * 2) + y) % 7 == 0) ? '~' : ' ',
                    31, (y % 2 == 0) ? 17 : 24);
    // Sun + a little ASCII skater.
    drawCentered(3, "SKATEPARK '98", 220, 210);
    drawCentered(5, "PISMO BEACH  -  CALIFORNIA BOARDWALK", 93, 135);
    const char *art[] = {
        "        o",
        "       /|\\",
        "      / | \\",
        "     /  |  \\",
        "    ====>=",
    };
    for (int i = 0; i < 5; ++i)
        drawCentered(8 + i, art[i], 220, 165);
    drawCentered(15, "Late-90s concrete, palm shade, and a 90-second run.", 250, 125);
    drawCentered(17, "Land tricks clean to bank combos. Bail and you lose them.", 250, 125);
    drawCentered(19, "Chain flips, spins and grabs -- catch rails for grinds.", 250, 125);
    if (static_cast<int>(g_animTime * 2) % 2 == 0)
        drawCentered(21, "PRESS ENTER TO DROP IN", 220, 203);
    drawCentered(g_scrH - 2, "A/D move  W pump  S brake  SPACE ollie  J/K/L tricks  G grab  Q/E spin  P pause  R restart",
                 250, 16);
}

static void renderGameOver() {
    for (int y = 0; y < g_scrH; ++y)
        for (int x = 0; x < g_scrW; ++x) setCell(x, y, ' ', 250, 16);
    drawCentered(6, "TIME'S UP!", 220, 16);
    drawCentered(9, "FINAL SCORE: " + padScore(g_score, 6), 93, 16);
    drawCentered(11, "BEST: " + padScore(g_bestScore, 6), 250, 16);
    std::ostringstream stats;
    stats << "Tricks landed: " << g_tricksLanded << "     Bails: " << g_bailCount;
    drawCentered(13, stats.str(), 250, 16);
    if (g_score >= g_bestScore && g_score > 0)
        drawCentered(15, "NEW BEST!  The boardwalk remembers.", 196, 16);
    if (static_cast<int>(g_animTime * 2) % 2 == 0)
        drawCentered(18, "PRESS ENTER OR R TO SKATE AGAIN", 220, 16);
    drawCentered(20, "Esc to quit", 90, 16);
}

static void renderPauseOverlay() {
    drawCentered(g_scrH / 2 - 1, " PAUSED ", 16, 220);
    drawCentered(g_scrH / 2 + 1, "P: resume    R: restart    Ctrl+C: quit", 250, 16);
}

static void render() {
    g_buf.assign(static_cast<size_t>(g_scrH), std::vector<Cell>(static_cast<size_t>(g_scrW)));

    if (g_state == GameState::Title) {
        renderTitle();
        flushScreen();
        return;
    }
    if (g_state == GameState::GameOver) {
        renderGameOver();
        flushScreen();
        return;
    }
    renderBackground();
    renderGround();
    renderDecorations();
    renderRails();
    renderNpcs();
    renderPlayer();
    renderHud();
    if (g_state == GameState::Paused) renderPauseOverlay();
    flushScreen();
}

static void handleMenuInput() {
    if (wasPressed(Key::Enter) || wasPressed(Key::Space)) startGame();
    else if (wasPressed(Key::Escape)) g_quitRequested = true;
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
int main() {
    TerminalGuard terminal;
    initWorld();
    getTerminalSize(g_scrW, g_scrH);

    auto lastFrame = std::chrono::steady_clock::now();
    while (!g_quitRequested) {
        getTerminalSize(g_scrW, g_scrH);
        pollInput();
        expireHeldKeys();

        auto frameStart = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(frameStart - lastFrame).count();
        lastFrame = frameStart;
        dt = clampf(dt, 0.001f, 0.05f);
        g_animTime += dt;

        if (g_scrW < 72 || g_scrH < 24) {
            g_buf.assign(static_cast<size_t>(g_scrH),
                         std::vector<Cell>(static_cast<size_t>(g_scrW)));
            for (auto &row : g_buf)
                for (auto &c : row) c = {' ', 250, 16};
            drawCentered(g_scrH / 2, "Terminal too small -- please resize to at least 72x24.",
                         220, 16);
            flushScreen();
            g_pressed.clear();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        switch (g_state) {
            case GameState::Title:
            case GameState::GameOver:
                handleMenuInput();
                break;
            case GameState::Playing:
                if (wasPressed(Key::P) || wasPressed(Key::Escape))
                    g_state = GameState::Paused;
                else if (wasPressed(Key::R))
                    startGame();
                break;
            case GameState::Paused:
                if (wasPressed(Key::P) || wasPressed(Key::Escape))
                    g_state = GameState::Playing;
                else if (wasPressed(Key::R))
                    startGame();
                break;
        }

        if (!g_quitRequested) updateGame(dt);
        render();
        g_pressed.clear();

        // Cap at ~60 fps.
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - frameStart)
                           .count();
        if (elapsed < 16)
            std::this_thread::sleep_for(std::chrono::milliseconds(16 - elapsed));
    }
    return 0;
}

// ============================================================================
// KNOWN LIMITATIONS & NEXT STEPS
// ----------------------------------------------------------------------------
//  * Terminal-only rendering: the "graphics" are ASCII/ANSI cells, so
//    sprites are chunky and there is no real 3D or sprite-sheet art.
//    A follow-up port to a proper 2D library (e.g. SDL2) would allow
//    drawn skaters, particle sparks on grinds, and a proper sound track.
//  * Keyboard input is press-based (termios has no key-release events), so
//    held keys are inferred from OS key-repeat; on a system with repeat
//    disabled, movement would feel steppy.
//  * Trick physics are deliberately arcade-simple: flips/spins are timed
//    angle animations rather than rigid-body board physics, and landing
//    quality only checks flip/spin completion, not body position.
//  * The world is one flat side-scrolling strip with ramps and a deck --
//    no bowls, vert ramps, ledges, or drop-ins, and NPCs are decorative
//    walkers with only a simple bump interaction.
//  * Scoring is a fixed table with a flat combo multiplier; a richer
//    system would weight trick difficulty, grind length, and link variety.
//  * The best score is kept in memory only; persisting it to a file and
//    adding a session timer display, replays, and more parks would be the
//    natural next steps.
// ============================================================================
