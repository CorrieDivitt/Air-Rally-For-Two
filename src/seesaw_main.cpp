// SPDX-License-Identifier: GPL-3.0-or-later
// See-Saw for two: window, menu, controls, the LAN connection and the main loop.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#define _dup dup
#define _dup2 dup2
#define _close close
#define _fileno fileno
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "net.h"
#include "seesaw_rules.h"
#include "seesaw_scene.h"
#include "sound.h"

namespace {
using seesaw::Kind;
using seesaw::kLeft;
using seesaw::kRight;

constexpr uint16_t kPort = 47812;   // not Air Rally's
constexpr double kNetStartMs = -6000;   // a second before the music, so two PCs can line up their songs in the silence
const SDL_Color kWhite{255, 255, 255, 255}, kYellow{255, 224, 70, 255}, kBlue{90, 180, 255, 255}, kRed{255, 90, 80, 255},
    kGreen{120, 240, 130, 255}, kGrey{200, 208, 216, 255};
const char* const kSides[2] = {"LEFT", "RIGHT"};
const char* const kModeNames[3] = {"CO-OP EASY", "CO-OP MEMORY", "COMPETITIVE"};
const char* const kLevels[5] = {"EASY", "MEDIUM", "HARD", "MASTER", "NEVER MISSES"};

struct Options {
    std::string data, record, shots;
    std::vector<double> beats;
    std::vector<std::string> peers;
    bool autoplay = false, pause = false, nobody = false, mute = false, quiet = false, sounds = false, lanHost = false, lanJoin = false, lanCpu = false;
    int mode = -1, opponent = -1, side = -1, level = -1, missEvery = 0, nearEvery = 0, netDelay = 0;
    double shiftMs = 0, until = 1e9;
    uint16_t port = kPort, peerPort = kPort;
};

std::string text(const char* format, auto... args) {
    char b[500];
    std::snprintf(b, sizeof b, format, args...);
    return b;
}
Kind kindOf(int mode) { return mode == 2 ? Kind::Versus : mode == 1 ? Kind::CoopMemory : Kind::CoopEasy; }
// The network game's own words for our three modes.
Mode linkMode(int mode) { return mode == 2 ? Mode::Versus : mode == 1 ? Mode::CoopMemory : Mode::CoopEasy; }
int modeOf(Mode m) { return m == Mode::Versus ? 2 : m == Mode::CoopMemory ? 1 : 0; }

// The sound mixer counts in one constant unit; See-Saw's tempo changes, so its unit is a millisecond of the song.
Song clockSong(const seesaw::Chart& c) {
    Song s;
    s.secondsPerTick = 0.001;
    s.musicStart = c.seconds(c.musicStart) * 1000;
    s.endTick = c.seconds(c.endTick) * 1000;
    s.musicVolume = c.musicVolume;
    return s;
}

class App {
public:
    enum State { Menu, Lobby, Playing, Results };

    App(SDL_Window* window, SDL_Renderer* renderer, const Options& o)
        : window_(window), r_(renderer), options_(o), chart_(seesaw::Chart::load(Json::load(o.data + "/chart.json"), Json::load(o.data + "/scene.json"))),
          stage_(renderer, o.data, Json::load(o.data + "/scene.json")), idle_(std::make_unique<seesaw::Rally>(chart_, Kind::CoopMemory)),
          song_(clockSong(chart_)) {}

    // ---- files beside the program
    static std::string beside(const char* name) {
        const char* base = SDL_GetBasePath();
        return std::string(base ? base : "") + name;
    }
    void loadSettings() {   // "name number" pairs
        FILE* f = std::fopen(beside("settings.txt").c_str(), "r");
        if (!f) return;
        char key[40];
        int v = 0;
        while (std::fscanf(f, "%39s %d", key, &v) == 2) {
            const std::string k = key;
            if (k == "mode") mode_ = std::clamp(v, 0, 2);
            if (k == "opponent") opponent_ = std::clamp(v, 0, 1);
            if (k == "side") side_ = v != 0;
            if (k == "cpu_level") level_ = std::clamp(v, 0, 4);
            if (k == "delay_ms") offsetMs_ = std::clamp(v, -100, 300);
            if (k == "swap_controls") swap_ = v != 0;
        }
        std::fclose(f);
    }
    void save() const {
        if (options_.quiet || options_.autoplay) return;   // tests do not change what the player has chosen
        if (FILE* f = std::fopen(beside("settings.txt").c_str(), "w")) {
            std::fprintf(f, "mode %d\nopponent %d\nside %d\ncpu_level %d\ndelay_ms %d\nswap_controls %d\n", mode_, opponent_, side_, level_, offsetMs_, swap_);
            std::fclose(f);
        }
    }
    // Matches and what happened to the connection. Never any addresses.
    void log(const std::string& what) const {
        if (options_.quiet) return;
        const std::string path = beside("network-log.txt");
        std::error_code e;
        const bool big = std::filesystem::file_size(path, e) > 200000 && !e;
        if (FILE* f = std::fopen(path.c_str(), big ? "w" : "a")) {
            SDL_Time now = 0;
            SDL_DateTime d{};
            SDL_GetCurrentTime(&now);
            SDL_TimeToDateTime(now, &d, true);
            std::fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d  %s\n", d.year, d.month, d.day, d.hour, d.minute, d.second, what.c_str());
            std::fclose(f);
        }
        std::printf("%s\n", what.c_str());
        std::fflush(stdout);
    }

    // ---- the clock. Chart ticks of what is being heard at that moment.
    double heard(Uint64 ns) const { return chart_.tick(sound_.tickAt(ns) / 1000); }
    // The same, moved by the delay correction: this is what presses and misses are judged by.
    double judged(Uint64 ns) const { return chart_.tick(sound_.tickAt(ns) / 1000 - offsetMs_ / 1000.0); }

    // ---- matches
    bool local(int who) const { return link_ ? who == me_ : opponent_ == 1 || who == side_; }
    void newRally(int mode) {
        mode_ = mode;
        rally_ = std::make_unique<seesaw::Rally>(chart_, kindOf(mode));
        robots_.clear();
        seen_ = 0;
        note_[0] = note_[1] = {};
        bot_ = -1e9;
        botCount_ = 0;
        news_ = {};
        paused_ = false;
        choice_ = 0;
    }
    void begin() {   // on this PC alone
        const unsigned seed = static_cast<unsigned>(SDL_GetTicksNS() / 1000);
        newRally(mode_);
        if (opponent_ == 0) robots_.emplace_back(1 - side_, seed, static_cast<Level>(level_));
        sound_.start(song_.musicStart);
        state_ = Playing;
        log(text("match starts, %s, %s", kModeNames[mode_], opponent_ == 1 ? "two on this PC" : text("against the computer (%s), you are %s", kLevels[level_], kSides[side_]).c_str()));
        flush();
    }
    void toMenu(const std::string& why = "") {
        if (link_) link_.reset();
        rally_.reset();
        robots_.clear();
        state_ = Menu;
        choice_ = 4;   // START
        paused_ = false;
        notice_ = why;
        sound_.pause(false);
        sound_.start(song_.musicStart);
    }
    std::string summary() const {
        const seesaw::Rally& m = *rally_;
        const auto counts = [&](int who) {
            const Tally& t = m.tally(who);
            return text("%s %d perfect, %d good, %d near, %d missed", kSides[who], t.perfect, t.good, t.nearly, t.missed);
        };
        std::string s = m.kind() == Kind::Versus ? text("misses %d - %d, ", m.misses(0), m.misses(1)) + (m.winner() < 0 ? "draw" : text("%s wins", kSides[m.winner()]))
                                                 : text("together %.2f%%", m.accuracy());
        return s + "; " + counts(0) + "; " + counts(1) + text("; %zu landings", m.landed().size());
    }
    void finish() {
        state_ = Results;
        choice_ = 0;
        log("match over: " + summary());
        if (link_) log(netText());
        std::printf("sound clock jumps %d, latest request %.2f ms late\n", sound_.underruns(), sound_.jitterMs());
    }
    std::string netText() const {
        return text("news of the rival's landings: %d, on average %.0f and at most %.0f ms after the landing; refused %d; round trip %.0f ms, longest silence %.0f ms",
                    news_.count, news_.count ? news_.sum / news_.count : 0.0, news_.worst, news_.refused, link_->roundTripMs(), link_->longestSilenceMs());
    }

    // What the rules want heard and told.
    void flush() {
        for (const Outcome& o : rally_->takeOutcomes())
            if (link_) link_->send(o, SDL_GetTicksNS());
        for (const SoundRequest& s : rally_->takeSounds()) {
            const int bpm = static_cast<int>(std::lround(chart_.bpm(s.tick)));
            sound_.play({s.sound * 1000 + bpm, chart_.seconds(s.tick) * 1000, s.volume});
            if (options_.sounds) std::printf("sound %d at %d bpm for beat %.3f (%.1f ms)\n", s.sound, bpm, s.tick / 48, chart_.seconds(s.tick) * 1000);
        }
        for (; seen_ < rally_->landed().size(); ++seen_) {
            const seesaw::Landed& l = rally_->landed()[seen_];
            if (!l.automatic) note_[l.who] = {l.judge, l.tick - l.due, l.tick, l.place};
        }
    }

    // ---- LAN
    void openLink(bool host) {
        link_.reset();
        Link::Setup setup;
        setup.mode = linkMode(mode_);
        setup.hostSide = side_;
        link_ = std::make_unique<Link>(host, setup, chart_.fingerprint(), options_.peers, SDL_GetTicksNS(), options_.port, options_.peerPort,
                                       [] { return static_cast<uint64_t>(SDL_GetTicksNS()); });
        link_->pretendDelay(options_.netDelay);
        rally_.reset();
        state_ = Lobby;
        notice_.clear();
        log(host ? "LAN: hosting" : "LAN: looking for a host");
    }
    void beginRound(const Link::Round& round) {
        const int mode = modeOf(round.setup.mode);
        newRally(mode);   // ownMode_ keeps this PC's own choice, also through a second match
        me_ = link_->side();
        rally_->setRemote(1 - me_);
        if (options_.lanCpu) robots_.emplace_back(me_, static_cast<unsigned>(SDL_GetTicksNS() / 1000), static_cast<Level>(level_), 0.0);
        sound_.startAt(kNetStartMs, round.startAt);
        linedUp_ = false;
        state_ = Playing;
        log(text("match %u starts, %s: this PC has %s%s, round trip %.0f ms", round.number, kModeNames[mode], kSides[me_], options_.lanCpu ? ", played by the computer" : "", link_->roundTripMs()));
        flush();
    }
    void runLink(Uint64 now) {
        if (state_ == Playing) link_->setTick(sound_.tickAt(now));
        link_->update(now);
        if (options_.lanCpu && state_ == Lobby && link_->synced()) link_->setReady();
        if (link_->host() && (state_ == Lobby || state_ == Results) && link_->synced() && link_->ready() && link_->peerReady())
            link_->startRound(now + 1000000000, 0);
        if (const auto round = link_->takeRound()) beginRound(*round);
        const auto outcomes = link_->takeOutcomes();
        if (rally_ && (state_ == Playing || state_ == Results)) {
            for (const Outcome& o : outcomes) {
                const double late = (chart_.seconds(judged(now)) - chart_.seconds(o.tick)) * 1000;
                if (!rally_->apply(o)) ++news_.refused;
                news_.sum += late;
                news_.worst = news_.count++ ? std::max(news_.worst, late) : late;
                flush();
            }
            if (state_ == Playing && !linedUp_ && sound_.tickAt(now) > kNetStartMs + 600) {   // nothing sounds yet: follow the shared clock
                sound_.nudge((kNetStartMs - sound_.tickAt(now)) / 1000 + static_cast<double>(static_cast<Sint64>(now - link_->startAt())) / 1e9);
                linedUp_ = true;
            }
        }
        if (link_->ended()) {
            log("LAN: " + std::string(link_->error()) + (state_ == Playing ? text(" (at beat %.1f); ", tick_ / 48) + netText() : ""));
            const std::string why = link_->error();
            mode_ = ownMode_ >= 0 ? ownMode_ : mode_;
            toMenu(why);
        }
    }

    // ---- menus
    struct Item {
        std::string name, value;
        std::function<void(int)> act;
    };
    std::vector<Item> items() {
        std::vector<Item> m;
        const auto cycle = [this](int& v, int d, int n) { v = (v + d + n) % n; save(); };
        if (state_ == Playing && paused_) {
            m.push_back({"RESUME", "", [this](int) { paused_ = false; sound_.pause(false); }});
            m.push_back({"START AGAIN", "", [this](int) { sound_.pause(false); begin(); }});
            m.push_back({"BACK TO THE MENU", "", [this](int) { log("left the match: " + summary()); toMenu(); }});
        } else if (state_ == Results && !link_) {
            m.push_back({"PLAY AGAIN", "", [this](int) { begin(); }});
            m.push_back({"BACK TO THE MENU", "", [this](int) { toMenu(); }});
        } else if (state_ == Menu) {
            m.push_back({"MODE", kModeNames[mode_], [this, cycle](int d) { cycle(mode_, d, 3); }});
            m.push_back({"OPPONENT", opponent_ ? "TWO ON THIS PC" : "COMPUTER", [this, cycle](int d) { cycle(opponent_, d, 2); }});
            m.push_back({"YOU PLAY", kSides[side_], [this, cycle](int d) { cycle(side_, d, 2); }});
            m.push_back({"COMPUTER SKILL", kLevels[level_], [this, cycle](int d) { cycle(level_, d, 5); }});
            m.push_back({"START", "", [this](int) { save(); begin(); }});
            m.push_back({"LAN: HOST", "", [this](int) { save(); ownMode_ = mode_; openLink(true); }});
            m.push_back({"LAN: JOIN", "", [this](int) { save(); ownMode_ = mode_; openLink(false); }});
            m.push_back({"DELAY CORRECTION", text("%d MS", offsetMs_), [this](int d) { offsetMs_ = std::clamp(offsetMs_ + 5 * d, -100, 300); save(); }});
            m.push_back({"SWAP CONTROLS", swap_ ? "ON" : "OFF", [this](int) { swap_ = !swap_; save(); }});
            m.push_back({"FULL SCREEN", "", [this](int) { fullscreen(); }});
            m.push_back({"QUIT", "", [this](int) { quit_ = true; }});
        }
        return m;
    }
    void move(int d) {
        const int n = static_cast<int>(items().size());
        if (n) choice_ = (choice_ + d + n) % n;
    }
    void adjust(int d) {
        auto m = items();
        if (choice_ < static_cast<int>(m.size()) && !m[choice_].value.empty()) m[choice_].act(d);
    }
    void accept() {
        if (link_ && (state_ == Lobby || state_ == Results)) { if (link_->synced()) link_->setReady(); return; }
        auto m = items();
        if (choice_ < static_cast<int>(m.size())) m[choice_].act(m[choice_].value.empty() ? 0 : 1);
    }
    void back() {
        if (state_ == Playing && !link_) {
            paused_ = !paused_;
            choice_ = 0;
            sound_.pause(paused_);
        } else if (state_ == Playing) {   // the other PC goes on, so the song does not stop: ask first
            paused_ = !paused_;
        } else if (link_) {
            log("LAN: left from this PC" + (state_ == Results ? std::string(" after the match") : std::string()));
            mode_ = ownMode_ >= 0 ? ownMode_ : mode_;
            toMenu();
        } else if (state_ == Results) {
            toMenu();
        } else {
            choice_ = static_cast<int>(items().size()) - 1;   // to QUIT
        }
    }
    void fullscreen() { if (window_) SDL_SetWindowFullscreen(window_, !(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN)); }

    // ---- controls
    // With one person at this PC every key and gamepad is his. With two, the left keys and the first gamepad are the
    // left player's, the rest the right one's (the other way round if swapped).
    int owner(int set) const {
        if (link_) return me_;
        if (opponent_ == 0) return side_;
        return swap_ ? 1 - set : set;
    }
    int padOwner(SDL_JoystickID id) const {
        for (size_t i = 0; i < pads_.size(); ++i)
            if (SDL_GetGamepadID(pads_[i]) == id) return owner(static_cast<int>(std::min<size_t>(i, 1)));
        return -1;
    }
    void press(int who, Button button, Uint64 ns) {
        if (state_ != Playing || paused_ || !rally_ || who < 0 || !local(who)) return;
        rally_->press(who, button, judged(ns));
        flush();
    }
    // Left or right as the choice: the end of the seesaw on that side of the player is the outer one.
    void side(int who, int way, Uint64 ns) {
        if (who >= 0) press(who, (way > 0) == (who == kRight) ? Button::B : Button::A, ns);
    }
    void handle(const SDL_Event& e) {
        const bool playing = state_ == Playing && !paused_;
        switch (e.type) {
        case SDL_EVENT_QUIT:
            quit_ = true;
            break;
        case SDL_EVENT_KEY_DOWN: {
            if (e.key.repeat) break;
            const SDL_Scancode s = e.key.scancode;
            if (s == SDL_SCANCODE_ESCAPE) return back();
            if (s == SDL_SCANCODE_F11) return fullscreen();
            if (!playing) {
                if (state_ == Playing && link_) {   // the question "leave?"
                    if (s == SDL_SCANCODE_RETURN || s == SDL_SCANCODE_KP_ENTER) {
                        log(text("LAN: left from this PC at beat %.1f; ", tick_ / 48) + netText());
                        mode_ = ownMode_ >= 0 ? ownMode_ : mode_;
                        toMenu();
                    }
                    break;
                }
                if (s == SDL_SCANCODE_UP) move(-1);
                if (s == SDL_SCANCODE_DOWN) move(1);
                if (s == SDL_SCANCODE_LEFT) adjust(-1);
                if (s == SDL_SCANCODE_RIGHT) adjust(1);
                if (s == SDL_SCANCODE_RETURN || s == SDL_SCANCODE_KP_ENTER) accept();
                break;
            }
            if (s == SDL_SCANCODE_Z || s == SDL_SCANCODE_SPACE) press(owner(0), Button::A, e.key.timestamp);
            if (s == SDL_SCANCODE_X) press(owner(0), Button::B, e.key.timestamp);
            if (s == SDL_SCANCODE_COMMA || s == SDL_SCANCODE_KP_1) press(owner(1), Button::A, e.key.timestamp);
            if (s == SDL_SCANCODE_PERIOD || s == SDL_SCANCODE_KP_2) press(owner(1), Button::B, e.key.timestamp);
            if (s == SDL_SCANCODE_LEFT) side(owner(1), -1, e.key.timestamp);
            if (s == SDL_SCANCODE_RIGHT) side(owner(1), 1, e.key.timestamp);
            break;
        }
        case SDL_EVENT_GAMEPAD_ADDED:
            if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) pads_.push_back(g);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            for (size_t i = 0; i < pads_.size(); ++i)
                if (SDL_GetGamepadID(pads_[i]) == e.gdevice.which) {
                    SDL_CloseGamepad(pads_[i]);
                    pads_.erase(pads_.begin() + i);
                    break;
                }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            const int axis = e.gaxis.axis;
            if (axis > SDL_GAMEPAD_AXIS_LEFTY) break;
            const size_t pad = !pads_.empty() && SDL_GetGamepadID(pads_[0]) == e.gaxis.which ? 0 : 1;
            int& held = stick_[pad][axis];
            const int now = e.gaxis.value > 20000 ? 1 : e.gaxis.value < -20000 ? -1 : std::abs(e.gaxis.value) < 10000 ? 0 : held;
            if (now && now != held) {
                if (playing) { if (axis == SDL_GAMEPAD_AXIS_LEFTX) side(padOwner(e.gaxis.which), now, e.gaxis.timestamp); }
                else if (axis == SDL_GAMEPAD_AXIS_LEFTY) move(now);
                else adjust(now);
            }
            held = now;
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            const int b = e.gbutton.button;
            if (b == SDL_GAMEPAD_BUTTON_START) return state_ == Menu || state_ == Lobby ? accept() : state_ == Results ? accept() : back();
            if (!playing) {
                if (state_ == Playing && link_) {
                    if (b == SDL_GAMEPAD_BUTTON_SOUTH) {
                        log(text("LAN: left from this PC at beat %.1f; ", tick_ / 48) + netText());
                        mode_ = ownMode_ >= 0 ? ownMode_ : mode_;
                        toMenu();
                    } else if (b == SDL_GAMEPAD_BUTTON_EAST) paused_ = false;
                    break;
                }
                if (b == SDL_GAMEPAD_BUTTON_DPAD_UP) move(-1);
                if (b == SDL_GAMEPAD_BUTTON_DPAD_DOWN) move(1);
                if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT) adjust(-1);
                if (b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) adjust(1);
                if (b == SDL_GAMEPAD_BUTTON_SOUTH) accept();
                if (b == SDL_GAMEPAD_BUTTON_EAST) back();
                break;
            }
            const int who = padOwner(e.gbutton.which);
            if (b == SDL_GAMEPAD_BUTTON_SOUTH) press(who, Button::A, e.gbutton.timestamp);
            if (b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_WEST) press(who, Button::B, e.gbutton.timestamp);
            if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT) side(who, -1, e.gbutton.timestamp);
            if (b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) side(who, 1, e.gbutton.timestamp);
            break;
        }
        default:
            break;
        }
    }

    // ---- drawing; positions in the picture's own units, 0,0 in the middle
    SDL_FPoint pixel(float x, float y) const {
        const SDL_FRect v = stage_.view();
        return {v.x + v.w / 2 + x * stage_.scale(), v.y + v.h / 2 + y * stage_.scale()};
    }
    void label(float x, float y, float size, const std::string& s, SDL_Color c, int align = 0) {
        const float k = stage_.scale() * size, w = 8 * k * s.size();
        const SDL_FPoint at = pixel(x, y);
        const float px = at.x - (align == 0 ? w / 2 : align > 0 ? w : 0), py = at.y - 4 * k;
        SDL_SetRenderScale(r_, k, k);
        SDL_SetRenderDrawColor(r_, 0, 0, 0, 200);
        SDL_RenderDebugText(r_, px / k + 0.7f, py / k + 0.7f, s.c_str());
        SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, 255);
        SDL_RenderDebugText(r_, px / k, py / k, s.c_str());
        SDL_SetRenderScale(r_, 1, 1);
    }
    void box(float x, float y, float w, float h, SDL_Color c) {
        const SDL_FPoint at = pixel(x, y);
        const SDL_FRect b{at.x, at.y, w * stage_.scale(), h * stage_.scale()};
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
        SDL_RenderFillRect(r_, &b);
    }
    // Co-op easy: the player's next landings, coming towards the end of the lane on his own side.
    void lane(int who) {
        const float ring = who == kLeft ? -370.0f : 370.0f, far = who == kLeft ? -40.0f : 40.0f;
        box(std::min(ring, far), 213, std::abs(far - ring), 2, {255, 255, 255, 120});
        box(ring - 14, 200, 28, 28, {255, 255, 255, 90});
        const double now = chart_.seconds(tick_), ahead = 4 * 60 / chart_.bpm(tick_);
        for (size_t i = rally_->landed().size(); i + 1 < chart_.landings.size(); ++i) {
            const seesaw::Landing& l = chart_.landings[i];
            if (l.who != who) continue;
            const double left = (chart_.seconds(l.tick) - now) / ahead;
            if (left > 1) break;
            const float x = ring + static_cast<float>(std::max(0.0, left)) * (far - ring);
            box(x - 11, 203, 22, 22, l.to == seesaw::kInner ? SDL_Color{40, 120, 220, 235} : SDL_Color{230, 150, 20, 235});
            label(x, 214, 2, l.to == seesaw::kInner ? "I" : "O", kWhite);
        }
    }
    // The original's "You" under its player, in our own lettering; with two at this PC, who is who. It moves with the
    // picture, so it is out of sight at the top of a high jump.
    void signs() {
        const float y = 190 + stage_.camera(*rally_, tick_);
        if (y > 218) return;
        for (int who = 0; who < 2; ++who) {
            if (!local(who)) continue;
            const bool two = !link_ && opponent_ == 1;
            const std::string word = !two ? "You" : owner(0) == who ? "P1" : "P2";
            const float x = who == kLeft ? -120.0f : 120.0f;
            for (const float dx : {-2.0f, 0.0f, 2.0f})
                for (const float dy : {-2.0f, 0.0f, 2.0f}) label(x + dx, y + dy, 2.6f, word, {10, 18, 60, 255});
            label(x, y, 2.6f, word, kWhite);
        }
    }
    void hud() {
        const seesaw::Rally& m = *rally_;
        signs();
        for (int who = 0; who < 2; ++who) {
            const float x = who == kLeft ? -404.0f : 404.0f;
            const int align = who == kLeft ? -1 : 1;
            const std::string name = std::string(kSides[who]) + (local(who) ? (link_ || opponent_ == 0 ? " - YOU" : "") : link_ ? " - FRIEND" : " - COMPUTER");
            label(x, -212, 1.5f, name, local(who) ? kYellow : kWhite, align);
            if (m.kind() == Kind::Versus) label(x, -188, 2.4f, text("MISSES %d", m.misses(who)), kWhite, align);
            const Note& n = note_[who];
            const double age = chart_.seconds(tick_) - chart_.seconds(n.tick);
            if (age >= 0 && age < 0.7) {
                const char* word = n.judge == Judge::Perfect ? "PERFECT" : n.judge == Judge::Good ? (n.error < 0 ? "GOOD (EARLY)" : "GOOD (LATE)")
                                   : n.judge == Judge::Near ? (n.error < 0 ? "TOO EARLY" : "TOO LATE") : "MISS";
                const SDL_Color c = n.judge == Judge::Perfect ? kYellow : n.judge == Judge::Good ? kGreen : n.judge == Judge::Near ? kBlue : kRed;
                label(who == kLeft ? -200.0f : 200.0f, -150, 2.2f, word, c);
                if (m.kind() == Kind::Versus && n.judge != Judge::Miss)
                    label(who == kLeft ? -200.0f : 200.0f, -126, 1.3f, n.place == seesaw::kInner ? "INNER" : "OUTER", kWhite);
            }
        }
        if (m.kind() != Kind::Versus) label(0, -212, 2, text("TOGETHER %.0f%%", m.tally(0).judged() + m.tally(1).judged() ? m.accuracy() : 100.0), kWhite);
        else {
            box(-190, -220, 380, 42, {10, 24, 48, 120});
            label(0, -212, 1.2f, "A: land INNER, rival flies 1 beat", kWhite);
            label(0, -199, 1.2f, "B: land OUTER, rival flies 2 beats", kWhite);
            label(0, -186, 1, "or left / right: towards your own end is OUTER", kGrey);
        }
        if (tick_ < chart_.firstLaunch) label(0, -90, 3, "GET READY", kYellow);
        if (m.kind() == Kind::CoopEasy)
            for (int who = 0; who < 2; ++who)
                if (local(who)) lane(who);
        if (m.kind() == Kind::CoopEasy) {
            box(-240, -198, 480, 16, {10, 24, 48, 170});
            label(0, -190, 1, "O: you land outer, next flight 2 beats    I: inner, 1 beat", kWhite);
        }
    }
    void list(float top, float size) {
        const auto m = items();
        for (size_t i = 0; i < m.size(); ++i) {
            const bool on = static_cast<int>(i) == choice_;
            const std::string line = m[i].value.empty() ? m[i].name : m[i].name + ": < " + m[i].value + " >";
            label(0, top + i * size * 13, size, line, on ? kYellow : kWhite);
        }
    }
    void render() {
        const seesaw::Rally& shown = rally_ ? *rally_ : *idle_;
        stage_.draw(shown, rally_ ? tick_ : idleTick_);
        if (state_ == Menu) {
            box(-300, -218, 600, 436, {10, 24, 48, 215});
            label(0, -192, 3.6f, "SEE-SAW FOR TWO", kYellow);
            list(-145, 1.8f);
            label(0, 134, 1.2f, "Press on the beat of your own landing.", kGrey);
            const bool swapped = swap_ && opponent_ == 1;
            label(0, 152, 1, text("%s player: Z or Space = A, X = B.", swapped ? "Right" : "Left"), kGrey);
            label(0, 166, 1, text("%s player: comma = A, period = B, or the arrows.", swapped ? "Left" : "Right"), kGrey);
            label(0, 180, 1, "Gamepad: bottom = A, right or left button = B. Esc / Start: pause.", kGrey);
            label(0, 202, 1.2f, notice_, kRed);
        } else if (state_ == Lobby) {
            box(-300, -120, 600, 240, {10, 24, 48, 220});
            label(0, -80, 2.6f, link_->connected() ? "CONNECTED" : link_->host() ? "WAITING FOR THE OTHER PC..." : "LOOKING FOR THE HOST...", kYellow);
            if (link_->connected()) {
                label(0, -30, 1.8f, text("%s - you are %s", kModeNames[modeOf(link_->setup().mode)], kSides[link_->side()]), kWhite);
                label(0, 20, 1.6f, !link_->synced() ? "One moment..." : link_->ready() ? "Waiting for the other player." : "PRESS ENTER (OR A) WHEN YOU ARE READY", kWhite);
            }
            label(0, 90, 1.3f, "ESC: LEAVE", kGrey);
        } else {
            hud();
            if (state_ == Playing && paused_) {
                box(-240, -90, 480, 180, {10, 24, 48, 230});
                if (link_) {
                    label(0, -20, 2.2f, "LEAVE THE MATCH?", kYellow);
                    label(0, 30, 1.4f, "ENTER (A): leave      ESC (B): stay", kWhite);
                } else {
                    label(0, -60, 2.6f, "PAUSED", kYellow);
                    list(-10, 1.8f);
                }
            }
            if (state_ == Results) {
                const seesaw::Rally& m = *rally_;
                box(-320, -170, 640, 340, {10, 24, 48, 230});
                if (m.kind() == Kind::Versus)
                    label(0, -130, 3.4f, m.winner() < 0 ? "DRAW" : text("%s WINS", kSides[m.winner()]), kYellow);
                else label(0, -130, 3.4f, text("TOGETHER %.1f%%", m.accuracy()), kYellow);
                for (int who = 0; who < 2; ++who) {
                    const Tally& t = m.tally(who);
                    label(0, -74 + who * 26.0f, 1.5f, text("%-5s  %3d perfect %3d good %3d near %3d missed", kSides[who], t.perfect, t.good, t.nearly, t.missed), kWhite);
                }
                if (m.kind() == Kind::Versus) label(0, -10, 1.6f, text("Misses: %d - %d", m.misses(0), m.misses(1)), kWhite);
                if (link_) {
                    label(0, 80, 1.6f, link_->ready() ? "Waiting for the other player." : "ENTER (A): again        ESC (B): leave", kWhite);
                } else list(60, 1.8f);
            }
        }
    }

    // ---- one step of the loop
    void update(Uint64 now, double dt) {
        if (state_ == Menu || state_ == Lobby) {
            idleTick_ += dt * 96;   // the bouncing of the song's start, round and round
            if (idleTick_ > -144) idleTick_ -= 240;
            if (sound_.tickAt(now) > song_.endTick) sound_.start(song_.musicStart);
        } else if (state_ == Playing) {
            if (paused_ && !link_) return;
            tick_ = heard(now);
            const double t = judged(now);
            // The computer needs no delay correction: with it, its landings would be heard late.
            for (seesaw::Robot& robot : robots_) robot.update(*rally_, std::max(t, tick_));
            flush();
            rally_->update(t);
            flush();
            if (rally_->finished()) finish();
        } else {
            tick_ = heard(now);
            rally_->update(judged(now));
            flush();
        }
    }

    // Tests: a simulated person at this PC, whose presses go in as ordinary key events stamped with the exact moment.
    bool botChoice(Button& button, double& error) {
        ++botCount_;
        button = botCount_ % 3 ? Button::B : Button::A;
        error = 0;
        if (options_.nearEvery && botCount_ % options_.nearEvery == 0) error = 8;
        return !(options_.nobody || (options_.missEvery && botCount_ % options_.missEvery == 0));
    }
    void runBot(Uint64 now) {
        const seesaw::Flight* f = rally_->current();
        if (!f || f->last || !local(f->who) || f->due == bot_ || !robots_.empty() && (link_ || f->who != side_)) return;
        const double t = judged(now);
        if (t < f->due + 9) return;
        bot_ = f->due;
        Button button;
        double error;
        if (!botChoice(button, error)) return;
        const double at = chart_.seconds(f->due + error) + options_.shiftMs / 1000;
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.timestamp = now - static_cast<Uint64>((chart_.seconds(t) - at) * 1e9);
        e.key.scancode = owner(0) == f->who ? (button == Button::A ? SDL_SCANCODE_Z : SDL_SCANCODE_X)
                                            : button == Button::A ? SDL_SCANCODE_COMMA : SDL_SCANCODE_PERIOD;
        SDL_PushEvent(&e);
    }

    void pauseTest(Uint64 now) {
        SDL_Event esc{};
        esc.type = SDL_EVENT_KEY_DOWN;
        esc.key.scancode = SDL_SCANCODE_ESCAPE;
        if (!pausedAt_ && tick_ > 40 * 48) {
            std::printf("test: pause at beat %.3f, heard %.3f\n", tick_ / 48, heard(now) / 48);
            pausedAt_ = now;
            SDL_PushEvent(&esc);
        } else if (pausedAt_ && paused_ && now - pausedAt_ > 2000000000ull) {
            std::printf("test: resume, heard %.3f\n", heard(now) / 48);
            SDL_PushEvent(&esc);
            resumedAt_ = now;
        } else if (resumedAt_ && now - resumedAt_ > 1000000000ull) {
            std::printf("test: one second after, heard %.3f\n", heard(now) / 48);
            resumedAt_ = 0;
        }
    }

    // The shared loader also looks for Air Rally's speeding-up music and prints that there is none. See-Saw has no
    // use for it, so those lines are thrown away; real faults are thrown as errors and still get through.
    void loadSounds() {
        std::fflush(stdout);
        const int out = _dup(_fileno(stdout));
#ifdef _WIN32
        FILE* nowhere = std::fopen("NUL", "w");
#else
        FILE* nowhere = std::fopen("/dev/null", "w");
#endif
        if (out >= 0 && nowhere) _dup2(_fileno(nowhere), _fileno(stdout));
        const auto restore = [&] {
            std::fflush(stdout);
            if (out >= 0) _dup2(out, _fileno(stdout)), _close(out);
            if (nowhere) std::fclose(nowhere);
        };
        try {
            sound_.load(options_.data, song_);
        } catch (...) {
            restore();
            throw;
        }
        restore();
    }

    int run() {
        if (!options_.autoplay && !options_.quiet) loadSettings();
        if (options_.mode >= 0) mode_ = options_.mode;
        if (options_.opponent >= 0) opponent_ = options_.opponent;
        if (options_.side >= 0) side_ = options_.side;
        level_ = options_.level >= 0 ? options_.level : options_.autoplay || options_.lanCpu ? 4 : level_;
        loadSounds();
        if (!sound_.open(options_.mute)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "See-Saw", "No sound device was found. The game keeps time by its sound, so it needs one.", window_);
            return 1;
        }
        if (!options_.record.empty()) sound_.record(options_.record);
        std::printf("sound: %s, buffer %d frames, allowed-for delay %.1f ms\n", sound_.driver().c_str(), sound_.bufferFrames(), sound_.latencyMs());
        std::printf("drawing with %s\n", SDL_GetRendererName(r_));
        std::fflush(stdout);
        const SDL_DisplayMode* d = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
        const double hz = d && d->refresh_rate > 30 ? std::min(240.0f, d->refresh_rate) : 60;
        const Uint64 period = static_cast<Uint64>(1e9 / hz);
        toMenu();
        if (options_.lanHost || options_.lanJoin) { ownMode_ = mode_; openLink(options_.lanHost); }
        else if (options_.autoplay) begin();
        Uint64 next = SDL_GetTicksNS(), last = next, resultsAt = 0, started = next;
        int frames = 0, slow = 0;
        double worst = 0;
        while (!quit_) {
            const Uint64 now = SDL_GetTicksNS();
            if (options_.autoplay && state_ == Playing && !paused_) runBot(now);
            if (options_.pause && state_ == Playing) pauseTest(now);
            SDL_Event e;   // presses first, then the check for misses
            while (SDL_PollEvent(&e)) handle(e);
            if (link_) runLink(SDL_GetTicksNS());
            if (state_ == Playing && tick_ > options_.until * 48) { log("test: stopped early; " + summary()); quit_ = true; }
            if ((options_.lanCpu || options_.autoplay) && now - started > 180000000000ull) { std::printf("test: took too long\n"); return 3; }
            if (now < next) {
                SDL_DelayPrecise(std::min<Uint64>(next - now, 1000000));
                continue;
            }
            const double dt = (now - last) / 1e9;
            last = now;
            next = std::max(next + period, now);
            if (state_ == Playing) { ++frames; worst = std::max(worst, dt); if (dt > 1.6 / hz) ++slow; }
            update(SDL_GetTicksNS(), dt);
            render();
            SDL_RenderPresent(r_);
            if ((options_.autoplay || options_.lanCpu) && state_ == Results) {
                if (!resultsAt) {
                    resultsAt = now;
                    std::printf("result: %s\npictures %d, late %d, longest %.1f ms (screen %.0f Hz)\n", summary().c_str(), frames, slow, worst * 1000, hz);
                    std::fflush(stdout);
                }
                if (now - resultsAt > 3000000000ull) quit_ = true;
            }
        }
        link_.reset();   // tells the other PC
        sound_.close();
        for (SDL_Gamepad* g : pads_) SDL_CloseGamepad(g);
        return 0;
    }

    // Tests: chosen moments as PNG files, without a window or sound.
    int shots(SDL_Surface* target) {
        const auto picture = [&](const std::string& name) {
            render();
            SDL_RenderPresent(r_);
            const std::string file = options_.shots + "/" + name + ".png";
            if (!SDL_SavePNG(target, file.c_str())) std::printf("cannot write %s: %s\n", file.c_str(), SDL_GetError());
        };
        picture("menu");
        opponent_ = options_.opponent >= 0 ? options_.opponent : 1;
        if (options_.mode >= 0) mode_ = options_.mode;
        newRally(mode_);
        state_ = Playing;
        std::sort(options_.beats.begin(), options_.beats.end());
        size_t n = 0;
        double decided = -1e9, at = 1e18;
        Button button = Button::A;
        int who = 0;
        for (double t = chart_.firstLaunch - 200; n < options_.beats.size(); t += 0.5) {
            const seesaw::Flight* f = rally_->current();
            if (f && !f->last && f->due != decided) {
                decided = f->due;
                double error;
                who = f->who;
                at = botChoice(button, error) ? f->due + error : 1e18;
            }
            if (t >= at) { rally_->press(who, button, at); at = 1e18; }
            rally_->update(t);
            flush();
            tick_ = t;
            if (t / 48 >= options_.beats[n]) {
                picture(text("%s_beat_%06.2f", options_.mode == 2 ? "versus" : options_.mode == 1 ? "memory" : "easy", options_.beats[n]));
                ++n;
            }
        }
        state_ = Results;
        picture("results");
        std::printf("result: %s\n", summary().c_str());
        const auto& flights = rally_->flights();
        const size_t end = flights.size() > 2 && flights[flights.size() - 2].last ? 3 : 2;
        std::printf("test: %s came down last; last press by %s, %s; left ends at %s\n", end == 3 ? "right" : "left",
                    kSides[flights[flights.size() - end].who], rally_->landed()[flights.size() - end].judge == Judge::Miss ? "a miss" : "a hit",
                    rally_->landed().back().place == seesaw::kGround ? "the ground" : "the board");
        return 0;
    }

private:
    struct Note { Judge judge = Judge::Good; double error = 0, tick = -1e9; int place = 0; };
    struct News { int count = 0, refused = 0; double sum = 0, worst = 0; };

    SDL_Window* window_;
    SDL_Renderer* r_;
    Options options_;
    const seesaw::Chart chart_;
    seesaw::Stage stage_;
    std::unique_ptr<seesaw::Rally> rally_, idle_;
    Song song_;
    Sound sound_;
    std::vector<seesaw::Robot> robots_;
    std::unique_ptr<Link> link_;
    std::vector<SDL_Gamepad*> pads_;
    State state_ = Menu;
    int mode_ = 0, opponent_ = 0, side_ = 1, level_ = 1, offsetMs_ = 0, choice_ = 4, me_ = 0, ownMode_ = -1;
    bool swap_ = false, paused_ = false, quit_ = false, linedUp_ = false;
    int stick_[2][2] = {};
    std::string notice_;
    Note note_[2];
    News news_;
    size_t seen_ = 0;
    double tick_ = -1e9, idleTick_ = -384, bot_ = -1e9;
    int botCount_ = 0;
    Uint64 pausedAt_ = 0, resumedAt_ = 0;
};
}  // namespace

int main(int argc, char** argv) {
    SDL_SetMainReady();
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto value = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        const auto number = [&] { return std::atoi(value().c_str()); };
        if (a == "--data") o.data = value();
        else if (a == "--mute") o.mute = true;
        else if (a == "--test-autoplay") o.autoplay = true;
        else if (a == "--test-nobody") o.nobody = true;
        else if (a == "--test-pause") o.pause = true;   // presses Esc at beat 40 and again two seconds later
        else if (a == "--test-mode") { const std::string v = value(); o.mode = v == "versus" ? 2 : v == "memory" ? 1 : 0; }
        else if (a == "--test-two") o.opponent = 1;
        else if (a == "--test-cpu") o.opponent = 0;
        else if (a == "--test-side") o.side = number() != 0;
        else if (a == "--test-cpu-level") o.level = std::clamp(number(), 0, 4);
        else if (a == "--test-miss") o.missEvery = number();
        else if (a == "--test-near") o.nearEvery = number();
        else if (a == "--test-shift-ms") o.shiftMs = std::atof(value().c_str());
        else if (a == "--test-until") o.until = std::atof(value().c_str());
        else if (a == "--test-record") o.record = value();
        else if (a == "--test-sounds") o.sounds = true;
        else if (a == "--test-no-log") o.quiet = true;
        else if (a == "--test-shots") o.shots = value();
        else if (a == "--test-beats") {
            std::stringstream s(value());
            for (std::string x; std::getline(s, x, ',');) o.beats.push_back(std::atof(x.c_str()));
        } else if (a == "--lan-host") o.lanHost = true;
        else if (a == "--lan-join") o.lanJoin = true;
        else if (a == "--lan-cpu") o.lanCpu = true;   // the computer plays this PC's side
        else if (a == "--net-peer") o.peers.push_back(value());
        else if (a == "--net-delay") o.netDelay = number();
        else if (a == "--test-ports") { o.port = static_cast<uint16_t>(number()); o.peerPort = static_cast<uint16_t>(number()); }   // ours, theirs: two copies on one PC
        else { std::printf("unknown option %s\n", a.c_str()); return 2; }
    }
    if (o.data.empty()) o.data = App::beside("../import_seesaw");
    int result = 1;
    SDL_Window* window = nullptr;
    try {
        if (!o.shots.empty()) {
            SDL_Surface* target = SDL_CreateSurface(1248, 684, SDL_PIXELFORMAT_RGBA32);
            SDL_Renderer* r = SDL_CreateSoftwareRenderer(target);
            {
                o.quiet = true;
                App app(nullptr, r, o);
                result = app.shots(target);
            }
            SDL_DestroyRenderer(r);
            SDL_DestroySurface(target);
        } else {
            // The computer players of a test must not be disturbed by a gamepad that somebody is using.
            if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | (o.autoplay || o.lanCpu ? 0 : SDL_INIT_GAMEPAD))) throw std::runtime_error(SDL_GetError());
            SDL_Renderer* r = nullptr;
            if (!SDL_CreateWindowAndRenderer("See-Saw for two", 1248, 684, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &window, &r))
                throw std::runtime_error(SDL_GetError());
            {
                App app(window, r, o);
                result = app.run();
            }
            SDL_DestroyRenderer(r);
            SDL_DestroyWindow(window);
        }
    } catch (const std::exception& e) {
        const std::string message = std::string(e.what()) + "\n\nHas See-Saw been imported? python tools\\import_seesaw.py \"path to your disc image\"";
        std::printf("%s\n", message.c_str());
        if (o.shots.empty() && !o.autoplay) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "See-Saw for two", message.c_str(), window);
    }
    SDL_Quit();
    return result;
}
