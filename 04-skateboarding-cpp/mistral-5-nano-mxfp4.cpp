// BOARDWALK SKATE - a self-contained, asset-free SDL2 skateboarding game.
// Build: g++ -std=c++17 -O2 skateboarding.cpp -o skateboarding $(pkg-config --cflags --libs sdl2)
// Run:   ./skateboarding
// Test:  ./skateboarding --self-test
// All art, including the bitmap font, is generated from code. No asset files are needed.

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#else
#include <SDL.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include <random>

namespace {

constexpr int WINDOW_W = 1280;
constexpr int WINDOW_H = 720;
constexpr float PIXELS_PER_UNIT = 52.0f;
constexpr float GRAVITY = 22.0f;
constexpr float FIXED_STEP = 1.0f / 60.0f;
constexpr float WORLD_MIN = 0.0f;
constexpr float WORLD_MAX = 180.0f;
constexpr float PI = 3.14159265358979323846f;

float clampf(float value, float low, float high) {
    return std::max(low, std::min(value, high));
}

float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

float smooth01(float t) {
    t = clampf(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float wrapAngle(float angle) {
    return std::atan2(std::sin(angle), std::cos(angle));
}

float positiveMod(float value, float modulus) {
    float result = std::fmod(value, modulus);
    return result < 0.0f ? result + modulus : result;
}

SDL_Color color(int r, int g, int b, int a = 255) {
    return SDL_Color{static_cast<Uint8>(r), static_cast<Uint8>(g),
                     static_cast<Uint8>(b), static_cast<Uint8>(a)};
}

SDL_Color mixColor(SDL_Color a, SDL_Color b, float t) {
    t = clampf(t, 0.0f, 1.0f);
    return color(static_cast<int>(lerp(a.r, b.r, t)),
                 static_cast<int>(lerp(a.g, b.g, t)),
                 static_cast<int>(lerp(a.b, b.b, t)),
                 static_cast<int>(lerp(a.a, b.a, t)));
}

// ---------------------------------------------------------------------------
// Tiny embedded 5x7 bitmap font. Each row uses the low five bits, left to right.
// ---------------------------------------------------------------------------
std::array<uint8_t, 7> glyph(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    switch (c) {
        case 'A': return {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11};
        case 'B': return {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E};
        case 'C': return {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E};
        case 'D': return {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E};
        case 'E': return {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F};
        case 'F': return {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10};
        case 'G': return {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F};
        case 'H': return {0x11,0x11,0x11,0x1F,0x11,0x11,0x11};
        case 'I': return {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E};
        case 'J': return {0x07,0x02,0x02,0x02,0x12,0x12,0x0C};
        case 'K': return {0x11,0x12,0x14,0x18,0x14,0x12,0x11};
        case 'L': return {0x10,0x10,0x10,0x10,0x10,0x10,0x1F};
        case 'M': return {0x11,0x1B,0x15,0x15,0x11,0x11,0x11};
        case 'N': return {0x11,0x19,0x15,0x13,0x11,0x11,0x11};
        case 'O': return {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E};
        case 'P': return {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10};
        case 'Q': return {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D};
        case 'R': return {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11};
        case 'S': return {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E};
        case 'T': return {0x1F,0x04,0x04,0x04,0x04,0x04,0x04};
        case 'U': return {0x11,0x11,0x11,0x11,0x11,0x11,0x0E};
        case 'V': return {0x11,0x11,0x11,0x11,0x11,0x0A,0x04};
        case 'W': return {0x11,0x11,0x11,0x15,0x15,0x15,0x0A};
        case 'X': return {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11};
        case 'Y': return {0x11,0x11,0x0A,0x04,0x04,0x04,0x04};
        case 'Z': return {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F};
        case '0': return {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E};
        case '1': return {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E};
        case '2': return {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F};
        case '3': return {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E};
        case '4': return {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02};
        case '5': return {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E};
        case '6': return {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E};
        case '7': return {0x1F,0x01,0x02,0x04,0x08,0x08,0x08};
        case '8': return {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E};
        case '9': return {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C};
        case '.': return {0,0,0,0,0,0x0C,0x0C};
        case ',': return {0,0,0,0,0x0C,0x04,0x08};
        case ':': return {0,0x0C,0x0C,0,0x0C,0x0C,0};
        case '!': return {0x04,0x04,0x04,0x04,0x04,0,0x04};
        case '?': return {0x0E,0x11,0x01,0x02,0x04,0,0x04};
        case '-': return {0,0,0,0x1F,0,0,0};
        case '+': return {0,0x04,0x04,0x1F,0x04,0x04,0};
        case '/': return {0x01,0x02,0x02,0x04,0x08,0x08,0x10};
        case '\'': return {0x04,0x04,0x08,0,0,0,0};
        case '"': return {0x0A,0x0A,0x0A,0,0,0,0};
        case '(': return {0x02,0x04,0x08,0x08,0x08,0x04,0x02};
        case ')': return {0x08,0x04,0x02,0x02,0x02,0x04,0x08};
        case '[': return {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E};
        case ']': return {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E};
        case '<': return {0x02,0x04,0x08,0x10,0x08,0x04,0x02};
        case '>': return {0x08,0x04,0x02,0x01,0x02,0x04,0x08};
        case '=': return {0,0,0x1F,0,0x1F,0,0};
        case '*': return {0,0x0A,0x04,0x1F,0x04,0x0A,0};
        case '#': return {0x0A,0x0A,0x1F,0x0A,0x1F,0x0A,0x0A};
        case '%': return {0x19,0x1A,0x02,0x04,0x08,0x0B,0x13};
        case '_': return {0,0,0,0,0,0,0x1F};
        default: return {0,0,0,0,0,0,0};
    }
}

int textWidth(const std::string& text, int scale) {
    if (text.empty()) return 0;
    return static_cast<int>(text.size()) * 6 * scale - scale;
}

void fillRect(SDL_Renderer* r, int x, int y, int w, int h, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_Rect rect{x, y, w, h};
    SDL_RenderFillRect(r, &rect);
}

void drawText(SDL_Renderer* r, const std::string& text, int x, int y,
              int scale, SDL_Color c) {
    int cursor = x;
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for (char original : text) {
        char ch = original;
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        auto rows = glyph(ch);
        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if (rows[row] & (1 << (4 - col))) {
                    SDL_Rect pixel{cursor + col * scale, y + row * scale, scale, scale};
                    SDL_RenderFillRect(r, &pixel);
                }
            }
        }
        cursor += 6 * scale;
    }
}

void drawTextCenter(SDL_Renderer* r, const std::string& text, int centerX,
                    int y, int scale, SDL_Color c) {
    drawText(r, text, centerX - textWidth(text, scale) / 2, y, scale, c);
}

void drawTextShadow(SDL_Renderer* r, const std::string& text, int x, int y,
                    int scale, SDL_Color c) {
    drawText(r, text, x + scale, y + scale, scale, color(8, 10, 25, 220));
    drawText(r, text, x, y, scale, c);
}

void drawTextCenterShadow(SDL_Renderer* r, const std::string& text, int centerX,
                          int y, int scale, SDL_Color c) {
    int x = centerX - textWidth(text, scale) / 2;
    drawTextShadow(r, text, x, y, scale, c);
}

struct Point {
    float x;
    float y;
};

void line(SDL_Renderer* r, float x1, float y1, float x2, float y2, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_RenderDrawLine(r, static_cast<int>(std::lround(x1)),
                       static_cast<int>(std::lround(y1)),
                       static_cast<int>(std::lround(x2)),
                       static_cast<int>(std::lround(y2)));
}

void thickLine(SDL_Renderer* r, float x1, float y1, float x2, float y2,
               int width, SDL_Color c) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    float length = std::sqrt(dx * dx + dy * dy);
    if (length < 0.001f) {
        if (width > 2) {
            SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
            SDL_Rect dot{static_cast<int>(x1) - width / 2,
                         static_cast<int>(y1) - width / 2, width, width};
            SDL_RenderFillRect(r, &dot);
        }
        return;
    }
    float nx = -dy / length;
    float ny = dx / length;
    for (int offset = -width / 2; offset <= width / 2; ++offset) {
        line(r, x1 + nx * offset, y1 + ny * offset,
             x2 + nx * offset, y2 + ny * offset, c);
    }
}

void circle(SDL_Renderer* r, float cx, float cy, float radius, SDL_Color c) {
    int rad = std::max(1, static_cast<int>(std::lround(radius)));
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for (int dy = -rad; dy <= rad; ++dy) {
        int dx = static_cast<int>(std::sqrt(std::max(0, rad * rad - dy * dy)));
        SDL_RenderDrawLine(r, static_cast<int>(cx) - dx, static_cast<int>(cy) + dy,
                           static_cast<int>(cx) + dx, static_cast<int>(cy) + dy);
    }
}

void fillPoly(SDL_Renderer* r, const std::vector<Point>& points, SDL_Color c) {
    if (points.size() < 3) return;
    float minY = points[0].y;
    float maxY = points[0].y;
    for (const auto& p : points) {
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    int firstY = std::max(0, static_cast<int>(std::floor(minY)));
    int lastY = std::min(WINDOW_H - 1, static_cast<int>(std::ceil(maxY)));
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    for (int y = firstY; y <= lastY; ++y) {
        std::vector<float> intersections;
        for (size_t i = 0; i < points.size(); ++i) {
            const Point& a = points[i];
            const Point& b = points[(i + 1) % points.size()];
            if ((a.y <= y && b.y > y) || (b.y <= y && a.y > y)) {
                float t = (y - a.y) / (b.y - a.y);
                intersections.push_back(a.x + t * (b.x - a.x));
            }
        }
        std::sort(intersections.begin(), intersections.end());
        for (size_t i = 0; i + 1 < intersections.size(); i += 2) {
            SDL_RenderDrawLine(r, static_cast<int>(std::lround(intersections[i])), y,
                               static_cast<int>(std::lround(intersections[i + 1])), y);
        }
    }
}

void polyOutline(SDL_Renderer* r, const std::vector<Point>& points, SDL_Color c, int width = 1) {
    for (size_t i = 0; i < points.size(); ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % points.size()];
        thickLine(r, a.x, a.y, b.x, b.y, width, c);
    }
}

std::vector<Point> rotatedRect(Point center, float width, float height, float angle) {
    float c = std::cos(angle);
    float s = std::sin(angle);
    float hw = width * 0.5f;
    float hh = height * 0.5f;
    std::vector<Point> local{{-hw,-hh}, {hw,-hh}, {hw,hh}, {-hw,hh}};
    std::vector<Point> result;
    for (const auto& p : local) {
        result.push_back({center.x + p.x * c - p.y * s,
                          center.y + p.x * s + p.y * c});
    }
    return result;
}

Point rotatePoint(Point p, Point center, float angle) {
    float c = std::cos(angle);
    float s = std::sin(angle);
    float dx = p.x - center.x;
    float dy = p.y - center.y;
    return {center.x + dx * c - dy * s, center.y + dx * s + dy * c};
}

// ---------------------------------------------------------------------------
// Terrain and world objects. Positive y is up; the player origin is the board.
// ---------------------------------------------------------------------------
float plateau(float x, float a, float b, float c, float d, float height) {
    if (x <= a || x >= d) return 0.0f;
    if (x < b) return height * smooth01((x - a) / (b - a));
    if (x <= c) return height;
    return height * (1.0f - smooth01((x - c) / (d - c)));
}

float groundHeight(float x) {
    float h = 0.0f;
    h += plateau(x, 32, 40, 46, 54, 2.4f);
    h += plateau(x, 74, 82, 88, 96, 2.0f);
    h += plateau(x, 116, 124, 130, 138, 3.0f);
    h += plateau(x, 154, 162, 168, 176, 2.2f);
    return h;
}

struct Rail {
    float x1;
    float x2;
    float y;
    std::string name;
};

enum class TrickType { Flip, Spin, Grab };

struct Trick {
    std::string name;
    int base = 0;
    TrickType type = TrickType::Flip;
    float duration = 0.4f;
    float elapsed = 0.0f;
    float angle = 0.0f;
    bool completed = false;
};

struct Player {
    float x = 10.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float facing = 1.0f;
    float lean = 0.0f;
    bool onGround = true;
    bool grinding = false;
    int railIndex = -1;
    float railCooldown = 0.0f;
    float airTime = 0.0f;
    float boardFlip = 0.0f;
    float spinAngle = 0.0f;
    bool flipUsed = false;
    bool spinUsed = false;
    bool grabUsed = false;
    bool grabHeld = false;
    std::vector<Trick> tricks;
    float grindDistance = 0.0f;
    float grindTime = 0.0f;
    bool grindAwarded = false;
    float bailAngle = 0.0f;
    float animTime = 0.0f;
};

struct NPC {
    float x;
    float direction;
    float speed;
    float phase;
    int shirt;
};

struct Particle {
    float x;
    float y;
    float vx;
    float vy;
    float life;
    float maxLife;
    float size;
    SDL_Color tint;
};

struct Input {
    bool left = false;
    bool right = false;
    bool grab = false;
    bool jumpPressed = false;
    bool flipPressed = false;
    bool spinPressed = false;
    bool grabPressed = false;
    bool enterPressed = false;
    bool restartPressed = false;
    bool pausePressed = false;

    void clearPressed() {
        jumpPressed = false;
        flipPressed = false;
        spinPressed = false;
        grabPressed = false;
        enterPressed = false;
        restartPressed = false;
        pausePressed = false;
    }
};

enum class GameMode { Start, Playing, Paused, Bailed };

class Game {
public:
    explicit Game(SDL_Renderer* renderer) : renderer(renderer), random(90210) {
        rails = {
            {16.0f, 26.0f, 1.00f, "50-50"},
            {58.0f, 66.0f, 1.20f, "BOARDRAIL"},
            {100.0f, 108.0f, 1.40f, "PIER RAIL"},
            {142.0f, 150.0f, 1.30f, "SUNSET RAIL"}
        };
        for (int i = 0; i < 11; ++i) {
            npcs.push_back(NPC{8.0f + i * 15.0f, (i % 2 == 0) ? 1.0f : -1.0f,
                               0.65f + (i % 3) * 0.18f, i * 0.73f, i % 5});
        }
        resetRun();
    }

    void resetRun() {
        p = Player{};
        p.x = 10.0f;
        p.y = groundHeight(p.x);
        p.onGround = true;
        score = 0;
        comboCount = 0;
        comboScore = 0.0f;
        comboTimer = 0.0f;
        feedback.clear();
        feedbackTimer = 0.0f;
        bailReason.clear();
        cameraX = 12.0f;
        cameraY = 0.0f;
        worldTime = 0.0f;
        particles.clear();
        for (size_t i = 0; i < npcs.size(); ++i) {
            npcs[i].x = 8.0f + static_cast<float>(i) * 15.0f;
            npcs[i].direction = (i % 2 == 0) ? 1.0f : -1.0f;
        }
    }

    void update(float dt, Input& input) {
        worldTime += dt;
        updateParticles(dt);
        updateNPCs(dt);

        // Start, restart, pause, and bailout flow.
        if (input.restartPressed) {
            resetRun();
            mode = GameMode::Playing;
            return;
        }
        if (input.enterPressed && mode != GameMode::Playing) {
            resetRun();
            mode = GameMode::Playing;
            return;
        }
        if (input.pausePressed && (mode == GameMode::Playing || mode == GameMode::Paused)) {
            mode = (mode == GameMode::Paused) ? GameMode::Playing : GameMode::Paused;
            return;
        }
        if (mode != GameMode::Playing) {
            if (mode == GameMode::Bailed) {
                p.bailAngle = std::min(1.45f, p.bailAngle + dt * 6.0f);
            }
            return;
        }

        p.animTime += dt;
        p.railCooldown = std::max(0.0f, p.railCooldown - dt);
        feedbackTimer = std::max(0.0f, feedbackTimer - dt);
        if (comboTimer > 0.0f) {
            comboTimer -= dt;
            if (comboTimer <= 0.0f) {
                comboTimer = 0.0f;
                comboCount = 0;
                comboScore = 0.0f;
            }
        }

        if (p.grinding) {
            updateGrind(dt, input);
        } else if (p.onGround) {
            updateGround(dt, input);
        } else {
            updateAir(dt, input);
        }
        updateCamera(dt);
    }

    void render() {
        if (!renderer) return;
        drawBackground();
        drawNPCs();
        drawGround();
        drawRails();
        drawParticles();
        drawPlayer();
        drawHUD();
        if (mode == GameMode::Start) drawStartScreen();
        if (mode == GameMode::Paused) drawPauseScreen();
        if (mode == GameMode::Bailed) drawBailScreen();
    }

    // A deterministic gameplay smoke test, also used by --self-test.
    bool smokeLogic() {
        resetRun();
        mode = GameMode::Playing;
        for (int frame = 0; frame < 110; ++frame) {
            Input input;
            input.jumpPressed = (frame == 8);
            input.flipPressed = (frame == 14);
            input.spinPressed = (frame == 20);
            input.grabPressed = (frame == 26);
            input.grab = (frame >= 26 && frame < 45);
            update(FIXED_STEP, input);
        }
        bool trickRunOK = mode == GameMode::Playing && p.onGround && score > 0;

        Input restart;
        restart.restartPressed = true;
        update(FIXED_STEP, restart);
        bool restartOK = mode == GameMode::Playing && score == 0 && p.onGround;

        // Put the board just above the first rail and let gravity attach it.
        resetRun();
        mode = GameMode::Playing;
        p.x = 20.0f;
        p.y = 1.03f;
        p.vy = -2.0f;
        p.onGround = false;
        p.airTime = 0.2f;
        Input none;
        update(FIXED_STEP, none);
        bool grindAttachOK = p.grinding;
        if (p.grinding) {
            for (int i = 0; i < 20; ++i) {
                Input ride;
                ride.right = true;
                update(FIXED_STEP, ride);
            }
            p.x = 26.2f;
            p.vx = 5.0f;
            update(FIXED_STEP, none);
        }
        bool grindScoreOK = !p.grinding && score > 0;

        // A hard landing must enter the bail state, and restart must clear it.
        resetRun();
        mode = GameMode::Playing;
        p.x = 10.0f;
        p.y = 0.01f;
        p.vy = -25.0f;
        p.onGround = false;
        p.airTime = 0.2f;
        Input bailInput;
        update(FIXED_STEP, bailInput);
        bool bailOK = mode == GameMode::Bailed;
        Input bailRestart;
        bailRestart.restartPressed = true;
        update(FIXED_STEP, bailRestart);
        bool bailRestartOK = mode == GameMode::Playing && score == 0 && p.onGround;
        return trickRunOK && restartOK && grindAttachOK && grindScoreOK && bailOK && bailRestartOK;
    }

private:
    SDL_Renderer* renderer;
    GameMode mode = GameMode::Start;
    Player p;
    std::vector<Rail> rails;
    std::vector<NPC> npcs;
    std::vector<Particle> particles;
    std::mt19937 random;
    float cameraX = 12.0f;
    float cameraY = 0.0f;
    float worldTime = 0.0f;
    int score = 0;
    int comboCount = 0;
    float comboScore = 0.0f;
    float comboTimer = 0.0f;
    std::string feedback;
    float feedbackTimer = 0.0f;
    std::string bailReason;

    Point worldToScreen(float x, float y) const {
        return {WINDOW_W * 0.5f + (x - cameraX) * PIXELS_PER_UNIT,
                WINDOW_H * 0.78f - (y - cameraY) * PIXELS_PER_UNIT};
    }

    void updateCamera(float dt) {
        float halfView = WINDOW_W / (2.0f * PIXELS_PER_UNIT);
        float targetX = clampf(p.x, WORLD_MIN + halfView, WORLD_MAX - halfView);
        float targetY = clampf(p.y * 0.18f, 0.0f, 1.25f);
        float follow = 1.0f - std::exp(-dt * 5.0f);
        cameraX = lerp(cameraX, targetX, follow);
        cameraY = lerp(cameraY, targetY, follow);
    }

    void updateNPCs(float dt) {
        for (auto& npc : npcs) {
            npc.x += npc.direction * npc.speed * dt;
            if (npc.x > WORLD_MAX - 2.0f) {
                npc.x = WORLD_MAX - 2.0f;
                npc.direction = -1.0f;
            } else if (npc.x < WORLD_MIN + 2.0f) {
                npc.x = WORLD_MIN + 2.0f;
                npc.direction = 1.0f;
            }
        }
    }

    void updateParticles(float dt) {
        for (auto& particle : particles) {
            particle.life -= dt;
            particle.vy -= 8.0f * dt;
            particle.x += particle.vx * dt;
            particle.y += particle.vy * dt;
        }
        particles.erase(std::remove_if(particles.begin(), particles.end(),
            [](const Particle& particle) { return particle.life <= 0.0f; }), particles.end());
    }

    void spawnParticles(float x, float y, SDL_Color tint, int count, bool sparks = false) {
        for (int i = 0; i < count; ++i) {
            float angle = (static_cast<float>(random() % 1000) / 1000.0f) * PI * 2.0f;
            float speed = sparks ? 2.0f + (random() % 100) / 35.0f
                                 : 0.5f + (random() % 100) / 45.0f;
            Particle particle;
            particle.x = x;
            particle.y = y;
            particle.vx = std::cos(angle) * speed;
            particle.vy = std::sin(angle) * speed + (sparks ? 1.0f : 1.8f);
            particle.maxLife = sparks ? 0.35f : 0.65f;
            particle.life = particle.maxLife;
            particle.size = sparks ? 2.0f : 3.0f;
            particle.tint = tint;
            particles.push_back(particle);
        }
    }

    void resetAirState() {
        p.airTime = 0.0f;
        p.boardFlip = 0.0f;
        p.spinAngle = 0.0f;
        p.flipUsed = false;
        p.spinUsed = false;
        p.grabUsed = false;
        p.grabHeld = false;
        p.tricks.clear();
    }

    void launch() {
        p.onGround = false;
        p.grinding = false;
        p.railIndex = -1;
        p.vy = 9.2f;
        p.y += 0.04f;
        resetAirState();
        spawnParticles(p.x, groundHeight(p.x) + 0.05f, color(230, 190, 125, 180), 7);
    }

    // MOVEMENT: ground acceleration, steering, friction, terrain following, and ollie launch.
    void updateGround(float dt, Input& input) {
        if (input.jumpPressed) {
            launch();
            return;
        }
        float direction = (input.right ? 1.0f : 0.0f) - (input.left ? 1.0f : 0.0f);
        if (direction != 0.0f) {
            float acceleration = (p.vx * direction < 0.0f) ? 18.0f : 10.0f;
            p.vx += direction * acceleration * dt;
            p.vx *= std::exp(-0.12f * dt);
            p.facing = direction;
            p.lean = lerp(p.lean, direction * 0.32f, 1.0f - std::exp(-dt * 8.0f));
        } else {
            p.vx *= std::exp(-1.35f * dt);
            p.lean = lerp(p.lean, 0.0f, 1.0f - std::exp(-dt * 6.0f));
        }
        p.vx = clampf(p.vx, -15.0f, 15.0f);
        if (direction == 0.0f && std::abs(p.vx) < 0.025f) p.vx = 0.0f;
        if (direction == 0.0f && std::abs(p.vx) > 0.1f) {
            p.facing = p.vx >= 0.0f ? 1.0f : -1.0f;
        }

        float oldY = p.y;
        p.x += p.vx * dt;
        if (p.x < WORLD_MIN + 1.0f) { p.x = WORLD_MIN + 1.0f; p.vx = std::abs(p.vx) * 0.25f; }
        if (p.x > WORLD_MAX - 1.0f) { p.x = WORLD_MAX - 1.0f; p.vx = -std::abs(p.vx) * 0.25f; }
        float newGround = groundHeight(p.x);
        if (newGround < oldY - 0.48f) {
            // Riding off a ledge starts a real falling state rather than snapping down.
            p.onGround = false;
            p.vy = clampf((newGround - oldY) / dt, -12.0f, 0.0f);
            resetAirState();
        } else {
            p.y = newGround;
            p.vy = 0.0f;
        }
    }

    // TRICKS: each airborne action has an animation, a duration, and a base difficulty value.
    void addFlip() {
        if (p.flipUsed) return;
        p.flipUsed = true;
        Trick trick;
        trick.name = "KICKFLIP";
        trick.base = 300;
        trick.type = TrickType::Flip;
        trick.duration = 0.42f;
        p.tricks.push_back(trick);
    }

    void addSpin() {
        if (p.spinUsed) return;
        p.spinUsed = true;
        Trick trick;
        trick.name = "360 SPIN";
        trick.base = 500;
        trick.type = TrickType::Spin;
        trick.duration = 0.55f;
        p.tricks.push_back(trick);
    }

    void addGrab() {
        if (p.grabUsed) return;
        p.grabUsed = true;
        Trick trick;
        trick.name = "INDY GRAB";
        trick.base = 250;
        trick.type = TrickType::Grab;
        trick.duration = 0.18f;
        p.tricks.push_back(trick);
    }

    void updateTricks(float dt, Input& input) {
        if (input.flipPressed) addFlip();
        if (input.spinPressed) addSpin();
        if (input.grabPressed) addGrab();
        p.grabHeld = input.grab && p.grabUsed;
        for (auto& trick : p.tricks) {
            if (trick.type == TrickType::Grab) {
                if (p.grabHeld) trick.elapsed += dt;
                trick.completed = trick.elapsed >= trick.duration;
                continue;
            }
            if (!trick.completed) {
                trick.elapsed += dt;
                float progress = clampf(trick.elapsed / trick.duration, 0.0f, 1.0f);
                trick.angle = progress * PI * 2.0f;
                if (progress >= 1.0f) {
                    trick.completed = true;
                    trick.angle = PI * 2.0f;
                }
            }
        }
        p.boardFlip = 0.0f;
        p.spinAngle = 0.0f;
        for (const auto& trick : p.tricks) {
            if (trick.type == TrickType::Flip) p.boardFlip = trick.angle;
            if (trick.type == TrickType::Spin) p.spinAngle = trick.angle;
        }
    }

    bool upright(float angle) const {
        return std::abs(wrapAngle(angle)) < 0.62f;
    }

    // SCORING: completed tricks chain into a timed combo; difficulty and chain length set points.
    void awardTricks(const std::vector<Trick>& landed) {
        if (landed.empty()) return;
        if (comboTimer <= 0.0f) {
            comboCount = 0;
            comboScore = 0.0f;
        }
        int earned = 0;
        std::string label;
        for (const auto& trick : landed) {
            ++comboCount;
            float chainMultiplier = std::min(5.0f, 1.0f + 0.5f * (comboCount - 1));
            earned += static_cast<int>(std::lround(trick.base * chainMultiplier));
            if (!label.empty()) label += " + ";
            label += trick.name;
        }
        score += earned;
        comboScore += static_cast<float>(earned);
        comboTimer = 4.0f;
        feedback = label + "  +" + std::to_string(earned);
        if (comboCount > 1) feedback += "  CHAIN X" + std::to_string(comboCount);
        feedbackTimer = 2.5f;
    }

    void finishAir(float impactSpeed) {
        float ground = groundHeight(p.x);
        bool badRotation = !upright(p.boardFlip) || !upright(p.spinAngle);
        if (badRotation || impactSpeed > 18.0f) {
            p.y = ground;
            p.vy = 0.0f;
            bail(badRotation ? "SKETCHY LANDING" : "HARD LANDING");
            return;
        }

        std::vector<Trick> landed;
        for (const auto& trick : p.tricks) {
            if (trick.completed) landed.push_back(trick);
        }
        float completedAir = p.airTime;
        p.onGround = true;
        p.y = ground;
        p.vy = 0.0f;
        p.airTime = 0.0f;
        if (!landed.empty()) {
            awardTricks(landed);
        } else if (completedAir > 0.35f) {
            feedback = "CLEAN LANDING";
            feedbackTimer = 1.4f;
        }
        spawnParticles(p.x, ground + 0.05f, color(235, 190, 120, 190), 10);
        p.boardFlip = 0.0f;
        p.spinAngle = 0.0f;
        p.tricks.clear();
        p.flipUsed = false;
        p.spinUsed = false;
        p.grabUsed = false;
        p.grabHeld = false;
    }

    void bail(const std::string& reason) {
        if (mode != GameMode::Playing) return;
        mode = GameMode::Bailed;
        bailReason = reason;
        p.grinding = false;
        p.railIndex = -1;
        p.onGround = false;
        p.vy = 0.0f;
        p.vx *= 0.2f;
        p.bailAngle = 0.0f;
        feedback = reason;
        feedbackTimer = 3.0f;
        spawnParticles(p.x, p.y + 0.8f, color(255, 210, 70, 230), 18, true);
    }

    void startGrind(int index) {
        p.grinding = true;
        p.onGround = false;
        p.railIndex = index;
        p.y = rails[index].y;
        p.vy = 0.0f;
        p.grindDistance = 0.0f;
        p.grindTime = 0.0f;
        p.grindAwarded = false;
        resetAirState();
        feedback = rails[index].name + " GRIND";
        feedbackTimer = 1.0f;
        spawnParticles(p.x, p.y, color(255, 220, 90, 230), 8, true);
    }

    void endGrind() {
        if (p.railIndex >= 0 && !p.grindAwarded) {
            Trick grind;
            grind.name = rails[p.railIndex].name + " GRIND";
            grind.base = 150 + static_cast<int>(p.grindDistance * 35.0f)
                       + static_cast<int>(p.grindTime * 100.0f);
            grind.type = TrickType::Grab;
            grind.completed = true;
            awardTricks({grind});
            p.grindAwarded = true;
        }
        p.grinding = false;
        p.railIndex = -1;
        p.railCooldown = 0.35f;
    }

    bool checkRailCollision(float previousY) {
        if (p.railCooldown > 0.0f || p.vy >= 0.0f) return false;
        for (size_t i = 0; i < rails.size(); ++i) {
            const Rail& rail = rails[i];
            if (p.x < rail.x1 || p.x > rail.x2) continue;
            if (previousY >= rail.y - 0.04f && p.y <= rail.y + 0.08f) {
                startGrind(static_cast<int>(i));
                return true;
            }
        }
        return false;
    }

    void updateGrind(float dt, Input& input) {
        if (input.jumpPressed) {
            endGrind();
            launch();
            return;
        }
        float direction = (input.right ? 1.0f : 0.0f) - (input.left ? 1.0f : 0.0f);
        if (direction != 0.0f) {
            p.vx += direction * 5.0f * dt;
            p.facing = direction;
        }
        p.vx *= std::exp(-0.32f * dt);
        p.vx = clampf(p.vx, -12.0f, 12.0f);
        float oldX = p.x;
        p.x += p.vx * dt;
        p.grindDistance += std::abs(p.x - oldX);
        p.grindTime += dt;
        const Rail& rail = rails[p.railIndex];
        p.y = rail.y;
        if ((random() % 5) == 0) {
            spawnParticles(p.x, p.y - 0.03f, color(255, 220, 80, 220), 1, true);
        }
        if (p.x < rail.x1 || p.x > rail.x2) {
            endGrind();
            p.onGround = false;
            p.vy = 0.0f;
            resetAirState();
        }
    }

    // MOVEMENT: airborne gravity, air control, rail capture, and landing detection.
    void updateAir(float dt, Input& input) {
        float previousY = p.y;
        float direction = (input.right ? 1.0f : 0.0f) - (input.left ? 1.0f : 0.0f);
        if (direction != 0.0f) {
            p.vx += direction * 3.5f * dt;
            p.facing = direction;
        }
        p.vx *= std::exp(-0.025f * dt);
        p.vx = clampf(p.vx, -15.0f, 15.0f);
        p.vy -= GRAVITY * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.airTime += dt;
        if (p.x < WORLD_MIN + 1.0f) { p.x = WORLD_MIN + 1.0f; p.vx = std::abs(p.vx) * 0.2f; }
        if (p.x > WORLD_MAX - 1.0f) { p.x = WORLD_MAX - 1.0f; p.vx = -std::abs(p.vx) * 0.2f; }
        updateTricks(dt, input);
        if (checkRailCollision(previousY)) return;
        float ground = groundHeight(p.x);
        if (p.y <= ground && p.vy <= 0.0f) {
            finishAir(-p.vy);
            return;
        }
        if (p.y < -5.0f) bail("FELL OFF THE PARK");
    }

    // -------------------------------------------------------------------------
    // Rendering: layered boardwalk, parallax scenery, rails, skater, and HUD.
    // -------------------------------------------------------------------------
    void drawBackground() {
        int groundBase = WINDOW_H * 0.78f;
        for (int y = 0; y < groundBase; y += 4) {
            float t = static_cast<float>(y) / groundBase;
            SDL_Color top = color(24,  20, 70);
            SDL_Color bottom = color(244, 137, 91);
            fillRect(renderer, 0, y, WINDOW_W, 4, mixColor(top, bottom, t));
        }

        float sunX = WINDOW_W * 0.78f - cameraX * 0.12f;
        float sunY = 155.0f;
        circle(renderer, sunX, sunY, 76, color(255, 190, 95, 35));
        circle(renderer, sunX, sunY, 57, color(255, 211, 112, 220));
        circle(renderer, sunX, sunY, 45, color(255, 229, 151, 255));

        for (int i = 0; i < 5; ++i) {
            float cloudX = positiveMod(i * 337.0f - cameraX * 2.5f + worldTime * 2.0f,
                                       WINDOW_W + 400.0f) - 200.0f;
            float cloudY = 95.0f + (i % 3) * 47.0f;
            circle(renderer, cloudX, cloudY, 24, color(255, 215, 190, 45));
            circle(renderer, cloudX + 28, cloudY + 4, 31, color(255, 215, 190, 45));
            circle(renderer, cloudX + 62, cloudY + 8, 20, color(255, 215, 190, 45));
        }

        int oceanY = groundBase - 205;
        fillRect(renderer, 0, oceanY, WINDOW_W, 116, color( 30, 112, 148));
        for (int row = 0; row < 8; ++row) {
            int y = oceanY + 10 + row * 13;
            for (int x = -30; x < WINDOW_W + 30; x += 55) {
                float wave = std::sin(worldTime * 1.8f + x * 0.025f + row) * 4.0f;
                line(renderer, x, y + wave, x + 28, y + wave,
                     color(120, 211, 211, 90));
            }
        }

        int pierY = groundBase - 102;
        fillRect(renderer, 0, pierY, WINDOW_W, 7, color( 40,  40, 66));
        for (int x = 20; x < WINDOW_W; x += 92) {
            thickLine(renderer, x, pierY, x, pierY + 57, 4, color( 40,  40, 66));
        }
        fillRect(renderer, WINDOW_W * 0.12f, pierY - 42, 150, 42, color( 50,  40,  60));
        drawText(renderer, "PIER", WINDOW_W * 0.12f + 28, pierY - 30, 2, color(255, 190, 110));

        float buildingOffset = positiveMod(cameraX * 7.0f, 270.0f);
        for (int i = -1; i < 7; ++i) {
            int x = static_cast<int>(i * 270.0f - buildingOffset);
            int buildingHeight =  60 + (i * 37 % 75 + 75) % 75;
            int y = groundBase -  60 - buildingHeight;
            fillRect(renderer, x, y, 190, buildingHeight +  60,
                     color( 60 + (i & 1) * 15,  50,  80));
            fillRect(renderer, x + 12, y + 18, 166, 8, color(255, 155, 105, 150));
            for (int window = 0; window < 4; ++window) {
                fillRect(renderer, x + 18 + window * 40, y + 42, 22, 28,
                         color(255, 211, 125, 180));
            }
            if (i % 2 == 0) {
                fillRect(renderer, x + 28, y + 82, 134,  30, color(25,  20, 55, 220));
                drawText(renderer, (i == 0) ? "SKATE" : "SUNSET",
                         x + 40, y + 89, 2, color(255,  90, 120));
            }
        }

        // A rear boardwalk and its railing sit behind the walkers.
        fillRect(renderer, 0, groundBase -  50, WINDOW_W,  50, color(110,  70,  60));
        int rearRailY = groundBase -  50;
        thickLine(renderer, 0, rearRailY, WINDOW_W, rearRailY, 4, color( 60,  50,  60));
        for (int x = 0; x < WINDOW_W; x +=  70) {
            thickLine(renderer, x, rearRailY, x, groundBase, 4, color( 60,  50,  60));
        }

        for (int i = -1; i < 8; ++i) {
            float palmX = positiveMod(i * 235.0f - cameraX * 10.0f + 30.0f,
                                      WINDOW_W + 300.0f) - 150.0f;
            drawPalm(palmX, groundBase -  50, 0.75f + (i % 3) * 0.12f, i);
        }

        // String lights and gulls provide small, continuous environmental motion.
        for (int x = 0; x < WINDOW_W; x += 8) {
            float y =  70 + std::sin(x * 0.012f) * 12.0f;
            line(renderer, x, y, x + 8, 70 + std::sin((x + 8) * 0.012f) * 12.0f,
                 color(35,  30,  60));
        }
        for (int x = 35; x < WINDOW_W; x +=  70) {
            float y =  70 + std::sin(x * 0.012f) * 12.0f + 7.0f;
            float pulse = 0.65f + 0.35f * std::sin(worldTime * 3.0f + x);
            circle(renderer, x, y, 4, color(255, 220, 120, static_cast<int>(180 * pulse)));
        }
        for (int i = 0; i < 4; ++i) {
            float gullX = positiveMod(i * 310.0f + worldTime * (8.0f + i) - cameraX * 1.5f,
                                      WINDOW_W + 200.0f) - 100.0f;
            float gullY = 190.0f + i *  30 + std::sin(worldTime + i) * 8.0f;
            float flap = std::sin(worldTime * 5.0f + i) * 7.0f;
            thickLine(renderer, gullX - 14, gullY + flap, gullX, gullY, 2, color( 40,  40,  60));
            thickLine(renderer, gullX, gullY, gullX + 14, gullY + flap, 2, color( 40,  40,  60));
        }
    }

    void drawPalm(float x, float baseY, float scale, int index) {
        float sway = std::sin(worldTime * 0.8f + index) * 5.0f;
        Point top{x + sway, baseY - 145.0f * scale};
        thickLine(renderer, x, baseY, x - 8 * scale, baseY -  70 * scale,
                  static_cast<int>(7 * scale), color( 90,  60,  50));
        thickLine(renderer, x - 8 * scale, baseY -  70 * scale, top.x, top.y,
                  static_cast<int>(6 * scale), color(110,  70,  50));
        for (int frond = 0; frond < 7; ++frond) {
            float angle = -PI * 0.95f + frond * (PI * 1.9f / 6.0f);
            float length = (42.0f + (frond % 3) * 9.0f) * scale;
            Point end{top.x + std::cos(angle) * length,
                      top.y + std::sin(angle) * length * 0.55f + sway * 0.4f};
            thickLine(renderer, top.x, top.y, end.x, end.y, 3, color( 30, 110,  80));
            line(renderer, end.x, end.y, end.x + 10, end.y + 8, color( 30, 110,  80));
        }
        circle(renderer, top.x, top.y, 7 * scale, color( 80,  60,  40));
    }

    void drawGround() {
        int groundBase = static_cast<int>(WINDOW_H * 0.78f - cameraY * PIXELS_PER_UNIT);
        fillRect(renderer, 0, groundBase, WINDOW_W, WINDOW_H - groundBase, color(75,  40, 38));
        std::vector<Point> terrain;
        for (int sx = -30; sx <= WINDOW_W + 30; sx += 10) {
            float worldX = cameraX + (sx - WINDOW_W * 0.5f) / PIXELS_PER_UNIT;
            Point point = worldToScreen(worldX, groundHeight(worldX));
            terrain.push_back(point);
        }
        terrain.push_back({WINDOW_W + 30.0f, static_cast<float>(WINDOW_H)});
        terrain.push_back({-30.0f, static_cast<float>(WINDOW_H)});
        fillPoly(renderer, terrain, color(115,  70,  50));
        for (size_t i = 0; i + 1 < terrain.size() - 2; ++i) {
            thickLine(renderer, terrain[i].x, terrain[i].y,
                      terrain[i + 1].x, terrain[i + 1].y, 3, color(235, 165,  90));
        }

        float halfView = WINDOW_W / (2.0f * PIXELS_PER_UNIT);
        int firstPlank = static_cast<int>(std::floor(cameraX - halfView)) - 1;
        int lastPlank = static_cast<int>(std::ceil(cameraX + halfView)) + 1;
        for (int wx = firstPlank; wx <= lastPlank; ++wx) {
            float worldX = static_cast<float>(wx) * 1.25f;
            Point top = worldToScreen(worldX, groundHeight(worldX));
            line(renderer, top.x, top.y + 4, top.x - 18, WINDOW_H,
                 color( 70,  40,  40, 130));
            line(renderer, top.x + 3, top.y + 5, top.x - 15, WINDOW_H,
                 color(175, 115,  70, 100));
        }
        for (int y = groundBase + 28; y < WINDOW_H; y +=  30) {
            line(renderer, 0, y, WINDOW_W, y, color( 70,  40,  40, 100));
        }
        fillRect(renderer, 0, WINDOW_H - 18, WINDOW_W, 18, color( 40,  20,  30));
    }

    void drawNPCs() {
        const SDL_Color shirts[] = {
            color(235,  90, 110), color( 80, 180, 190),
            color(240, 190,  70), color(150, 120, 210),
            color( 80, 170, 110)
        };
        for (const auto& npc : npcs) {
            Point position = worldToScreen(npc.x, 0.0f);
            if (position.x < -60 || position.x > WINDOW_W + 60) continue;
            float sx = position.x;
            float sy = WINDOW_H * 0.78f - 8.0f - cameraY * PIXELS_PER_UNIT * 0.25f;
            float scale = 0.68f;
            float step = std::sin(worldTime * 6.0f * npc.speed + npc.phase) * 0.28f;
            float bob = std::abs(std::sin(worldTime * 6.0f * npc.speed + npc.phase)) * 2.0f;
            sy -= bob;
            SDL_Color shirt = shirts[npc.shirt];
            // Legs, torso, arms, and head are deliberately simple silhouettes.
            thickLine(renderer, sx, sy - 34 * scale, sx - 10 * scale + step * 18,
                      sy, 5, color( 40,  50,  70));
            thickLine(renderer, sx, sy - 34 * scale, sx + 10 * scale - step * 18,
                      sy, 5, color( 40,  50,  70));
            thickLine(renderer, sx, sy - 34 * scale, sx, sy - 68 * scale, 15, shirt);
            thickLine(renderer, sx, sy -  60 * scale, sx - 16 * scale - step * 10,
                      sy - 38 * scale, 4, color(220, 160, 120));
            thickLine(renderer, sx, sy -  60 * scale, sx + 16 * scale + step * 10,
                      sy - 38 * scale, 4, color(220, 160, 120));
            circle(renderer, sx, sy - 80 * scale, 9 * scale, color(225, 165, 120));
            fillRect(renderer, static_cast<int>(sx - 10 * scale),
                     static_cast<int>(sy - 91 * scale), static_cast<int>(20 * scale),
                     std::max(2, static_cast<int>(4 * scale)), color(40, 30, 50));
        }
    }

    void drawRails() {
        for (const auto& rail : rails) {
            Point a = worldToScreen(rail.x1, rail.y);
            Point b = worldToScreen(rail.x2, rail.y);
            if (b.x < -100 || a.x > WINDOW_W + 100) continue;
            Point groundA = worldToScreen(rail.x1, groundHeight(rail.x1));
            Point groundB = worldToScreen(rail.x2, groundHeight(rail.x2));
            thickLine(renderer, a.x, groundA.y, a.x, a.y, 6, color( 60,  70,  80));
            thickLine(renderer, b.x, groundB.y, b.x, b.y, 6, color( 60,  70,  80));
            thickLine(renderer, a.x, a.y, b.x, b.y, 8, color( 40,  50,  60));
            thickLine(renderer, a.x, a.y - 2, b.x, b.y - 2, 2, color(190, 220, 220));
            circle(renderer, a.x, a.y, 5, color(210, 230, 220));
            circle(renderer, b.x, b.y, 5, color(210, 230, 220));
        }
    }

    void drawParticles() {
        for (const auto& particle : particles) {
            Point position = worldToScreen(particle.x, particle.y);
            float alpha = clampf(particle.life / particle.maxLife, 0.0f, 1.0f);
            SDL_Color tint = particle.tint;
            tint.a = static_cast<Uint8>(255 * alpha);
            circle(renderer, position.x, position.y, particle.size, tint);
        }
    }

    void drawPlayer() {
        Point base = worldToScreen(p.x, p.y);
        float groundY = worldToScreen(p.x, groundHeight(p.x)).y;
        float height = clampf((groundY - base.y) / PIXELS_PER_UNIT, 0.0f, 5.0f);
        int shadowWidth = static_cast<int>(48.0f * (1.0f - height * 0.08f));
        fillRect(renderer, static_cast<int>(base.x) - shadowWidth / 2,
                 static_cast<int>(groundY) - 3, shadowWidth, 6, color(25,  20,  30, 100));

        float spinCos = std::cos(p.spinAngle);
        float spinScale = (p.onGround || p.grinding) ? 1.0f : std::max(0.18f, std::abs(spinCos));
        float spinDirection = spinCos >= 0.0f ? 1.0f : -1.0f;
        float facing = p.facing * spinDirection;
        float bailAngle = (mode == GameMode::Bailed) ? p.bailAngle : 0.0f;
        float pivotY = base.y - 0.80f * PIXELS_PER_UNIT;

        auto local = [&](float x, float y) {
            x += p.lean * y * 0.28f;
            float sx = base.x + x * facing * spinScale * PIXELS_PER_UNIT;
            float sy = base.y - y * PIXELS_PER_UNIT;
            if (bailAngle != 0.0f) {
                Point rotated = rotatePoint({sx, sy}, {base.x, pivotY}, bailAngle);
                sx = rotated.x;
                sy = rotated.y;
            }
            return Point{sx, sy};
        };

        // The deck rotates independently during a flip; wheels follow the deck.
        Point deckCenter = local(0.0f, 0.08f);
        float deckAngle = p.boardFlip + bailAngle + (p.onGround ? -0.025f * p.facing : 0.0f);
        auto deck = rotatedRect(deckCenter, 1.35f * PIXELS_PER_UNIT,
                                0.13f * PIXELS_PER_UNIT, deckAngle);
        fillPoly(renderer, deck, color(245, 155,  60));
        polyOutline(renderer, deck, color( 60,  30,  40), 2);
        for (float side : {-0.48f, 0.48f}) {
            Point offset{side * PIXELS_PER_UNIT, 0.11f * PIXELS_PER_UNIT};
            Point wheel = rotatePoint(offset, {0.0f, 0.0f}, deckAngle);
            circle(renderer, deckCenter.x + wheel.x, deckCenter.y + wheel.y,
                   4.5f, color( 90, 220, 220));
        }

        // Body proportions are in world units, so the character stays readable
        // while the follow camera moves through the park.
        Point hip = local(0.0f, 0.88f);
        Point shoulder = local(0.04f, 1.42f);
        Point head = local(0.08f, 1.72f);
        Point backKnee = local(-0.28f, 0.52f);
        Point backFoot = local(-0.38f, 0.16f);
        Point frontKnee = local(0.32f, 0.54f);
        Point frontFoot = local(0.38f, 0.16f);
        thickLine(renderer, hip.x, hip.y, backKnee.x, backKnee.y, 9, color( 40,  50,  80));
        thickLine(renderer, backKnee.x, backKnee.y, backFoot.x, backFoot.y, 8, color( 40,  50,  80));
        thickLine(renderer, hip.x, hip.y, frontKnee.x, frontKnee.y, 9, color( 60,  70, 110));
        thickLine(renderer, frontKnee.x, frontKnee.y, frontFoot.x, frontFoot.y, 8, color( 60,  70, 110));
        thickLine(renderer, backFoot.x - 5, backFoot.y, backFoot.x + 10, backFoot.y, 6, color(240, 235, 210));
        thickLine(renderer, frontFoot.x - 5, frontFoot.y, frontFoot.x + 10, frontFoot.y, 6, color(240, 235, 210));

        thickLine(renderer, hip.x, hip.y, shoulder.x, shoulder.y, 20, color(235,  90, 105));
        thickLine(renderer, shoulder.x, shoulder.y, hip.x, hip.y, 4, color(255, 145, 120));

        Point backHand = local(-0.58f, 1.12f);
        Point frontHand = p.grabHeld ? local(0.42f, 0.24f) : local(0.60f, 1.10f);
        thickLine(renderer, shoulder.x, shoulder.y, backHand.x, backHand.y, 7, color(210, 145, 110));
        thickLine(renderer, shoulder.x, shoulder.y, frontHand.x, frontHand.y, 7, color(235, 170, 125));
        circle(renderer, backHand.x, backHand.y, 4, color(235, 170, 125));
        circle(renderer, frontHand.x, frontHand.y, 4, color(235, 170, 125));

        circle(renderer, head.x, head.y, 12, color(235, 170, 125));
        // Cap, hair, and sunglasses make the direction of travel readable.
        thickLine(renderer, head.x - 11, head.y - 7, head.x + 10, head.y - 7, 6, color( 40,  30,  60));
        thickLine(renderer, head.x + facing * 4, head.y - 8,
                  head.x + facing * 18, head.y - 5, 4, color( 40,  30,  60));
        thickLine(renderer, head.x + facing * 2, head.y - 1,
                  head.x + facing * 12, head.y - 1, 3, color( 20,  30,  50));
        if (mode == GameMode::Bailed) {
            for (int i = 0; i < 3; ++i) {
                float angle = worldTime * 4.0f + i * PI * 2.0f / 3.0f;
                circle(renderer, base.x + std::cos(angle) *  40,
                       base.y - 100.0f + std::sin(angle) * 18.0f, 4, color(255, 220,  70));
            }
        }
    }

    std::string paddedScore() const {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%06d", score);
        return buffer;
    }

    void drawHUD() {
        if (mode == GameMode::Start) return;
        fillRect(renderer, 20, 20, 350, 92, color(12,  18,  40, 205));
        drawTextShadow(renderer, "SCORE " + paddedScore(), 34, 32, 2, color(255, 235, 170));
        if (comboCount > 0) {
            drawText(renderer, "COMBO X" + std::to_string(comboCount), 34,  60,
                     2, color(255, 140, 120));
            drawText(renderer, "+" + std::to_string(static_cast<int>(comboScore)), 220,  60,
                     2, color(255, 220, 130));
            fillRect(renderer, 34, 94, 300, 5, color( 60,  40,  60));
            fillRect(renderer, 34, 94, static_cast<int>(300 * clampf(comboTimer / 4.0f, 0.0f, 1.0f)),
                     5, color(255, 180,  90));
        } else {
            drawText(renderer, "COMBO --", 34,  60, 2, color(180, 190, 210));
        }

        fillRect(renderer, WINDOW_W - 300, 20, 280, 92, color(12,  18,  40, 205));
        char speedBuffer[64];
        std::snprintf(speedBuffer, sizeof(speedBuffer), "SPEED %04.1f M/S", std::abs(p.vx));
        drawTextShadow(renderer, speedBuffer, WINDOW_W - 282, 32, 2, color(180, 235, 235));
        const char* state = p.grinding ? "GRIND" : (p.onGround ? "ROLL" : "AIR");
        drawText(renderer, state, WINDOW_W - 282,  60, 2, color(255, 190, 120));
        drawText(renderer, "CHAIN " + std::to_string(comboCount), WINDOW_W - 150,  60,
                 2, color(180, 190, 210));

        if (feedbackTimer > 0.0f && !feedback.empty()) {
            int scale = textWidth(feedback, 2) > WINDOW_W - 100 ? 1 : 2;
            drawTextCenterShadow(renderer, feedback, WINDOW_W / 2, 126, scale,
                                 color(255, 230, 140));
        }

        fillRect(renderer, 20, WINDOW_H - 104, WINDOW_W - 40, 84, color(12,  18,  40, 210));
        drawText(renderer, "A/D OR ARROWS: RIDE    SPACE: OLLIE", 36, WINDOW_H - 88,
                 2, color(235, 235, 220));
        drawText(renderer, "J: FLIP   K: SPIN   L: GRAB (AIR)", 36, WINDOW_H -  60,
                 2, color(255, 190, 130));
        drawText(renderer, "R: RESTART   P: PAUSE   ESC: QUIT", 36, WINDOW_H - 32,
                 2, color(180, 200, 215));
    }

    void drawStartScreen() {
        fillRect(renderer, 0, 0, WINDOW_W, WINDOW_H, color(8,  10,  30, 165));
        drawTextCenterShadow(renderer, "BOARDWALK", WINDOW_W / 2, 105, 6, color(255, 220, 130));
        drawTextCenterShadow(renderer, "SKATE", WINDOW_W / 2, 175, 8, color(255, 120, 110));
        drawTextCenter(renderer, "LATE 90S CALIFORNIA", WINDOW_W / 2, 275, 2, color(180, 235, 230));
        if (std::sin(worldTime * 4.0f) > -0.35f) {
            drawTextCenterShadow(renderer, "PRESS ENTER OR CLICK TO SKATE", WINDOW_W / 2,
                                 335, 3, color(255, 245, 205));
        }
        drawTextCenter(renderer, "A/D OR ARROWS: RIDE    SPACE: OLLIE", WINDOW_W / 2,
                       410, 2, color(230, 230, 215));
        drawTextCenter(renderer, "J: FLIP   K: SPIN   L: GRAB (AIR)", WINDOW_W / 2,
                       440, 2, color(255, 190, 130));
        drawTextCenter(renderer, "LAND CLEAN TO CHAIN COMBOS. GRIND THE RAILS.", WINDOW_W / 2,
                       485, 2, color(180, 200, 215));
        drawTextCenter(renderer, "R: RESTART   P: PAUSE   ESC: QUIT", WINDOW_W / 2,
                       535, 2, color(180, 200, 215));
    }

    void drawPauseScreen() {
        fillRect(renderer, 0, 0, WINDOW_W, WINDOW_H, color(8,  10,  30, 170));
        drawTextCenterShadow(renderer, "PAUSED", WINDOW_W / 2, 260, 7, color(255, 225, 150));
        drawTextCenter(renderer, "PRESS P TO KEEP SKATING", WINDOW_W / 2, 365, 2,
                       color(230, 230, 215));
    }

    void drawBailScreen() {
        fillRect(renderer, 0, 0, WINDOW_W, WINDOW_H, color( 20,  8,  20, 175));
        drawTextCenterShadow(renderer, "BAILED!", WINDOW_W / 2, 155, 7, color(255, 110, 100));
        drawTextCenter(renderer, bailReason, WINDOW_W / 2, 255, 2, color(255, 220, 170));
        drawTextCenterShadow(renderer, "SCORE " + paddedScore(), WINDOW_W / 2, 305, 3,
                             color(255, 235, 170));
        drawTextCenter(renderer, "ENTER OR R TO RESTART", WINDOW_W / 2, 385, 3,
                       color(255, 245, 205));
        drawTextCenter(renderer, "ESC TO QUIT", WINDOW_W / 2, 440, 2, color(200, 200, 215));
    }
};

int runSelfTests() {
    bool terrainOK = std::abs(groundHeight(10.0f)) < 0.001f && groundHeight(43.0f) > 2.0f;
    bool angleOK = std::abs(wrapAngle(PI * 2.0f)) < 0.001f;
    Game game(nullptr);
    bool gameplayOK = game.smokeLogic();
    std::printf("terrain: %s\nangle wrap: %s\ngameplay/grind/restart smoke: %s\n",
                terrainOK ? "PASS" : "FAIL", angleOK ? "PASS" : "FAIL",
                gameplayOK ? "PASS" : "FAIL");
    return (terrainOK && angleOK && gameplayOK) ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    bool selfTest = argc > 1 && std::string(argv[1]) == "--self-test";
    bool smokeTest = argc > 1 && std::string(argv[1]) == "--smoke-test";
    if (selfTest) return runSelfTests();

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "SDL initialization failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("Boardwalk Skate",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WINDOW_W, WINDOW_H, 0);
    if (!window) {
        std::fprintf(stderr, "Window creation failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer) {
        std::fprintf(stderr, "Renderer creation failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    Game game(renderer);

    if (smokeTest) {
        bool ok = game.smokeLogic();
        game.render();
        SDL_RenderPresent(renderer);
        std::printf("SDL smoke test: %s\n", ok ? "PASS" : "FAIL");
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return ok ? 0 : 1;
    }

    Input input;
    bool running = true;
    Uint64 previous = SDL_GetPerformanceCounter();
    float accumulator = 0.0f;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = false;
            } else if (event.type == SDL_MOUSEBUTTONDOWN) {
                input.enterPressed = true;
            } else if (event.type == SDL_KEYDOWN && !event.key.repeat) {
                switch (event.key.keysym.sym) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_RETURN:
                    case SDLK_KP_ENTER: input.enterPressed = true; break;
                    case SDLK_r: input.restartPressed = true; break;
                    case SDLK_p: input.pausePressed = true; break;
                    case SDLK_LEFT:
                    case SDLK_a: input.left = true; break;
                    case SDLK_RIGHT:
                    case SDLK_d: input.right = true; break;
                    case SDLK_SPACE: input.jumpPressed = true; break;
                    case SDLK_j:
                    case SDLK_z: input.flipPressed = true; break;
                    case SDLK_k:
                    case SDLK_x: input.spinPressed = true; break;
                    case SDLK_l:
                    case SDLK_c:
                        input.grab = true;
                        input.grabPressed = true;
                        break;
                    default: break;
                }
            } else if (event.type == SDL_KEYUP) {
                switch (event.key.keysym.sym) {
                    case SDLK_LEFT:
                    case SDLK_a: input.left = false; break;
                    case SDLK_RIGHT:
                    case SDLK_d: input.right = false; break;
                    case SDLK_l:
                    case SDLK_c: input.grab = false; break;
                    default: break;
                }
            }
        }

        Uint64 now = SDL_GetPerformanceCounter();
        float elapsed = static_cast<float>(now - previous) / SDL_GetPerformanceFrequency();
        previous = now;
        elapsed = std::min(elapsed, 0.1f);
        accumulator += elapsed;
        while (accumulator >= FIXED_STEP) {
            game.update(FIXED_STEP, input);
            input.clearPressed();
            accumulator -= FIXED_STEP;
        }
        game.render();
        SDL_RenderPresent(renderer);
        SDL_Delay(1);
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

// KNOWN LIMITATIONS / WHAT WOULD BE IMPROVED NEXT
// - This is a side-on 2.5D game: turning is steering left/right, not full 3D steering.
// - SDL2 is the only dependency; there is no audio, gamepad support, or saved high score.
// - Next improvements: rail balance, more trick variants, ramp collision refinement,
//   additional park props, and a difficulty tuning pass based on playtesting.
// - Use --self-test for a no-window logic check; --smoke-test also exercises SDL rendering.
