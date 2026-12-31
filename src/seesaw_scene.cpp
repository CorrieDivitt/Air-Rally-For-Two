// SPDX-License-Identifier: GPL-3.0-or-later
#include "seesaw_scene.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>

namespace seesaw {
namespace {
constexpr double kFps = 60;   // the original's animation clock, at every tempo
constexpr float kPi = 3.14159265f;
// Animation numbers inside the imported files.
constexpr int kSky = 0, kGround_ = 1, kWait = 30, kBounceO = 21, kBounceI = 25, kStrokeO = 22, kStrokeG = 26,
              kHoldO = 23, kHoldO2 = 24, kHoldG = 27, kHoldG2 = 28, kBurst = 29, kSpark = 35;
constexpr int kBarLeft = 0, kBarRight = 1, kBarWeak = 2;

Affine turn(float degrees) {
    const float r = degrees * kPi / 180, c = std::cos(r), s = std::sin(r);
    return {c, -s, 0, s, c, 0};
}
}  // namespace

int Stage::Bank::length(int anim) const {
    int total = 0;
    for (const Key& k : anims.at(anim)) total += k.frames;
    return total;
}

Stage::Stage(SDL_Renderer* renderer, const std::string& dir, const Json& scene) : renderer_(renderer), constants_(scene["constants"]) {
    const Json art = Json::load(dir + "/sprites/sprites.json");
    for (const char* name : {"seesaw", "seesaw_bar"}) {
        const Json& a = art["animations"][name];
        Bank b;
        const std::string file = dir + "/sprites/" + art["textures"].at(a["sheet"].i())["file"].text;
        SDL_Surface* image = SDL_LoadPNG(file.c_str());
        if (!image) throw std::runtime_error("cannot read " + file);
        SDL_Surface* rgba = SDL_ConvertSurface(image, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(image);
        if (!rgba) throw std::runtime_error("cannot use " + file);
        b.texture = SDL_CreateTextureFromSurface(renderer_, rgba);
        for (int y = 0; y < rgba->h; ++y) {   // the same in negative, for the end of the song
            Uint8* p = static_cast<Uint8*>(rgba->pixels) + y * rgba->pitch;
            for (int x = 0; x < rgba->w; ++x, p += 4)
                for (int c = 0; c < 3; ++c) p[c] = static_cast<Uint8>(255 - p[c]);
        }
        b.negative = SDL_CreateTextureFromSurface(renderer_, rgba);
        SDL_DestroySurface(rgba);
        if (!b.texture || !b.negative) throw std::runtime_error("cannot use " + file + ": " + SDL_GetError());
        for (SDL_Texture* t : {b.texture, b.negative}) {
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
        }
        const float w = a["width"].f(), h = a["height"].f();
        for (const Json& cell : a["cells"].items) {
            std::vector<Part> parts;
            for (const Json& p : cell.items) {
                const Json& src = p["src"];
                Part q{};
                q.w = src.at(2).f() * p["scale"].at(0).f();
                q.h = src.at(3).f() * p["scale"].at(1).f();
                q.x = p["pos"].at(0).f() - 512 + q.w / 2;   // the art tool's origin is 512, 512
                q.y = p["pos"].at(1).f() - 512 + q.h / 2;
                q.u0 = src.at(0).f() / w;
                q.v0 = src.at(1).f() / h;
                q.u1 = (src.at(0).f() + src.at(2).f()) / w;
                q.v1 = (src.at(1).f() + src.at(3).f()) / h;
                if (p["flip"].at(0).b()) std::swap(q.u0, q.u1);
                if (p["flip"].at(1).b()) std::swap(q.v0, q.v1);
                q.angle = p["angle"].f();
                q.alpha = p["opacity"].f() / 255;
                parts.push_back(q);
            }
            b.cells.push_back(parts);
        }
        for (const Json& anim : a["animations"].items) {
            std::vector<Key> keys;
            for (const Json& key : anim.items)
                keys.push_back({key["cell"].i(), key["frames"].i(), key["pos"].at(0).f(), key["pos"].at(1).f(),
                                key["scale"].at(0).f(), key["scale"].at(1).f(), key["angle"].f(), key["opacity"].f() / 255});
            b.anims.push_back(keys);
        }
        banks_.push_back(std::move(b));
    }
}

Stage::~Stage() {
    for (Bank& b : banks_) SDL_DestroyTexture(b.texture), SDL_DestroyTexture(b.negative);
}

void Stage::sprite(int bank, int anim, double frame, const Affine& at, float alpha, float negative) {
    const Bank& b = banks_[bank];
    const auto& keys = b.anims.at(anim);
    const Key* key = &keys.back();   // once an animation ends, the last picture stays
    double total = 0;
    for (const Key& k : keys) {
        total += k.frames;
        if (total > frame) { key = &k; break; }
    }
    const Affine whole = at * Affine::move(key->x, key->y) * turn(key->angle) * Affine::scale(key->sx, key->sy);
    for (const Part& p : b.cells.at(key->cell)) {
        if (!p.w || !p.h) continue;
        // The colour change is done part by part, so that nothing shows through from underneath half way.
        for (int pass = 0; pass < (negative > 0 ? 2 : 1); ++pass) {
            const Affine q = whole * Affine::move(p.x, p.y) * turn(p.angle);
            const float a = p.alpha * key->alpha * alpha * (pass ? negative : 1);
            SDL_Vertex v[4];
            const float cx[4] = {-p.w / 2, p.w / 2, p.w / 2, -p.w / 2}, cy[4] = {-p.h / 2, -p.h / 2, p.h / 2, p.h / 2};
            const float u[4] = {p.u0, p.u1, p.u1, p.u0}, w[4] = {p.v0, p.v0, p.v1, p.v1};
            for (int i = 0; i < 4; ++i) {
                const float x = q.a * cx[i] + q.b * cy[i] + q.tx, y = q.c * cx[i] + q.d * cy[i] + q.ty;
                v[i] = {{view_.x + view_.w / 2 + x * scale_, view_.y + view_.h / 2 + y * scale_}, {1, 1, 1, a}, {u[i], w[i]}};
            }
            const int index[6] = {0, 1, 2, 0, 2, 3};
            SDL_RenderGeometry(renderer_, pass ? b.negative : b.texture, v, 4, index, 6);
        }
    }
}

SDL_FPoint Stage::stand(int place) const {
    const char* const x[3] = {"o_x", "i_x", "g_x"};
    const char* const y[3] = {"o_y", "i_y", "g_y"};
    return {static_cast<float>(n(x[place])), static_cast<float>(n(y[place]))};
}

Stage::Pose Stage::pose(const Rally& rally, int who, double tick) const {
    const Chart& c = rally.chart();
    const double now = c.seconds(tick);
    const auto since = [&](double t) { return (now - c.seconds(t)) * kFps; };
    Pose out;
    out.x = stand(who == kLeft ? kGround : kOuter).x;
    out.y = stand(who == kLeft ? kGround : kOuter).y;

    // The newest thing that happened to him: a throw or a landing.
    int flight = -1, landing = -1;
    double began = -1e18;
    for (size_t i = 0; i < rally.flights().size(); ++i) {
        const Flight& f = rally.flights()[i];
        if (f.who == who && f.launch <= tick && f.launch > began) flight = static_cast<int>(i), landing = -1, began = f.launch;
        if (i < rally.landed().size() && rally.landed()[i].who == who && rally.landed()[i].tick <= tick && rally.landed()[i].tick >= began)
            landing = static_cast<int>(i), began = rally.landed()[i].tick;
    }

    const double burst = since(c.burstTick);
    if (burst >= 0) {
        const int place = landing >= 0 && rally.landed()[landing].place == kGround ? kGround : kOuter;
        out.anim = kBurst;
        out.frame = burst;
        out.x = stand(place).x, out.y = stand(place).y;
        out.gone = burst >= banks_[Main].length(kBurst);
        return out;
    }

    if (flight >= 0 && landing != flight) {   // in the air
        const Flight& f = rally.flights()[flight];
        const bool longFlight = f.length >= kLong;
        // In the competitive game the end is not known yet: the arc aims between the two.
        const float x0 = static_cast<float>(n(f.from == kOuter ? "from_o_x" : f.from == kInner ? "from_i_x" : "from_g_x"));
        const float x1 = f.to < 0 ? (static_cast<float>(n("from_o_x")) + static_cast<float>(n("from_i_x"))) / 2
                                  : static_cast<float>(n(f.to == kOuter ? "from_o_x" : f.to == kInner ? "from_i_x" : "from_g_x"));
        float y0 = static_cast<float>(n(f.from == kOuter ? "from_o_y" : f.from == kInner ? "from_i_y" : "from_g_y"));
        if (f.to < 0 && f.from != kGround) y0 = static_cast<float>(n(longFlight ? "from_o_y" : "from_i_y"));
        float y1;
        if (f.to < 0) y1 = static_cast<float>(longFlight ? n("y1_outer") + n("y1_o_to_i") : n("y1_i_to_o") + n("y1_level")) / 2;
        else if (f.to == kGround) y1 = static_cast<float>(n("y1_outer"));
        else y1 = static_cast<float>(n(f.from == kOuter && f.to != kInner ? "y1_outer" : f.from == kOuter ? "y1_o_to_i"
                                       : f.from == kInner && f.to != kInner ? "y1_i_to_o" : "y1_level"));
        float top = static_cast<float>(n(longFlight ? "rise" : "rise_short"));
        if (f.high) top *= static_cast<float>(f.factor);
        const float dy = y1 - y0;
        if (top > dy) top = dy;
        const float B = 2 * top * (1 + std::sqrt(1 - dy / top)), A = -B * B / (4 * top);
        // Lands on the beat however early or late the throw was. Waiting for the other PC's news, he does not sink on for ever.
        const float u = std::min(1.15f, static_cast<float>((tick - f.launch) / std::max(1.0, f.due - f.launch)));
        out.x = x0 + (x1 - x0) * u;
        out.y = y0 + B * u + A * u * u;

        int first = f.high ? 5 : 4, then = -1;
        if (f.tumble) first = f.from == kInner ? 9 : 8, then = f.from == kInner ? 20 : 18;
        else if (f.to < 0) { if (!longFlight) first = 6, then = 20; }
        else if (f.from == kOuter && f.to == kInner) first = f.high ? 3 : 2, then = f.high ? 19 : 18;
        else if (f.from == kInner && f.to == kInner) first = 7;
        else if (f.from == kInner) first = 6, then = 20;
        out.anim = first;
        out.frame = since(f.launch);
        const int length = banks_[Main].length(first);
        if (then >= 0 && out.frame >= length) out.anim = then, out.frame = std::fmod(out.frame - length, banks_[Main].length(then));
        return out;
    }

    int place = who == kLeft ? kGround : kOuter;
    double from = -1e18;
    if (landing >= 0) {
        const Landed& l = rally.landed()[landing];
        place = l.place;
        from = l.tick;
        out.frame = since(l.tick);
        const bool miss = l.judge == Judge::Miss, near = l.judge == Judge::Near;
        if (place == kGround) out.anim = kWait;
        else if (miss) out.anim = place == kInner ? 17 : 16;
        else if (near) out.anim = place == kInner ? 15 : 14;
        else out.anim = place == kInner ? (l.high ? 13 : 12) : (l.high ? 11 : 10);
    }
    // The bounces before the start, and the guitar at the end.
    const seesaw::Pose* newest = nullptr;
    for (const seesaw::Pose& p : c.poses)
        if (p.who == who && p.tick <= tick && p.tick > from) newest = &p;
    if (newest && (newest->kind > 0 || landing < 0)) {
        if (place == kInner) place = kOuter;   // the last pictures are only for the outer end and the ground
        const bool ground = place == kGround;
        out.frame = since(newest->tick);
        out.anim = newest->kind == 0 ? (ground ? kBounceI : kBounceO) : newest->kind == 1 ? (ground ? kStrokeG : kStrokeO) : (ground ? kHoldG : kHoldO);
        if (newest->kind == 2) {
            const int length = banks_[Main].length(out.anim), loop = ground ? kHoldG2 : kHoldO2;
            if (out.frame >= length) out.anim = loop, out.frame = std::fmod(out.frame - length, banks_[Main].length(loop));
        }
        // Waiting on the ground he only waits; the ground has no bounce of its own in the song's first bars.
        if (newest->kind == 0 && ground) out.anim = kWait;
    }
    out.x = stand(place).x;
    out.y = stand(place).y;
    return out;
}

SDL_FPoint Stage::where(const Rally& rally, int who, double tick) const {
    const Pose p = pose(rally, who, tick);
    return {who == kLeft ? p.x : -p.x, p.y};
}

// In high mode the picture goes down with the right player's jump from the outer end, and comes back.
float Stage::camera(const Rally& rally, double tick) const {
    for (size_t i = rally.flights().size(); i-- > 0;) {
        const Flight& f = rally.flights()[i];
        if (f.who != kRight || f.launch > tick) continue;
        if (!f.high) return 0;
        const double span = f.length - n("camera_early"), t = std::clamp((tick - f.launch) / span, 0.0, 1.0);
        const double top = -n("rise") * f.factor - n("camera_margin");
        return static_cast<float>(std::max(0.0, 4 * top * t * (1 - t)));
    }
    return 0;
}

// Pieces of chestnut: from the landing point after a big jump, and both players at the very end. Each piece is
// worked out from the start every time, from a seed, so a picture can be drawn for any moment.
void Stage::chestnuts(const Rally& rally, double tick, float cam) {
    const Chart& c = rally.chart();
    const float floor = static_cast<float>(n("seesaw_y"));
    // last: the burst at the very end, black and white balls mixed, slower, turning, fading in the air, no floor.
    const auto spray = [&](float x, float y, int picture, unsigned seed, double frames, bool last) {
        std::mt19937 r(seed);
        const auto rnd = [&] { return r() / 4294967296.0f; };
        const int steps = static_cast<int>(std::min(frames, 240.0));
        for (int i = 1; i <= 16; ++i) {
            const float angle = (static_cast<float>(n("spread")) + i * 120.0f / 17 + (rnd() * 2 - 1) * static_cast<float>(n("jitter"))) * kPi / 180;
            float speed = static_cast<float>(last ? 0.75 * n("speed_min") + rnd() * 0.5 * n("speed_extra") : n("speed_min") + rnd() * n("speed_extra"));
            const float size = static_cast<float>(n("size_min")) * (1 + rnd());
            float slow = static_cast<float>(n("slow_min") + rnd() * n("slow_extra"));
            float drift = static_cast<float>(n("drift_min")) * (1 + rnd() * 0.5f);
            float turning = 0;
            int look = picture;
            if (last) {
                drift *= 0.5f, slow = 0.95f + 0.03f * rnd(), turning = -(4 + 2 * rnd());
                look = rnd() < 0.5f ? 33 : 34;
            }
            float px = x, py = y, m = 1, alpha = 1, spin = 0;
            const float rest = floor - 48 * size, roll = 5 + 5 * rnd(), fade = (3 + (last ? 2 : 3) * rnd()) / 255;
            bool rolling = false;
            for (int k = 0; k < steps; ++k) {
                if (rolling) {
                    px += (std::cos(angle) < 0 ? -roll : roll) * size;
                    alpha -= fade;
                } else {
                    px += m * speed * std::cos(angle);
                    py += m * speed * std::sin(angle) + (1 - m) * drift;
                    m *= slow;
                    speed *= static_cast<float>(n("drag"));
                    if (!last && py >= rest) py = rest, rolling = true;
                    if (last) alpha -= fade, spin += turning;
                }
            }
            if (alpha > 0) sprite(Main, look, frames, Affine::move(px, py + cam) * turn(spin) * Affine::scale(size, size), alpha);
        }
    };
    for (size_t i = 0; i < rally.landed().size(); ++i) {
        const Landed& l = rally.landed()[i];
        if (!l.high || l.tick > tick || (l.judge != Judge::Perfect && l.judge != Judge::Good)) continue;
        const double frames = (c.seconds(tick) - c.seconds(l.tick)) * kFps;
        if (frames > 150) continue;
        const SDL_FPoint p = stand(l.place);
        spray(l.who == kLeft ? p.x : -p.x, p.y - 20, l.place == kInner ? 31 : 32, static_cast<unsigned>(i) * 7919 + 1, frames, false);
    }
    const double burst = (c.seconds(tick) - c.seconds(c.burstTick)) * kFps;
    if (burst >= 0)
        for (int who = 0; who < 2; ++who) {
            const SDL_FPoint at = where(rally, who, c.burstTick - 1);
            spray(at.x, at.y - 60, 33, 99u + who, burst, true);
        }
}

void Stage::draw(const Rally& rally, double tick) {
    const Chart& c = rally.chart();
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(renderer_, &w, &h);
    scale_ = std::min(w / kWidth, h / kHeight);
    view_ = {(w - kWidth * scale_) / 2, (h - kHeight * scale_) / 2, kWidth * scale_, kHeight * scale_};
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    const SDL_Rect clip{static_cast<int>(view_.x), static_cast<int>(view_.y), static_cast<int>(std::ceil(view_.w)), static_cast<int>(std::ceil(view_.h))};
    SDL_SetRenderClipRect(renderer_, &clip);

    const float cam = camera(rally, tick), tile = static_cast<float>(n("sky_tile"));
    for (int i = 0; i < 4; ++i) sprite(Main, kSky, i, Affine::move(0, cam - tile * i));
    chestnuts(rally, tick, cam);
    sprite(Main, kGround_, 0, Affine::move(0, cam));

    // The end that is down shows who landed last.
    int bar = kBarRight;
    double frame = 1e9;
    for (const Landed& l : rally.landed()) {
        if (l.tick > tick || l.place == kGround) continue;
        bar = l.who == kLeft ? kBarLeft : l.judge == Judge::Perfect || l.judge == Judge::Good ? kBarRight : kBarWeak;
        frame = (c.seconds(tick) - c.seconds(l.tick)) * kFps;
    }
    sprite(Bar, bar, frame, Affine::move(0, static_cast<float>(n("seesaw_y")) + cam));

    const float negative = static_cast<float>(std::clamp((tick - c.tintTick) / c.tintTicks, 0.0, 1.0));
    for (int who = 0; who < 2; ++who) {
        const Pose p = pose(rally, who, tick);
        if (p.gone) continue;
        // Both use the same pictures, drawn facing left for the right one; the left one is the mirror image.
        const float side = who == kRight ? -1.0f : 1.0f;
        sprite(Main, p.anim, p.frame, Affine::move(0, cam) * Affine::scale(side, 1) * Affine::move(p.x, p.y) * Affine::scale(-1, 1), 1, negative);
    }

    // Two sparks run along the board from where somebody has just landed.
    if (!rally.landed().empty()) {
        for (size_t i = rally.landed().size(); i-- > 0;) {
            const Landed& l = rally.landed()[i];
            if (l.tick > tick) continue;
            const double t = (tick - l.tick) / n("spark_ticks");
            if (t < 1 && l.place != kGround) {
                const float x = (l.who == kLeft ? 1 : -1) * stand(l.place).x;
                for (const int way : {-1, 1})
                    sprite(Main, kSpark, (c.seconds(tick) - c.seconds(l.tick)) * kFps,
                           Affine::move(x + way * static_cast<float>(n("spark_reach") * t), static_cast<float>(n("spark_y")) + cam) * Affine::scale(2, 2));
            }
            break;
        }
    }
    SDL_SetRenderClipRect(renderer_, nullptr);
}

}  // namespace seesaw
