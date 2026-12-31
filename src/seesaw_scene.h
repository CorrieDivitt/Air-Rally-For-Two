// SPDX-License-Identifier: GPL-3.0-or-later
// Draws See-Saw with the art and motion numbers imported from the player's disc. The picture follows from the
// rules' record of flights and landings and the song position alone, so news that comes late needs no special care.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "scene.h"          // Affine only
#include "seesaw_rules.h"

namespace seesaw {

class Stage {
public:
    static constexpr float kWidth = 832, kHeight = 456;   // the picture; 0,0 is its middle

    Stage(SDL_Renderer* renderer, const std::string& dir, const Json& scene);
    ~Stage();
    void draw(const Rally& rally, double tick);
    SDL_FRect view() const { return view_; }
    float camera(const Rally& rally, double tick) const;   // how far down the picture has moved
    float scale() const { return scale_; }
    // Where a player's feet are, in picture units, for the words over his head.
    SDL_FPoint where(const Rally& rally, int who, double tick) const;

private:
    struct Part { float x, y, w, h, u0, v0, u1, v1, angle, alpha; };
    struct Key { int cell, frames; float x, y, sx, sy, angle, alpha; };
    struct Bank {
        SDL_Texture *texture = nullptr, *negative = nullptr;
        std::vector<std::vector<Part>> cells;
        std::vector<std::vector<Key>> anims;
        int length(int anim) const;
    };
    struct Pose {
        int anim = 30;
        double frame = 0;
        float x = 0, y = 0;       // the left player's coordinates; the right one is the mirror image
        bool gone = false;
    };
    enum { Main = 0, Bar = 1 };

    double n(const char* name) const { return constants_[name].num(); }
    void sprite(int bank, int anim, double frame, const Affine& at, float alpha = 1, float negative = 0);
    Pose pose(const Rally& rally, int who, double tick) const;
    SDL_FPoint stand(int place) const;
    void chestnuts(const Rally& rally, double tick, float camera);

    SDL_Renderer* renderer_;
    Json constants_;
    std::vector<Bank> banks_;
    SDL_FRect view_{};
    float scale_ = 1;
};

}  // namespace seesaw
