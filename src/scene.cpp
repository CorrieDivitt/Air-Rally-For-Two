// SPDX-License-Identifier: GPL-3.0-or-later
#include "scene.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
constexpr double kCloudBanks = 6144;   // ticks: from here on the clouds pile up in front of the planes
constexpr float kPi = 3.14159265f;
constexpr double kFps = 60;                 // the original's animation clock
constexpr double kSmash = 48;
enum { Main = 0, Back = 1, Rainbow = 2 };   // animation files
enum { SkyTint = 0, CloudTint = 1, PlaneTint = 2, OverlayTint = 3 };
// Animation numbers inside the imported files.
constexpr int kPlaneAnim[2] = {1, 2}, kRest[2] = {9, 15}, kSwing[2] = {7, 13}, kReady[2] = {4, 12};
constexpr int kReadySlow = 5, kReadyLong = 6, kTossAnim = 14, kTalk = 16, kCatchAnim = 17, kShuttle = 18,
              kPropeller = 21, kPuff = 23;
constexpr int kCloudAnim = 2, kSnowAnim = 11;

float lerp(float a, float b, float t) { return a + (b - a) * t; }
}

Affine Affine::turn(float degrees) {
    const float r = degrees * kPi / 180, c = std::cos(r), s = std::sin(r);
    return {c, -s, 0, s, c, 0};
}

int Scene::Sheet::length(int anim) const {
    int total = 0;
    for (const Key& k : anims.at(anim)) total += k.frames;
    return total;
}

const Scene::Key& Scene::Sheet::key(int anim, double frame) const {
    const auto& keys = anims.at(anim);
    double total = 0;
    for (const Key& k : keys) {
        total += k.frames;
        if (total > frame) return k;
    }
    return keys.back();
}

Scene::Scene(SDL_Renderer* renderer, const std::string& dir, const Json& data, const Song& song)
    : renderer_(renderer), song_(song), constants_(data["constants"]), scenery_(data["scenery"]), events_(data["events"]) {
    const Json art = Json::load(dir + "/sprites/sprites.json");
    for (const char* name : {"badminton", "badminton_bg", "badminton_bg_02"}) {
        const Json& a = art["animations"][name];
        Sheet s;
        const std::string file = dir + "/sprites/" + art["textures"].at(a["sheet"].i())["file"].text;
        SDL_Surface* image = SDL_LoadPNG(file.c_str());
        if (!image) throw std::runtime_error("cannot read " + file);
        s.texture = SDL_CreateTextureFromSurface(renderer_, image);
        SDL_DestroySurface(image);
        if (!s.texture) throw std::runtime_error("cannot use " + file + ": " + SDL_GetError());
        SDL_SetTextureBlendMode(s.texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(s.texture, SDL_SCALEMODE_LINEAR);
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
            s.cells.push_back(parts);
        }
        for (const Json& anim : a["animations"].items) {
            std::vector<Key> keys;
            for (const Json& key : anim.items)
                keys.push_back({key["cell"].i(), key["frames"].i(), key["pos"].at(0).f(), key["pos"].at(1).f(),
                                key["scale"].at(0).f(), key["scale"].at(1).f(), key["angle"].f(), key["opacity"].f() / 255});
            s.anims.push_back(keys);
        }
        sheets_.push_back(std::move(s));
    }
    focus_ = static_cast<float>(n("focus"));
    cx_ = static_cast<float>(n("centre_x"));
    cy_ = static_cast<float>(n("centre_y"));
    near_ = static_cast<float>(n("near"));
    far_ = static_cast<float>(n("far"));
    reset(Mode::CoopEasy, 1);
}

Scene::~Scene() {
    for (Sheet& s : sheets_) SDL_DestroyTexture(s.texture);
}

void Scene::reset(Mode mode, unsigned seed, bool clearView) {
    clearView_ = clearView;
    pair_ = false;
    rng_.seed(seed);
    mode_ = mode;
    now_ = 0;
    tick_ = -1e9;
    nextEvent_ = 0;
    lap_ = 0;
    const float start = static_cast<float>(song_.rules[0].distance);
    planes_[0] = {static_cast<float>(n("p1_x")), static_cast<float>(n("p1_y")), start, 0, {kRest[0], -100}};
    planes_[1] = {static_cast<float>(n("p2_x")), static_cast<float>(n("p1_y")), start, 0, {kRest[1], -100}};
    shuttles_[0] = shuttles_[1] = {};
    active_ = 0;
    later_.clear();
    shapes_.clear();
    puffs_.clear();
    speed_ = speedTarget_ = n("speed_base") * 20 / n("speed_percent");
    snow_ = night_ = false;
    readyTick_ = -1e9;
    for (int i = 0; i < 4; ++i) tint_[i] = tintFrom_[i] = tintTo_[i] = {};
    tintStart_ = -1e9;
    clouds_.assign(constants_["clouds"].i(), {});
    for (Cloud& c : clouds_) spawnCloud(c, true);
    const float pick = random();
    set_ = pick < 0.1f ? 0 : pick < 0.6f ? 1 : 2;
    items_.clear();
    for (const Json& row : scenery_.at(set_).items)
        items_.push_back({{row["pos"].at(0).f(), row["pos"].at(1).f(), row["pos"].at(2).f()}, 0, 0});
}

int Scene::layer(float z) const {
    const float t = (z - near_) / (far_ - near_);
    const float span = static_cast<float>(n("layer_far") - n("layer_near"));
    return static_cast<int>(n("layer_near")) + static_cast<int>(span * (1 - (1 - t) * (1 - t)));
}

bool Scene::playing(int who) const {
    const Anim& a = planes_[who].actor;
    return (now_ - a.start) * kFps < sheets_[Main].length(a.id);
}

Affine Scene::planeAt(int who) const {
    const Plane& p = planes_[who];
    const float s = k(p.z), bob = static_cast<float>(n("bob_size"));
    const float phase = static_cast<float>(p.phase) * kPi / 180;
    const float x = p.x + static_cast<float>(n("bob_x")) * bob * std::cos(phase), y = p.y + bob * std::sin(phase);
    const float size = static_cast<float>(n("plane_scale")) * s;
    return Affine::move(x * s + cx_, y * s + cy_) * Affine::scale(size, size);
}

SDL_FPoint Scene::planeOnScreen(int who) const {
    const Affine a = planeAt(who);
    return {a.tx, a.ty};
}

Scene::Vec Scene::hitPoint(int who) const {
    const Plane& p = planes_[who];
    return {p.x + static_cast<float>(n(who ? "p2_hit_x" : "p1_hit_x")), p.y + static_cast<float>(n("p1_hit_y")), p.z};
}

Scene::Vec Scene::shuttleAt(const Shuttle& s, double tick, float* angle) const {
    const float t = static_cast<float>((tick - s.start) / s.ticks);
    Vec to = s.kind == Shuttle::Pop ? s.to : hitPoint(s.target);
    if (s.kind != Shuttle::Pop) to.y += s.lift;
    Vec p{lerp(s.from.x, to.x, t), lerp(s.from.y, to.y, t) + 4 * s.curve * t * (1 - t), lerp(s.from.z, to.z, t)};
    if (angle) {
        *angle = lerp(s.angle0, s.angle1, t);
        if (s.kind == Shuttle::Flight) {  // near rallies tilt more
            *angle *= static_cast<float>(song_.rules[3].distance) / planes_[1].z;
            if (s.right) *angle += 180;
        }
        if (s.kind == Shuttle::Pop)
            *angle = s.angle0 + s.spin * static_cast<float>((tick - s.start) * song_.secondsPerTick * kFps);
    }
    return p;
}

void Scene::event(const Event& e) {
    if (e.tick > tick_ + 1) {   // the picture may be behind the match (calibration)
        later_.push_back(e);
        return;
    }
    const int w = e.who;
    switch (e.type) {
    case Event::Toss: {
        if (e.ball < 0) active_ = 1 - active_;   // a missed one may still be falling
        Shuttle s;
        s.kind = Shuttle::Toss;
        const Plane& p = planes_[w];
        s.from = {p.x + static_cast<float>(n(w ? "p2_toss_x" : "p1_toss_x")), p.y + static_cast<float>(n("p1_toss_y")), p.z};
        s.target = w;
        s.start = e.tick;
        s.ticks = n("toss_ticks");
        s.curve = static_cast<float>(n("toss_curve"));
        s.angle0 = static_cast<float>(n("toss_angle_from"));
        s.angle1 = static_cast<float>(n("toss_angle_to"));
        if (w == 0) s.angle1 = s.angle0 - (s.angle1 - s.angle0);
        s.lift = e.ball == 1 ? -34.0f : 0.0f;
        shuttles_[e.ball < 0 ? active_ : e.ball] = s;
        play(w, w ? kTossAnim : kReady[0]);  // the left player has no toss picture
        break;
    }
    case Event::Hit: {
        Shuttle& old = shuttles_[e.ball < 0 ? active_ : e.ball];
        Shuttle s;
        s.lift = e.ball == 1 ? -34.0f : 0.0f;
        s.kind = Shuttle::Flight;
        s.from = old.kind == Shuttle::None ? hitPoint(w) : shuttleAt(old, e.tick, nullptr);
        s.target = 1 - w;
        s.start = e.tick;
        // On the beat the incoming shuttle is still just short of player 1's racket, as in the original.
        const double late = w == 1 ? song_.rules[2].window[2] : 0;
        s.ticks = std::max(1.0, e.due + late - e.tick);
        s.curve = static_cast<float>(n("hit_curve") * (e.shot == Shot::Slow ? 2 : 1));
        const float a0 = static_cast<float>(n("hit_angle_from")), a1 = static_cast<float>(n("hit_angle_to"));
        s.angle0 = w ? a0 : a1;
        s.angle1 = w ? a1 : a0;
        s.right = w == 0;
        old = s;
        play(w, kSwing[w]);
        burst(w);
        const int o = 1 - w;
        if (o == 0) {
            if (!playing(0)) {
                const bool special = std::abs(readyTick_ - e.tick) < kSmash / 2 && readyKind_ == 2;
                play(0, special && !duel(mode_) ? kReadyLong : e.shot == Shot::Slow ? kReadySlow : kReady[0]);
            }
        } else {
            play(1, kReady[1]);
        }
        break;
    }
    case Event::Pop: {
        Shuttle& old = shuttles_[e.ball < 0 ? active_ : e.ball];
        if (old.kind != Shuttle::None) {
            const Vec at = shuttleAt(old, e.tick, nullptr), hp = hitPoint(w);
            const bool early = e.error < 0;
            Shuttle s;
            s.kind = Shuttle::Pop;
            s.from = {0.7f * hp.x + 0.3f * at.x, 0.7f * hp.y + 0.3f * at.y, hp.z};
            s.to = s.from;
            if (early) {
                const float d = static_cast<float>(n("pop_early_x"));
                s.to.x += w ? -d : d;
                s.to.z -= d;
            } else {
                s.to.z -= static_cast<float>(n("pop_late_z"));
            }
            s.start = e.tick;
            s.ticks = n("pop_ticks");
            s.curve = static_cast<float>(n("pop_curve"));
            s.spin = static_cast<float>(n("pop_spin")) * (early ? 1 : -1);
            old = s;
        }
        play(w, kSwing[w]);
        break;
    }
    case Event::Whiff:
        play(w, kSwing[w]);
        break;
    case Event::Talk: {
        const int id = planes_[1].actor.id;
        if (w == 1 && ((id == kSwing[1] && !playing(1)) || id == kTalk || id == kRest[1])) play(1, kTalk);
        break;
    }
    case Event::Catch:
        shuttles_[e.ball < 0 ? active_ : e.ball].kind = Shuttle::None;
        if (w == 1) play(1, kCatchAnim);
        break;
    default:
        break;
    }
}

bool Scene::shuttleSpot(int ball, double tick, SDL_FPoint& at, float& size) const {
    const Shuttle& s = shuttles_[ball];
    if (s.kind == Shuttle::None || tick < s.start) return false;
    const Vec p = shuttleAt(s, tick, nullptr);
    if (p.z < near_ || p.z > far_) return false;
    const float q = k(p.z);
    at = {p.x * q + cx_, p.y * q + cy_};
    size = q / k(static_cast<float>(song_.rules[1].distance));
    return true;
}

void Scene::burst(int who) {
    // The original only does this for the left player, bigger when the rival is far; the right one gets the plain size.
    const float g = who == 0 ? 1 + static_cast<float>(n("effect_row")) * row2_ : 1.0f;
    Puff flash{now_, static_cast<float>(n("flash_ticks")), g, static_cast<float>(n("flash_scale_to")) * g, 0, 0, 0, random() * 360, 0, who};
    puffs_.push_back(flash);
    const float shared = random() * 20 - 10;
    for (int i = 0; i < 5; ++i) {
        Puff p{};
        p.start = now_;
        p.ticks = static_cast<float>(n("puff_ticks"));
        p.s0 = static_cast<float>(n("puff_scale_from")) * g * (0.9f + 0.1f * random());
        p.s1 = static_cast<float>(n("puff_scale_to")) * g;
        p.r0 = g * (static_cast<float>(n("puff_radius")) + 10 * random());
        p.r1 = g * (120 + 15 * random());
        p.dir = 45.0f * i + shared + random() * 10 - 5;
        p.turn = random() * 360;
        p.frame = 1;
        p.who = who;
        puffs_.push_back(p);
    }
}

void Scene::spawnCloud(Cloud& c, bool anywhere) {
    const float width = static_cast<float>(n("cloud_x"));
    const float r = random(), q = random(), s = random(), extra = random(), m = random();
    c = {};
    c.snow = snow_ && random() < 0.8f;
    const float side = random() < 0.5f ? -1.0f : 1.0f;
    const float d = r * r * r * r;
    c.p.x = side * width * r * r;
    c.p.z = lerp(static_cast<float>(n("cloud_z")), static_cast<float>(n("cloud_z_side")), d);
    if (c.snow) {
        const float h = random();
        c.p.y = (random() < 0.5f ? -1.0f : 1.0f) * static_cast<float>(n("snow_y")) * h * h;
        c.turn = random() * 360;
    } else {
        c.p.y = static_cast<float>(n("cloud_y") - n("cloud_y_near") * q + n("cloud_y_side") * s * s * s * d);
        c.scale = 1 + d * static_cast<float>(n("cloud_scale") + n("cloud_scale_random") * extra);
        c.frame = std::min(2, static_cast<int>(random() * 3));
        bool keep = true;
        for (const Shape& shape : shapes_) {
            const double life = (tick_ - shape.start) / shape.ticks;
            if (life < 0 || life > 1) continue;
            const float e = 0.5f - 0.5f * std::cos(2 * kPi * static_cast<float>(life));
            const float half = 5 * shape.a * e;
            if (half <= 0 || std::abs(c.p.x - shape.x) > half) continue;
            const float b = 0.5f - 0.5f * std::cos(kPi * (c.p.x - shape.x + half) / half);
            const float lift = shape.a * e * b * (1 - m * m);
            if (shape.gap) {
                c.p.y += lift;
                keep = keep && random() < e * b;
            } else {
                c.p.y -= lift;
                const float t = random();
                c.scale *= 1 + static_cast<float>(n("hill_scale")) * e * b * t * t * t;
            }
        }
        if (!keep) c.scale = 0;
    }
    if (anywhere) c.p.z = lerp(near_, c.p.z, random());
    c.alive = true;
}

float Scene::clearance(const Cloud& c) const {
    if (!clearView_) return 1;
    const float s = k(c.p.z), radius = 100 * c.scale * s;
    float clear = 1;
    for (int i = 0; i < 2; ++i) {
        if (c.p.z > planes_[i].z) continue;   // behind the plane
        const SDL_FPoint p = planeOnScreen(i);
        // The plane with its pilot and racket, about 210 x 150 at the left player's distance.
        const float size = k(planes_[i].z) / k(static_cast<float>(song_.rules[1].distance));
        const float dx = std::max(0.0f, std::abs(c.p.x * s + cx_ - p.x) - 105 * size);
        const float dy = std::max(0.0f, std::abs(c.p.y * s + cy_ - (p.y - 20 * size)) - 75 * size);
        clear = std::min(clear, std::clamp((std::sqrt(dx * dx + dy * dy) - radius) / (0.35f * radius), 0.0f, 1.0f));
    }
    return clear;
}

void Scene::update(double tick, double seconds, const Match& match) {
    seconds = std::clamp(seconds, 0.0, 0.1);
    const float frames = static_cast<float>(seconds * kFps);
    tick_ = tick;
    now_ += seconds;
    row2_ = match.row(tick);

    if (match.missLimit() && tick >= Song::kLoopEnd + lap_) {   // the song goes back: so does the scenery, which is in daylight again by now
        lap_ += Song::kLoop;
        for (nextEvent_ = 0; nextEvent_ < events_.size() && events_.at(nextEvent_)["tick"].num() < Song::kLoopStart; ++nextEvent_)
            if (events_.at(nextEvent_)["kind"].text == "speed") speedTarget_ = n("speed_base") * events_.at(nextEvent_)["which"].num() / n("speed_percent");
    }
    for (; nextEvent_ < events_.size() && events_.at(nextEvent_)["tick"].num() + lap_ <= tick; ++nextEvent_) {
        const Json& e = events_.at(nextEvent_);
        const double when = e["tick"].num() + lap_;
        if (match.missLimit() && e["tick"].num() >= Song::kLoopEnd) break;
        const std::string& kind = e["kind"].text;
        const int which = e["which"].i();
        const Json& a = e["args"];
        if (kind == "speed") {
            speed_ = speedTarget_;
            speedTarget_ = n("speed_base") * which / n("speed_percent");
        } else if (kind == "tint" && which < 4 && a.size() >= 3) {
            tintTo_[which] = {a.at(0).f() / 255, a.at(1).f() / 255, a.at(2).f() / 255};
        } else if (kind == "tint_fade") {
            for (int i = 0; i < 4; ++i) tintFrom_[i] = tint_[i];
            tintStart_ = now_;
            tintSeconds_ = std::max(1, which) / kFps;
        } else if (kind == "night") {
            night_ = which != 0;
        } else if (kind == "snow") {
            snow_ = which != 0 && !clearView_;
        } else if (kind == "ready") {
            readyKind_ = which;
            readyTick_ = when;
        } else if (kind == "cloud_shape" && which == 2 && clearView_ && e["tick"].num() >= kCloudBanks) {
            // Easy course: the big cloud banks of the later song stay away. (Shape 3, a gap, only opens the view.)
        } else if (kind == "cloud_shape" && which >= 2 && a.size() >= 3) {
            shapes_.push_back({when, a.at(2).num(), static_cast<float>(n("cloud_x")) * (a.at(0).f() / 100 - 0.5f),
                               std::trunc(1.5f * a.at(1).f()), which == 3});
        }
    }
    shapes_.erase(std::remove_if(shapes_.begin(), shapes_.end(), [&](const Shape& s) { return tick > s.start + s.ticks; }), shapes_.end());

    const float fade = static_cast<float>(std::clamp((now_ - tintStart_) / tintSeconds_, 0.0, 1.0));
    if (tintStart_ >= 0)
        for (int i = 0; i < 4; ++i)
            tint_[i] = {lerp(tintFrom_[i].r, tintTo_[i].r, fade), lerp(tintFrom_[i].g, tintTo_[i].g, fade), lerp(tintFrom_[i].b, tintTo_[i].b, fade)};

    // Planes. They fly in from behind the camera two beats before the song starts.
    const float ease = 1 - std::pow(1 - static_cast<float>(n("plane_ease")), frames);
    if (tick >= song_.musicStart - 96) {
        const float target[2] = {static_cast<float>(song_.rules[1].distance), static_cast<float>(song_.rules[row2_].distance)};
        for (int i = 0; i < 2; ++i) planes_[i].z += (target[i] - planes_[i].z) * ease;
    }
    planes_[0].phase = std::fmod(planes_[0].phase + n("p1_bob") * frames, 360.0);
    planes_[1].phase = std::fmod(planes_[1].phase + n("p2_bob") * frames, 360.0);

    for (size_t i = 0; i < later_.size();) {
        if (later_[i].tick <= tick) {
            const Event e = later_[i];
            later_.erase(later_.begin() + i);
            event(e);
        } else {
            ++i;
        }
    }
    for (Shuttle& s : shuttles_)
        if (s.kind != Shuttle::None) {
            const Vec p = shuttleAt(s, tick, nullptr);
            if (p.y > n("shuttle_floor") || (p.z < near_ && s.kind != Shuttle::Toss)) s.kind = Shuttle::None;
        }
    puffs_.erase(std::remove_if(puffs_.begin(), puffs_.end(), [&](const Puff& p) {
        return (now_ - p.start) / song_.secondsPerTick > p.ticks; }), puffs_.end());

    // Clouds, snow and scenery stream towards the camera.
    speed_ += (speedTarget_ - speed_) * (1 - std::pow(1 - n("speed_ease"), static_cast<double>(frames)));
    const float move = static_cast<float>(speed_) * frames;
    const float w = static_cast<float>(n("view_w")) / 2, h = static_cast<float>(n("view_h")) / 2;
    for (Cloud& c : clouds_) {
        c.p.z -= move;
        const float s = c.p.z > 1 ? k(c.p.z) : 1000, radius = 120 * c.scale * s;
        const bool gone = c.p.z < near_ || c.scale <= 0 || std::abs(c.p.x * s + cx_) > w + radius || std::abs(c.p.y * s + cy_) > h + radius;
        if (gone) {
            spawnCloud(c, false);
        } else if (c.p.z > focus_) {
            c.alpha = std::min(1.0f, c.alpha + static_cast<float>(std::max(2.0, std::trunc(2 * speed_))) * frames / 255);
        } else {
            const float u = (c.p.z - near_) / (focus_ - near_);
            c.alpha = std::min(c.alpha + 0.2f * frames, 1 - (1 - u) * (1 - u) * (1 - u));
        }
    }
    const Json& rows = scenery_.at(set_);
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        const Json& row = rows.at(i);
        it.p.z -= move;
        it.p.x += row["speed_x"].f() * frames;
        if (it.p.z < near_ && row["loop"].b()) {
            it.p = {row["pos"].at(0).f(), row["pos"].at(1).f(), it.p.z + static_cast<float>(n("scenery_return"))};
            it.alpha = 0;
        }
        if (it.p.z >= near_ && it.p.z <= far_) it.alpha = std::min(1.0f, it.alpha + frames / 255);
        it.night = std::clamp(it.night + (night_ ? frames : -frames) / 255, 0.0f, 1.0f);
    }
}

void Scene::sprite(int sheet, int anim, double frame, const Affine& at, int lay, Tint tint, float alpha) {
    const Sheet& s = sheets_[sheet];
    const Key& key = s.key(anim, frame);
    const Affine base = at * Affine::move(key.x, key.y) * Affine::turn(key.angle) * Affine::scale(key.sx, key.sy);
    for (const Part& p : s.cells.at(key.cell)) {
        const float a = alpha * key.alpha * p.alpha;
        if (a <= 0.002f) continue;
        const Affine m = base * Affine::move(p.x, p.y) * Affine::turn(p.angle) * Affine::scale(p.w, p.h);
        Quad q;
        q.layer = lay;
        q.sheet = sheet;
        const float cx[4] = {-0.5f, 0.5f, 0.5f, -0.5f}, cy[4] = {-0.5f, -0.5f, 0.5f, 0.5f};
        for (int i = 0; i < 4; ++i) {
            q.v[i].position = {view_.x + view_.w / 2 + (m.a * cx[i] + m.b * cy[i] + m.tx) * scale_,
                               view_.y + view_.h / 2 + (m.c * cx[i] + m.d * cy[i] + m.ty) * scale_};
            q.v[i].color = {tint.r, tint.g, tint.b, a};
            q.v[i].tex_coord = {cx[i] < 0 ? p.u0 : p.u1, cy[i] < 0 ? p.v0 : p.v1};
        }
        // Scenery passing the camera grows to thousands of pixels, mostly out of sight: leave out what cannot be seen.
        const auto beyond = [&](auto outside) { return std::all_of(q.v, q.v + 4, outside); };
        if (beyond([&](const SDL_Vertex& v) { return v.position.x < view_.x; }) || beyond([&](const SDL_Vertex& v) { return v.position.x > view_.x + view_.w; }) ||
            beyond([&](const SDL_Vertex& v) { return v.position.y < view_.y; }) || beyond([&](const SDL_Vertex& v) { return v.position.y > view_.y + view_.h; })) continue;
        // A sprite that comes right up to the camera grows to tens of thousands of pixels. SDL's software renderer scales all of
        // it first and then overflows finding the part in sight (a crash), so a very large upright one is cut to the view here.
        const auto huge = [&](float SDL_FPoint::*side) { return std::abs(q.v[2].position.*side - q.v[0].position.*side) > 8192; };
        if ((huge(&SDL_FPoint::x) || huge(&SDL_FPoint::y)) && q.v[0].position.y == q.v[1].position.y && q.v[1].position.x == q.v[2].position.x) {
            const auto cut = [&](float SDL_FPoint::*side, float low, float high) {
                const float from = q.v[0].position.*side, size = q.v[2].position.*side - from;
                const float t0 = q.v[0].tex_coord.*side, texture = q.v[2].tex_coord.*side - t0;
                for (SDL_Vertex& v : q.v) {
                    v.position.*side = std::clamp(v.position.*side, low, high);
                    v.tex_coord.*side = t0 + texture * ((v.position.*side - from) / size);
                }
            };
            cut(&SDL_FPoint::x, view_.x, view_.x + view_.w);
            cut(&SDL_FPoint::y, view_.y, view_.y + view_.h);
        }
        quads_.push_back(q);
    }
}

Affine Scene::anchor(int sheet, int anim, double frame, int part) const {
    const Key& key = sheets_[sheet].key(anim, frame);
    const auto& parts = sheets_[sheet].cells.at(key.cell);
    const Affine base = Affine::move(key.x, key.y) * Affine::turn(key.angle) * Affine::scale(key.sx, key.sy);
    if (part >= static_cast<int>(parts.size())) return base;
    return base * Affine::move(parts[part].x, parts[part].y) * Affine::turn(parts[part].angle);
}

void Scene::drawAlone(int which, float size) {
    int width = 0, height = 0;
    SDL_GetCurrentRenderOutputSize(renderer_, &width, &height);
    scale_ = size;
    view_ = {0, 0, static_cast<float>(width), static_cast<float>(height)};
    quads_.clear();
    if (which == 2) {
        sprite(Main, kShuttle, 0, {}, 10, {});
    } else {
        sprite(Main, kPlaneAnim[which], 0, {}, 10, {});
        sprite(Main, kPropeller, 0, anchor(Main, kPlaneAnim[which], 0, 1), 20, {});
        sprite(Main, kRest[which], 0, anchor(Main, kPlaneAnim[which], 0, 0), 0, {});
    }
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
    SDL_RenderClear(renderer_);
    submit();
}

void Scene::draw(const Veil& veil) {
    int width = 0, height = 0;
    SDL_GetCurrentRenderOutputSize(renderer_, &width, &height);
    const float vw = static_cast<float>(n("view_w")), vh = static_cast<float>(n("view_h"));
    scale_ = std::min(width / vw, height / vh);
    view_ = {(width - vw * scale_) / 2, (height - vh * scale_) / 2, vw * scale_, vh * scale_};
    quads_.clear();

    const Affine sky = Affine::move(0, static_cast<float>(n("sky_y")));
    sprite(Back, 0, 0, sky, constants_["layer_sky"].i(), tint_[SkyTint]);
    sprite(Back, 0, 1, sky, constants_["layer_overlay"].i(), tint_[OverlayTint]);
    for (const Cloud& c : clouds_) {
        if (c.p.z < near_ || c.scale <= 0) continue;
        const float s = k(c.p.z);
        const Affine at = Affine::move(c.p.x * s + cx_, c.p.y * s + cy_) * Affine::scale(c.scale * s, c.scale * s) * Affine::turn(c.turn);
        if (c.snow) sprite(Back, kSnowAnim, std::fmod(now_ * kFps, sheets_[Back].length(kSnowAnim)), at, layer(c.p.z), {}, c.alpha);
        else sprite(Back, kCloudAnim, c.frame, at, layer(c.p.z), tint_[CloudTint], c.alpha * clearance(c));
    }
    const Json& rows = scenery_.at(set_);
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        if (it.p.z < near_ || it.p.z > far_) continue;
        const Json& row = rows.at(i);
        const int sheet = row["sheet"].i(), anim = row["anim"].i(), fixed = row["frame"].i(), night = row["night"].i();
        const float s = k(it.p.z), size = row["scale"].f() * s;
        const Affine at = Affine::move(it.p.x * s + cx_, it.p.y * s + cy_) * Affine::scale(size, size);
        const double frame = fixed >= 0 ? fixed : std::fmod(now_ * kFps, sheets_[sheet].length(anim));
        sprite(sheet, anim, frame, at, layer(it.p.z), row["tint"].b() ? tint_[SkyTint] : Tint{}, it.alpha);
        if (night >= 0 && it.night > 0) sprite(Back, night, row["night_frame"].i(), at, layer(it.p.z) - 1, {}, it.alpha * it.night);
    }
    for (int i = 0; i < 2; ++i) {
        const Plane& p = planes_[i];
        if (p.z < near_) continue;
        const Affine at = planeAt(i);
        const int lay = layer(p.z);
        sprite(Main, kPlaneAnim[i], 0, at, lay, tint_[PlaneTint]);
        sprite(Main, kPropeller, std::fmod(now_ * kFps, sheets_[Main].length(kPropeller)), at * anchor(Main, kPlaneAnim[i], 0, 1), lay + 10, tint_[PlaneTint]);
        sprite(Main, p.actor.id, (now_ - p.actor.start) * kFps, at * anchor(Main, kPlaneAnim[i], 0, 0), lay - 10, tint_[PlaneTint]);
        const Affine racket = at * anchor(Main, kPlaneAnim[i], 0, 2);
        for (const Puff& f : puffs_) {
            if (f.who != i) continue;
            const float t = std::clamp(static_cast<float>((now_ - f.start) / song_.secondsPerTick) / f.ticks, 0.0f, 1.0f);
            const float e = 1 - (1 - t) * (1 - t), size = lerp(f.s0, f.s1, e), r = lerp(f.r0, f.r1, e), dir = f.dir * kPi / 180;
            sprite(Main, kPuff, f.frame, racket * Affine::move(r * std::cos(dir), -r * std::sin(dir)) * Affine::scale(size, size) * Affine::turn(f.turn), lay + 15, {});
        }
    }
    for (const Shuttle& s : shuttles_) {
        if (s.kind == Shuttle::None) continue;
        Tint tint = tint_[PlaneTint];
        if (pair_) tint = &s == shuttles_ ? Tint{1.0f, 0.16f, 0.10f} : Tint{0.15f, 0.45f, 1.0f};
        const int copies = s.kind == Shuttle::Flight ? 16 : 0;
        const double span = 1 / kFps / song_.secondsPerTick;
        for (int i = 0; i <= copies; ++i) {
            const bool real = i == copies;
            const double t = real ? tick_ : tick_ - span * (copies - i) / copies;
            if (t < s.start) continue;
            float angle = 0;
            const Vec p = shuttleAt(s, t, &angle);
            if (p.z < near_ || p.z > far_) continue;
            const float q = k(p.z), size = static_cast<float>(n("plane_scale")) * q;
            const float alpha = real ? 1.0f : (static_cast<float>(n("trail_opacity_first")) + i * static_cast<float>(n("trail_opacity")) / 16) / 255;
            sprite(Main, kShuttle, 0, Affine::move(p.x * q + cx_, p.y * q + cy_) * Affine::turn(angle) * Affine::scale(size, size), layer(p.z), tint, alpha);
        }
    }

    if (veil.flip > 0) {   // turned over its middle line
        const float middle = view_.y + view_.h / 2;
        for (Quad& q : quads_) {
            for (SDL_Vertex& v : q.v) v.position.y = middle + (v.position.y - middle) * (1 - 2 * veil.flip);
            if (veil.flip > 0.5f) std::swap(q.v[0], q.v[3]), std::swap(q.v[1], q.v[2]);   // SDL's software drawing drops a rectangle wound backwards
        }
    }
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    submit();
    cover(veil);
}

void Scene::cover(const Veil& c) {
    if (c.clouds <= 0 && c.night <= 0) return;
    const float w = static_cast<float>(n("view_w")) / 2, h = static_cast<float>(n("view_h")) / 2;
    const auto sheet = [&](float r, float g, float b, float a) {   // one colour over everything
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColorFloat(renderer_, r, g, b, a);
        SDL_RenderFillRect(renderer_, &view_);
    };
    if (c.night > 0) sheet(0.008f, 0.016f, 0.055f, 0.93f * c.night);
    if (c.clouds <= 0) return;
    sheet(0.80f, 0.85f, 0.92f, 0.55f * c.clouds);
    quads_.clear();
    float widest[3] = {1, 1, 1};
    for (int f = 0; f < 3; ++f) {
        const Key& key = sheets_[Back].key(kCloudAnim, f);
        for (const Part& p : sheets_[Back].cells.at(key.cell)) widest[f] = std::max(widest[f], 2 * (std::abs(p.x) + p.w / 2) * std::abs(key.sx));
    }
    const float span = 2 * w + 260;
    for (int i = 0; i < 35; ++i) {   // five rows drifting across, placed unevenly but the same every time
        const float uneven = static_cast<float>((i * 7 + 3) % 11) / 11;
        const float x = std::fmod(i % 7 * span / 7 + uneven * 90 + static_cast<float>(now_) * (14 + 9 * (i / 7 % 3)), span) - span / 2;
        const float y = -h + 40 + i / 7 * (2 * h - 60) / 4 + (uneven - 0.5f) * 50;
        const float wide = 250 + 110 * static_cast<float>((i * 5 + 1) % 7) / 7;
        const float scale = wide / widest[i % 3];
        sprite(Back, kCloudAnim, i % 3, Affine::move(x, y) * Affine::scale(scale, scale), 0, tint_[CloudTint], 0.9f * c.clouds);
    }
    submit();
}

void Scene::submit() {
    std::stable_sort(quads_.begin(), quads_.end(), [](const Quad& a, const Quad& b) { return a.layer > b.layer; });
    const SDL_Rect clip{static_cast<int>(view_.x), static_cast<int>(view_.y), static_cast<int>(std::ceil(view_.w)), static_cast<int>(std::ceil(view_.h))};
    SDL_SetRenderClipRect(renderer_, &clip);
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    for (size_t i = 0; i < quads_.size();) {
        const int sheet = quads_[i].sheet;
        vertices.clear();
        indices.clear();
        for (; i < quads_.size() && quads_[i].sheet == sheet; ++i) {
            const int first = static_cast<int>(vertices.size());
            vertices.insert(vertices.end(), quads_[i].v, quads_[i].v + 4);
            for (int j : {0, 1, 2, 0, 2, 3}) indices.push_back(first + j);
        }
        SDL_RenderGeometry(renderer_, sheets_[sheet].texture, vertices.data(), static_cast<int>(vertices.size()), indices.data(), static_cast<int>(indices.size()));
    }
    SDL_SetRenderClipRect(renderer_, nullptr);
}
