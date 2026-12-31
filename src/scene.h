// SPDX-License-Identifier: GPL-3.0-or-later
// Draws the match with the art and motion numbers imported from the player's disc.
#pragma once
#include <SDL3/SDL.h>

#include <random>
#include <string>
#include <vector>

#include "game.h"

struct Affine {  // x' = a x + b y + tx, y' = c x + d y + ty
    float a = 1, b = 0, tx = 0, c = 0, d = 1, ty = 0;
    static Affine move(float x, float y) { return {1, 0, x, 0, 1, y}; }
    static Affine scale(float x, float y) { return {x, 0, 0, 0, y, 0}; }
    static Affine turn(float degrees);
    Affine operator*(const Affine& o) const {
        return {a * o.a + b * o.c, a * o.b + b * o.d, a * o.tx + b * o.ty + tx,
                c * o.a + d * o.c, c * o.b + d * o.d, c * o.tx + d * o.ty + ty};
    }
};

struct Tint {
    float r = 1, g = 1, b = 1;
};

// What sabotage does to the picture, each 0 to 1. flip turns it over.
struct Veil {
    float clouds = 0, night = 0, flip = 0;
};

class Scene {
public:
    Scene(SDL_Renderer* renderer, const std::string& dir, const Json& data, const Song& song);
    ~Scene();
    // clearView: the easy course, with nothing drawn in front of the planes.
    void reset(Mode mode, unsigned seed, bool clearView = false);
    void event(const Event& e);
    // Two shuttles: each event then says which one it is about, and they are tinted red and blue.
    void setPair(bool on) { pair_ = on; }
    // Where that shuttle was or is at this tick, in picture units; false if it was not in the air. size: 1 at player 1's distance.
    bool shuttleSpot(int ball, double tick, SDL_FPoint& at, float& size) const;
    void update(double tick, double seconds, const Match& match);
    void draw(const Veil& veil = {});
    void drawAlone(int which, float size);   // pictures: 0 and 1 a player in the plane, 2 the shuttle, on nothing
    void hidePlanes() { for (Plane& p : planes_) p.z = 0; }   // pictures: until the next reset
    // Where a point of the 832 x 456 picture lands in the window.
    SDL_FRect view() const { return view_; }
    bool clearView() const { return clearView_; }
    float viewScale() const { return scale_; }
    SDL_FPoint planeOnScreen(int who) const;   // in picture units, centre is 0,0

private:
    struct Part { float x, y, w, h, u0, v0, u1, v1, angle, alpha; };
    struct Key { int cell, frames; float x, y, sx, sy, angle, alpha; };
    struct Sheet {
        SDL_Texture* texture = nullptr;
        std::vector<std::vector<Part>> cells;
        std::vector<std::vector<Key>> anims;
        int length(int anim) const;
        const Key& key(int anim, double frame) const;
    };
    struct Quad { SDL_Vertex v[4]; int layer, sheet; };
    struct Anim { int id = 0; double start = -1e9; };
    struct Plane { float x = 0, y = 0, z = 0; double phase = 0; Anim actor; };
    struct Vec { float x = 0, y = 0, z = 0; };
    struct Shuttle {
        enum Kind { None, Toss, Flight, Pop } kind = None;
        Vec from, to;
        int target = 0;
        double start = 0, ticks = 1;
        float curve = 0, angle0 = 0, angle1 = 0, spin = 0;
        bool right = false;
        float lift = 0;   // two shuttles: the blue one arrives a little higher, so that a double shows as two
    };
    struct Cloud { Vec p; float scale = 1, alpha = 0; int frame = 0; bool snow = false, alive = false; float turn = 0; };
    struct Item { Vec p; float alpha = 0, night = 0; };
    struct Shape { double start, ticks; float x, a; bool gap; };
    struct Puff { double start; float ticks, s0, s1, r0, r1, dir, turn; int frame, who; };

    double n(const char* name) const { return constants_[name].num(); }
    float k(float z) const { return focus_ / z; }
    int layer(float z) const;
    void sprite(int sheet, int anim, double frame, const Affine& at, int layer, Tint tint, float alpha = 1);
    Affine anchor(int sheet, int anim, double frame, int part) const;
    void submit();                                        // draws what sprite() has collected
    void cover(const Veil& c);
    Affine planeAt(int who) const;
    float clearance(const Cloud& c) const;    // easy course: 0 where a cloud would cover a plane, 1 well away from it
    Vec hitPoint(int who) const;
    Vec shuttleAt(const Shuttle& s, double tick, float* angle) const;
    void play(int who, int anim) { planes_[who].actor = {anim, now_}; }
    bool playing(int who) const;
    void burst(int who);
    void spawnCloud(Cloud& c, bool anywhere);
    float random() { return std::uniform_real_distribution<float>(0, 1)(rng_); }

    SDL_Renderer* renderer_;
    const Song& song_;
    Json constants_, scenery_, events_;
    std::vector<Sheet> sheets_;
    std::vector<Quad> quads_;
    float focus_ = 228, cx_ = 0, cy_ = 0, near_ = 41, far_ = 18240;
    SDL_FRect view_{};
    float scale_ = 1;

    std::mt19937 rng_;
    Mode mode_ = Mode::CoopEasy;
    double tick_ = 0, now_ = 0;               // song ticks; seconds since the start
    size_t nextEvent_ = 0;
    double lap_ = 0;                          // challenge: ticks since the song first went back
    Plane planes_[2];
    int row2_ = 2;
    Shuttle shuttles_[2];
    int active_ = 0;
    std::vector<Event> later_;
    std::vector<Cloud> clouds_;
    std::vector<Item> items_;
    std::vector<Shape> shapes_;
    std::vector<Puff> puffs_;
    int set_ = 0;
    double speed_ = 0, speedTarget_ = 0;
    bool snow_ = false, night_ = false, clearView_ = false, pair_ = false;
    int readyKind_ = 0;
    double readyTick_ = -1e9;
    Tint tint_[4], tintFrom_[4], tintTo_[4];
    double tintStart_ = -1e9, tintSeconds_ = 1;
};
