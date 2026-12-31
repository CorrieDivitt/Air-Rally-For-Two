// SPDX-License-Identifier: GPL-3.0-or-later
// --pictures OUT: draws the pictures of the launcher from the player's own disc. Needs only the scenery, the sprites and the chart,
// no window and no graphics card.
#include "pictures.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <stdexcept>

#include "scene.h"

namespace {
using Draw = std::function<void(Scene&)>;

void picture(const std::string& data, const Json& moves, const Song& song, const std::string& file, int width, int height, bool cutOut, const Draw& draw) {
    const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> target(SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
    if (!target) throw std::runtime_error(SDL_GetError());
    const std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> r(SDL_CreateSoftwareRenderer(target.get()), SDL_DestroyRenderer);
    if (!r) throw std::runtime_error(SDL_GetError());
    Scene scene(r.get(), data, moves, song);
    draw(scene);
    SDL_RenderPresent(r.get());
    SDL_Rect used{0, 0, width, height};
    if (cutOut) {   // only as large as what is in it; and what was drawn on nothing has its colours darkened by its opacity
        int left = width, top = height, right = -1, bottom = -1;
        for (int y = 0; y < height; ++y) {
            Uint8* p = static_cast<Uint8*>(target->pixels) + y * target->pitch;
            for (int x = 0; x < width; ++x, p += 4) {
                if (!p[3]) continue;
                left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
                for (int c = 0; c < 3; ++c) p[c] = static_cast<Uint8>(std::min(255, p[c] * 255 / p[3]));
            }
        }
        if (right < 0) throw std::runtime_error("nothing was drawn for " + file);
        used = {left, top, right - left + 1, bottom - top + 1};
    }
    const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> part(SDL_CreateSurface(used.w, used.h, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
    if (!part) throw std::runtime_error(SDL_GetError());
    SDL_SetSurfaceBlendMode(target.get(), SDL_BLENDMODE_NONE);
    SDL_BlitSurface(target.get(), &used, part.get(), nullptr);
    if (!SDL_SavePNG(part.get(), file.c_str())) throw std::runtime_error("cannot write " + file + ": " + SDL_GetError());
    std::printf("picture %s %d x %d\n", file.c_str(), used.w, used.h);
    std::fflush(stdout);
}
}  // namespace

int drawPictures(const std::string& data, const std::string& out) {
    const Json moves = Json::load(data + "/scene.json");
    const Song song = Song::load(Json::load(data + "/chart.json"), moves);
    const Match match(song, Mode::CoopEasy);
    const auto fly = [&](Scene& s, double to) { s.reset(Mode::CoopEasy, 1, true); for (double t = to - 400; t < to; ++t) s.update(t, 1 / 60.0, match); };
    // Title: the shuttle has just left Forthington's racket.
    picture(data, moves, song, out + "/title.png", 2496, 1368, false, [&](Scene& s) {
        const double hit = 6 * 48;
        fly(s, hit);
        Event e;
        e.type = Event::Hit;
        e.who = 1;
        e.ball = -1;
        e.tick = hit;
        e.due = hit + 48;
        s.event(e);
        for (int i = 1; i <= 9; ++i) s.update(hit + 2 * i, 1 / 60.0, match);
        s.draw();
    });
    picture(data, moves, song, out + "/sky.png", 1664, 912, false, [&](Scene& s) { fly(s, 0); s.hidePlanes(); s.draw(); });
    const char* const names[] = {"baxter", "forthington", "shuttle"};
    for (int i = 0; i < 3; ++i) picture(data, moves, song, out + "/" + names[i] + ".png", 1600, 1200, true, [&](Scene& s) { s.drawAlone(i, i == 2 ? 8.0f : 3.2f); });
    return 0;
}
