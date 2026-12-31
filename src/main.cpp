// SPDX-License-Identifier: GPL-3.0-or-later
// Window, menu, controls and the main loop.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "game.h"
#include "net.h"
#include "scene.h"
#ifdef FOR_FRIENDS
#include "setup.h"
#endif
#include "sound.h"
#include "talk.h"

namespace {
constexpr double kStart = -280;           // ticks: a moment before the engines are heard
constexpr double kNetStart = -400;        // earlier, so two PCs can line up their songs in the silence
const char* const kNames[2] = {"BAXTER", "FORTHINGTON"};
const SDL_Color kWhite{255, 255, 255, 255}, kYellow{255, 224, 70, 255}, kBlue{90, 180, 255, 255}, kRed{255, 90, 80, 255},
    kGreen{120, 240, 130, 255}, kGrey{190, 200, 210, 255};

struct Options {
    std::string data, disc, shots, mode, snap, record;
    std::vector<double> times;
    bool autoplay = false, mute = false;
    bool easy = false, stalls = false, sounds = false, rising = false, solo = false, metronome = false, punishing = false;
    int side = 1;
    double shiftMs = 0, until = 1e9;
    int dropP1 = -1, dropP2 = -1, restarts = -1, hide = 3, cpuMisses = 12, limit = 0, level = 1, early = 0;
    bool lanHost = false, lanJoin = false, lanCpu = false, lanAny = false;
    std::vector<std::string> peers;
    int netDelay = 0;
    uint16_t port = Link::kPort, peerPort = Link::kPort;
    Internet::Test internet;
    bool quietLog = false, testCpu = false;
    int token = 0;
    bool tour = false, previous = false, tone = false, hold = false;
    int voice = -1;
    bool noLan = false, onlineHost = false;
    std::string onlineJoin, back;   // codes
    double minutes = 0;
};

struct BotPress { double tick; int who; Button button; };

std::vector<BotPress> botPresses(const Song& song, Mode mode, double shift, int dropP1, int dropP2, bool endless) {
    std::vector<BotPress> out;
    if (mode == Mode::Versus) {
        int who = 1, i = 0;
        for (double t = song.exchanges[0].hit; t <= (endless ? 50000 : song.endTick - 96); ++i, who = 1 - who) {
            const Button b = i % 5 == 3 ? Button::B : Button::A;
            out.push_back({t + shift, who, b});
            t += b == Button::B ? 96 : 48;
        }
        return out;
    }
    for (size_t i = 0; i < song.exchanges.size(); ++i) {
        const Exchange& e = song.exchanges[i];
        if (static_cast<int>(i) != dropP2) out.push_back({e.hit + shift, 1, i % 2 ? Button::A : Button::B});
        if (static_cast<int>(i) != dropP1 && static_cast<int>(i) != dropP2) out.push_back({e.answer + shift, 0, Button::A});
    }
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.tick < b.tick; });
    return out;
}

// Both PCs must have the same song.
uint32_t fingerprint(const Song& song) {
    uint32_t h = 2166136261u;
    const auto add = [&](double v) {
        const long long x = std::llround(v * 1000);
        for (int i = 0; i < 8; ++i) h = (h ^ static_cast<uint8_t>(x >> (8 * i))) * 16777619u;
    };
    add(song.secondsPerTick * 1000); add(song.endTick);
    for (const Exchange& e : song.exchanges) { add(e.hit); add(e.answer); add(e.shot == Shot::Slow); }
    for (const Rule& r : song.rules) for (double w : r.window) add(w);
    return h;
}

const char* judgeText(Judge j, double error) {
    switch (j) {
    case Judge::Perfect: return "PERFECT";
    case Judge::Good: return error < 0 ? "GOOD (EARLY)" : "GOOD (LATE)";
    case Judge::Near: return error < 0 ? "TOO EARLY" : "TOO LATE";
    default: return "MISS";
    }
}
SDL_Color judgeColour(Judge j) {
    return j == Judge::Perfect ? kYellow : j == Judge::Good ? kGreen : j == Judge::Near ? kBlue : kRed;
}

std::string text(const char* format, auto... args) {
    char b[500];
    std::snprintf(b, sizeof b, format, args...);
    return b;
}

class Game {
public:
    Game(SDL_Window* window, SDL_Renderer* renderer, const Options& o)
        : window_(window), r_(renderer), options_(o), chart_(Json::load(o.data + "/chart.json")),
          sceneData_(Json::load(o.data + "/scene.json")), song_(Song::load(chart_, sceneData_)),
          scene_(renderer, o.data, sceneData_, song_) {}

    // ---- drawing helpers; positions in the picture's own units, 0,0 in the middle
    static size_t letters(const std::string& s) { return std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; }); }
    // Only what the font can show; also for what comes from the other PC.
    static std::string cleanText(const std::string& s, size_t most) {
        std::string out;
        const char* p = s.c_str();
        size_t left = s.size();
        while (left && most) {
            const Uint32 c = SDL_StepUTF8(&p, &left);
            if (!c) break;
            if (c < 32 || (c > 126 && c < 161 && c != 160)) continue;
            --most;
            if (c == 0x2018 || c == 0x2019) out += '\'';
            else if (c == 0x201C || c == 0x201D) out += '"';
            else if (c == 0x2013 || c == 0x2014) out += '-';
            else if (c == 160) out += ' ';
            else if (c < 127) out += static_cast<char>(c);
            else if (c >= 192 && c < 256) out += "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy"[c - 192];   // SDL's font does not draw these
            else if (c >= 190 && c < 192) out += '?';
            else if (c < 256) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
            else out += '?';
        }
        return out;
    }
    void label(float x, float y, float size, const std::string& s, SDL_Color c, int align = 0, bool shadow = true) {
        const SDL_FRect v = scene_.view();
        const float k = scene_.viewScale() * size, w = 8 * k * letters(s);
        const float px = v.x + v.w / 2 + x * scene_.viewScale() - (align == 0 ? w / 2 : align > 0 ? w : 0);
        const float py = v.y + v.h / 2 + y * scene_.viewScale() - 4 * k;
        SDL_SetRenderScale(r_, k, k);
        for (int pass = shadow ? 0 : 1; pass < 2; ++pass) {
            const float off = pass ? 0.0f : 0.7f;
            if (pass) SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
            else SDL_SetRenderDrawColor(r_, 0, 0, 0, static_cast<Uint8>(c.a * 3 / 4));
            SDL_RenderDebugText(r_, px / k + off, py / k + off, s.c_str());
        }
        SDL_SetRenderScale(r_, 1, 1);
    }
    void panel(float x, float y, float w, float h, Uint8 alpha) {
        const SDL_FRect v = scene_.view();
        const float k = scene_.viewScale();
        const SDL_FRect box{v.x + v.w / 2 + x * k, v.y + v.h / 2 + y * k, w * k, h * k};
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r_, 10, 24, 48, alpha);
        SDL_RenderFillRect(r_, &box);
    }
    void disc(float x, float y, float rx, float ry, SDL_Color c) {
        const SDL_FRect v = scene_.view();
        const float k = scene_.viewScale();
        SDL_Vertex p[34]{};
        int index[96];
        const SDL_FColor f{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
        for (int i = 0; i < 33; ++i) {
            const float a = i * 6.2831853f / 32;
            const float in = i == 32 ? 0.0f : 1.0f;
            p[i].position = {v.x + v.w / 2 + (x + in * rx * std::cos(a)) * k, v.y + v.h / 2 + (y + in * ry * std::sin(a)) * k};
            p[i].color = f;
        }
        for (int i = 0; i < 32; ++i) { index[i * 3] = 32; index[i * 3 + 1] = i; index[i * 3 + 2] = (i + 1) % 32; }
        SDL_RenderGeometry(r_, nullptr, p, 33, index, 96);
    }

    // ---- a match
    // Everything that is chosen before a match on this PC.
    struct Play {
        Mode mode = Mode::CoopTraining;
        bool cpu = false;            // the other side is played by the computer
        int me = -1;                 // the only person's side (0 = Baxter, left; 1 = Forthington, right), or -1 for two people
        int missLimit = 0;           // above 0: a challenge
        bool rising = false, easyCourse = false, punishing = false;
    };
    void beginTest(bool withSound) {
        const std::string& m = options_.mode;
        Play p;
        p.mode = m == "training" ? Mode::CoopTraining : m == "memory" ? Mode::CoopMemory : m == "versus" || m == "cpu" ? Mode::Versus : Mode::CoopEasy;
        p.cpu = m == "cpu" || options_.solo;
        p.me = p.cpu ? options_.side : -1;
        p.missLimit = options_.limit;
        p.rising = options_.rising;
        p.punishing = options_.punishing;
        p.easyCourse = options_.easy;
        begin(p, withSound);
    }
    struct Burst { double tick = -1e9, ahead = 0; Shot shot = Shot::Fast; bool cancelled = false; };   // ahead: ticks it still had to go
    void begin(const Play& p, bool withSound = true) {
        play_ = p;
        mode_ = p.mode;
        me_ = p.me;
        cpu_.clear();
        const bool test = options_.autoplay || !options_.shots.empty();
        const unsigned seed = options_.shots.empty() ? static_cast<unsigned>(SDL_GetTicksNS() / 1000) : 7u;
        if (p.cpu) {
            const double ahead = p.rising ? 9 : 6;
            cpu_.emplace_back(1 - me_, seed, 0.0, ahead);
            cpu_.back().setLevel(static_cast<Level>(options_.autoplay || !options_.shots.empty() ? options_.level : level_));
            if (test) cpu_.emplace_back(me_, seed + 1, 0.0, ahead);   // a stand-in for the person
        }
        match_ = std::make_unique<Match>(song_, mode_, test ? 1 : static_cast<int>(SDL_GetTicksNS() / 1000 % 2), p.missLimit, p.rising);
        match_->setPunishing(p.punishing);
        scene_.reset(mode_, seed, p.easyCourse);
        note_[0] = note_[1] = {};
        bursts_[0] = bursts_[1] = {};
        bot_ = botPresses(song_, mode_, options_.shiftMs / 1000 / song_.secondsPerTick, options_.dropP1, options_.dropP2, p.missLimit > 0);
        if (p.cpu) bot_.clear();
        nextBot_ = 0;
        shownRally_ = 0;
        rallyTick_ = -1e9;
        tick_ = kStart;
        nextTick_ = song_.musicStart;
        if (withSound) sound_.start(kStart, p.missLimit > 0, p.rising);
        writing_ = false;
        voiceSent_ = voiceGot_ = 0;
        state_ = Playing;
    }
    // ---- playing with another PC
    // Over the internet: straight to the other PC, whose address is in the code.
    void openOnline(bool host, const Link::Setup& setup, const std::optional<Code>& code = {}) {
        openLink(host, setup);
        online_ = true;
        if (!host && testCpu_) rejoin_ = code;   // TEST-CPU
        link_->pretendDelay(0);
        logNet(host ? "online: hosting" : "online: joining with a code");
        if (host && !token_) {   // the same from then on, so that a friend can use the code again
            token_ = static_cast<uint8_t>(1 + SDL_rand_bits() % 127);
            save();
        }
        link_->setToken(host ? token_ : code->token);
        if (options_.noLan) link_->onlyTargets();
        if (code) link_->addTarget(code->place);
        if (internet_) { internet_->stop(); closing_.push_back(std::move(internet_)); }
        std::erase_if(closing_, [](auto& i) { return i->done(); });
        internet_ = std::make_unique<Internet>(options_.port, host, options_.internet);
        asked_ = false;
        lobbyChoice_ = 0;
        lobbyNotice_.clear();
        code_.clear();
        typed_.clear();
        typedNotice_.clear();
        if (host && window_) SDL_StartTextInput(window_);
    }
    // Our own code, as soon as we know where we can be reached. The router's answer counts most, if it is on the internet itself.
    void findCode(Uint64 now) {
        if (link_->connected()) return;
        if (!options_.back.empty() && typed_.empty() && !code_.empty())   // tests: the code sent back, once this file is there
            if (FILE* f = std::fopen(options_.back.c_str(), "r")) {
                char b[40] = "";
                if (std::fgets(b, sizeof b, f)) typeCode(b);
                std::fclose(f);
            }
        const auto servers = internet_->servers();
        if (!asked_ && !servers.empty()) { asked_ = true; link_->askServers(servers); }
        if (!code_.empty() || (link_->host() && internet_->router() == Internet::Router::Busy)) return;
        const auto seen = link_->outside();
        const Place door = internet_->outside();
        const bool open = internet_->router() == Internet::Router::Open && (seen ? seen->ip == door.ip : !privateAddress(door.ip));
        if (!open && !seen) return;
        if (link_->host() && !seen && now - roleSince_ < 3000000000ull) return;
        routerOpen_ = open;
        code_ = encodeCode({open ? door : *seen, link_->host() ? token_ : static_cast<uint8_t>(0)});
        if (options_.autoplay || options_.lanCpu || options_.quietLog) { std::printf("code: %s (router %s)\n", code_.c_str(), open ? "open" : "closed"); std::fflush(stdout); }
    }
    // A code was typed or pasted: the host's, on the page for it, or the one a guest sent back, while hosting.
    bool typing() const { return (state_ == Menu && page_ == EnterCode) || (state_ == Lobby && online_ && link_ && link_->host() && !link_->connected()); }
    void typeCode(const std::string& more) {
        const size_t before = typed_.size();
        typed_ = tidyCode(typed_ + more);
        typedNotice_.clear();
        if (typed_.size() == 12 && before < 12) useTyped();
    }
    void useTyped() {
        const auto code = decodeCode(typed_);
        if (!code) { typedNotice_ = typed_.size() < 12 ? "A CODE HAS 12 LETTERS AND DIGITS." : "THAT IS NOT A RIGHT CODE. CHECK EVERY LETTER."; return; }
        if (state_ == Menu) {
            const std::string kept = encodeCode(*code);
            if (kept != lastCode_) {
                lastCode_ = kept;
                saveCode();
            }
            return openOnline(false, {}, code);
        }
        link_->addTarget(code->place);
        typedNotice_ = "THANK YOU. TRYING TO REACH THEM...";
    }
    void pasteCode() {
        char* c = SDL_GetClipboardText();
        typed_.clear();
        typeCode(c ? std::string(c).substr(0, 200) : "");
        if (typed_.empty()) typedNotice_ = "THERE IS NO CODE TO PASTE. COPY IT FIRST.";
        SDL_free(c);
    }
    void copyCode() {
        if (code_.empty()) return;
        SDL_SetClipboardText(code_.c_str());
        copiedAt_ = SDL_GetTicksNS();
    }
    // TEST-CPU: "COMPUTER PLAYS HERE" in the LAN and online menus is for testing alone with two PCs. To take it out,
    // remove every line marked so, and testCpu_ from here.
    bool computerHere() const { return options_.lanCpu || (testCpu_ && link_); }
    // What happened to the connection, next to the program. Never any addresses.
    void logNet(const std::string& what) const {
        if (options_.quietLog) return;
        std::error_code e;
        const std::string path = settingsPath().substr(0, settingsPath().size() - 12) + "network-log.txt";
        const bool big = std::filesystem::file_size(path, e) > 200000 && !e;
        if (FILE* f = std::fopen(path.c_str(), big ? "w" : "a")) {
            SDL_Time now = 0;
            SDL_DateTime d{};
            SDL_GetCurrentTime(&now);
            SDL_TimeToDateTime(now, &d, true);
            std::fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d  %s\n", d.year, d.month, d.day, d.hour, d.minute, d.second, what.c_str());
            std::fclose(f);
        }
    }
    const char* modeName() const {
        return mode_ == Mode::Versus ? (match_ && match_->missLimit() ? "challenge" : "competitive") : mode_ == Mode::CoopTraining ? "co-op training" : mode_ == Mode::CoopEasy ? "co-op easy" : "co-op memory";
    }
    std::string netText() const {
        const char* mode = modeName();
        return text("%s, hide delay %s; %d shots arrived, on average %.0f and at most %.0f ms after the hit; round trip %.0f ms, longest silence %.0f ms, songs apart %.1f to %.1f ms; voice pieces sent %d, received %d, hidden gaps %d",
                    mode, hideText().c_str(), net_.count, net_.count ? net_.sum / net_.count : 0.0, net_.worst, link_->roundTripMs(), link_->longestSilenceMs(), net_.low, net_.high, voiceSent_, voiceGot_, const_cast<Talk&>(talk_).hidden());
    }
    void openLink(bool host, const Link::Setup& setup = {}) {
        rejoin_.reset();
        chat_.clear();
        echo_.clear();
        voiceSent_ = voiceGot_ = 0;
        draft_.clear();
        writing_ = false;
        unread_ = 0;
        online_ = false;
        if (state_ == Playing) sound_.stop();
        hostSetup_ = setup;
        net_ = {};
        me_ = -1;
        cpu_.clear();
        const bool arriving = state_ != Lobby;
        state_ = Lobby;
        notice_.clear();
        link_.reset();   // gives the port back first
        link_ = std::make_unique<Link>(host, setup, fingerprint(song_), options_.peers, SDL_GetTicksNS(), options_.port, options_.peerPort, [] { return static_cast<uint64_t>(SDL_GetTicksNS()); });
        link_->pretendDelay(netDelay_);
        roleSince_ = SDL_GetTicksNS();
        if (arriving) idle();
    }
    void closeLink(const std::string& why) {
        if (state_ == Playing && options_.lanCpu) reportNet();
        if (state_ != Lobby) sound_.stop();   // from the lobby the menu music carries on
        link_.reset();
        me_ = -1;
        cpu_.clear();
        state_ = Menu;
        page_ = online_ ? Online : Lan;
        online_ = false;
        if (internet_) { internet_->stop(); closing_.push_back(std::move(internet_)); }   // closes the router's port again
        if (window_) SDL_StopTextInput(window_);
        notice_ = why;
        idle();
        reopenAt_ = SDL_GetTicksNS() + 300000000;
    }
    void beginRound(const Link::Round& round) {
        mode_ = round.setup.mode;
        me_ = link_->side();
        match_ = std::make_unique<Match>(song_, mode_, round.firstServer, round.setup.missLimit, round.setup.rising);
        match_->setPunishing(round.setup.punishing);
        match_->setRemote(1 - me_);
        match_->setHide(hide_);
        const unsigned seed = static_cast<unsigned>(SDL_GetTicksNS() / 1000);
        scene_.reset(mode_, seed, round.setup.easy);
        note_[0] = note_[1] = {};
        bursts_[0] = bursts_[1] = {};
        bot_.clear();
        nextBot_ = 0;
        cpu_.clear();
        if (computerHere()) cpu_.emplace_back(me_, seed, options_.cpuMisses / 100.0, 0.0);
        if (testCpu_ && !options_.lanCpu) cpu_.back().setLevel(static_cast<Level>(level_));   // TEST-CPU
        logNet(text("match %u starts, %s: this PC has player %d%s, round trip %.0f ms", round.number, modeName(), me_ + 1, computerHere() ? ", played by the computer" : "", link_->roundTripMs()));
        net_ = {};
        shownRally_ = 0;
        rallyTick_ = -1e9;
        tick_ = kNetStart;
        nextTick_ = song_.musicStart;
        sound_.startAt(kNetStart, round.startAt, round.setup.missLimit > 0, match_->tempo().rising);
        writing_ = false;
        voiceSent_ = voiceGot_ = 0;
        state_ = Playing;
    }
    void leaveIfEnded() {
        if (!link_->ended()) return;
        logNet(text("ended %s at beat %.1f: %s; ", state_ == Playing ? "in a match" : "outside a match", tick_ / 48, link_->error().c_str()) + netText());
        if (options_.lanCpu) std::printf("left at beat %.1f: %s\n", tick_ / 48, link_->error().c_str());
        closeLink(std::string(link_->error()));
    }
    void runLink(Uint64 now) {
        if (state_ == Playing) link_->setTick(sound_.tickAt(now));
        if (lastRun_ && state_ == Playing) net_.stall = std::max(net_.stall, (now - lastRun_) / 1e6);
        lastRun_ = now;
        link_->update(now);
        if (online_) findCode(now);
        if (online_ && link_->connected()) {
            readTexts();
            if (window_ && !writing_ && SDL_TextInputActive(window_)) SDL_StopTextInput(window_);
            if (state_ != Playing) link_->setSetup(onlineSetup());
            if (state_ == Playing && link_->peerLeftRound() && !link_->ended()) {
                logNet(text("the other player went back to the lobby at beat %.1f: ", tick_ / 48) + netText());
                toLobby("The other player went back to the lobby.");
            }
            if (link_->takeChanged() && state_ != Playing) {
                if (state_ == Results) toLobby("");
                lobbyNotice_.clear();
            }
        }
        if (computerHere() && state_ != Playing && link_->synced() && now > readyAt_) link_->setReady();
        if (link_->host() && state_ != Playing && link_->synced() && link_->ready() && link_->peerReady())
            link_->startRound(now + 1000000000, options_.lanCpu ? 1 : static_cast<int>(now / 1000 % 2));
        if (auto round = link_->takeRound()) beginRound(*round);
        const auto outcomes = link_->takeOutcomes();
        const auto theirs = link_->takePeerTick();
        if (state_ != Playing && state_ != Results) return leaveIfEnded();
        const double tick = sound_.tickAt(now), ms = song_.secondsPerTick * 1000 / match_->tempo().speed(tick);
        for (const Outcome& o : outcomes) {
            if (options_.sounds) std::printf("[HIDE DELAY: %s] beat %.2f: news, %s %s, due on beat %.2f\n", hideText().c_str(), tick / 48, o.button == Button::A ? "A" : "B", o.judge == Judge::Miss ? "MISS" : "hit", o.due / 48);
            if (!match_->apply(o)) ++net_.refused;
            if (o.judge == Judge::Perfect || o.judge == Judge::Good) {
                const double late = (tick - o.tick) * ms;
                net_.sum += late;
                net_.worst = net_.count++ ? std::max(net_.worst, late) : late;
            }
            flush();
        }
        if (link_->ended() || state_ != Playing) return leaveIfEnded();   // after the last news has been counted
        if (!net_.lined && tick > -290) {   // nothing sounds yet: put our song exactly where the shared clock says
            const Tempo& t = match_->tempo();
            const double behind = t.seconds(kNetStart) + static_cast<double>(static_cast<Sint64>(now - link_->startAt())) / 1e9 - t.seconds(tick);
            sound_.nudge(behind);
            net_.nudged = behind * 1000;
            net_.lined = true;
        } else if (theirs && theirs->tick > 0) {
            const double apart = (sound_.tickAt(theirs->at) - theirs->tick) * ms;
            net_.low = std::min(net_.low, apart);
            net_.high = std::max(net_.high, apart);
        }
        // A computer partner may only act on the beat itself, as a person would.
        for (Cpu& c : cpu_) c.update(*match_, tick);
        flush();
    }
    void reportNet() const {
        report();
        std::printf("network: %d shots arrived, on average %.1f ms and at most %.1f ms after they were hit; round trip %.2f ms; pretend delay %d ms\n",
                    net_.count, net_.count ? net_.sum / net_.count : 0.0, net_.worst, link_ ? link_->roundTripMs() : 0.0, link_ ? link_->delayMs() : 0);
        std::printf("songs apart: %.2f to %.2f ms; lined up by %.2f ms; out of step %d; sound clock jumps %d; longest stall %.0f ms, longest silence %.0f ms\n",
                    net_.low, net_.high, net_.nudged, net_.refused, sound_.underruns(), net_.stall, link_ ? link_->longestSilenceMs() : 0.0);
        std::fflush(stdout);
    }

    double offsetTicks(double tick) const { return offsetMs_ / 1000.0 / song_.secondsPerTick * match_->tempo().speed(tick); }

    void flush() {
        for (const Outcome& o : match_->takeOutcomes())
            if (link_) link_->send(o, SDL_GetTicksNS());
        for (const SoundRequest& s : match_->takeSounds()) {
            sound_.play(s);
            if (options_.sounds) std::printf("beat %.2f: sound %d for beat %.2f\n", sound_.tickAt(SDL_GetTicksNS()) / 48, s.sound, s.tick / 48);
        }
        for (const Event& e : match_->takeEvents()) {
            if (e.type == Event::Judged) {
                note_[e.who] = {e.judge, e.error, std::max(tick_, e.tick)};
                if (mode_ == Mode::CoopTraining && (e.judge == Judge::Near || e.judge == Judge::Miss)) burstDots(e);
            }
            if (options_.early && (e.type == Event::Early || (e.type == Event::Judged && e.judge == Judge::Miss))) std::printf("%s player %d at beat %.3f, frame %.3f, due %.3f\n", e.type == Event::Early ? "EARLY" : "MISS", e.who + 1, e.tick / 48, tick_ / 48, match_->due(e.who) / 48);
            if (e.type == Event::Early) note_[e.who] = {Judge::Miss, 0, std::max(tick_, e.tick), true};
            scene_.event(e);
        }
    }
    void press(int who, Button b, double tick) {
        if (state_ != Playing) return;
        if (me_ >= 0) who = me_;   // one person at this PC: every control is theirs
        if (who < 0) return;
        if (computerHere()) return;
        match_->press(who, b, tick - offsetTicks(tick));
        flush();
    }
    // One tick a beat, a higher one on the first beat of the bar.
    void metronome() {
        if (!metronome_) return;
        for (; nextTick_ <= tick_ + 24 * match_->tempo().speed(tick_) && !match_->finished(); nextTick_ += 48) {
            if (!match_->missLimit() && nextTick_ > song_.endTick) return;
            if (nextTick_ < tick_ - 12) continue;
            const long long beat = std::llround(nextTick_ / 48);
            sound_.play({(beat % 4 + 4) % 4 == 0 ? Sound::kTickHigh : Sound::kTickLow, nextTick_, 1});
            ++ticks_;
        }
    }
    void step(double tick, double seconds) {
        tick_ = std::max(tick_, tick);
        metronome();
        if (options_.early)   // tests: every so many shuttles, somebody at this PC presses too early
            for (int who = 0; who < 2; ++who)
                if (match_->expected(who) && !match_->serving(who) && match_->due(who) != earlyDue_[who] && tick_ >= match_->due(who) - 20) {
                    earlyDue_[who] = match_->due(who);
                    if (++earlyCount_ % options_.early == 0) match_->press(who, Button::A, tick_);
                }
        if (!link_) for (Cpu& c : cpu_) c.update(*match_, tick_);
        match_->grace = 3 + std::max(0.0, offsetTicks(tick_));
        match_->update(tick_);
        flush();
        scene_.update(tick_, seconds * match_->speed(), *match_);   // the scenery and the players keep to the song's speed
        if (match_->finished() && state_ == Playing) {
            state_ = Results;
            endSpeed_ = match_->speed();
            if (tick_ < song_.endTick || match_->missLimit()) sound_.fadeMusic(1.5);
            if (link_) {
                reportNet();
                logNet("match finished: " + netText());
                readyAt_ = SDL_GetTicksNS() + 4000000000ull;
            }
        }
    }

    // Training: a missed dot breaks up. When player 2 misses, so does the return player 1 was about to make.
    void burstDots(const Event& e) {
        for (const Exchange& x : song_.exchanges) {
            if ((e.who ? x.hit : x.answer) != e.due) continue;
            bursts_[e.who] = {tick_, e.due - tick_, x.shot, false};
            if (e.who == 1) bursts_[0] = {tick_, x.answer - tick_, x.shot, true};
        }
    }
    void drawBurst(const Burst& b, float x, float y) {
        const float t = static_cast<float>((tick_ - b.tick) * song_.secondsPerTick / 0.32);   // 0 to 1 while it flies apart
        if (t < 0 || t >= 1) return;
        const SDL_Color c = b.shot == Shot::Fast ? kYellow : kBlue;
        if (t < 0.14f) {   // a flash where the dot was
            const float f = 1 - t / 0.14f;
            disc(x, y, 10 + 12 * (1 - f), 10 + 12 * (1 - f), {255, 255, 255, static_cast<Uint8>(255 * f)});
        }
        for (int i = 0; i < 22; ++i) {
            const auto vary = [&](int k) { return static_cast<float>((i * k + 5) % 11) / 10; };   // uneven, but the same every time
            const float a = (i + 0.7f * vary(7)) * 6.2831853f / 22, reach = 22 + 30 * vary(3), size = (1.2f + 1.4f * vary(5)) * (1 - 0.6f * t);
            const SDL_Color spark = i % 3 ? c : kWhite;
            for (int tail = 3; tail >= 0; --tail) {   // each spark draws a short streak behind it
                const float u = std::max(0.0f, t - 0.035f * tail), out = 8 + reach * (1 - (1 - u) * (1 - u) * (1 - u));
                const float k = 1 - 0.22f * tail;
                disc(x + out * std::cos(a), y + 0.8f * out * std::sin(a) + 7 * u * u, size * k, size * k,
                     {spark.r, spark.g, spark.b, static_cast<Uint8>(255 * k * std::min(1.0f, (1 - t) * 2.5f))});
            }
        }
    }

    // What a player must hit next: a dot reaches the ring on the beat. Either button will do.
    void cueLane(int who) {   // co-op: Easy shows player 2's, Training both
        const float x0 = who ? 150.0f : -372.0f, y0 = 192, perTick = 1.25f;
        panel(x0 - 34, y0 - 42, 290, 66, 170);
        const bool training = mode_ == Mode::CoopTraining;
        const Burst& burst = bursts_[who];
        const bool told = training && (tick_ - burst.tick) * song_.secondsPerTick < 1.2;
        if (told) label(x0 + 111, y0 - 33, 1.2f, burst.cancelled ? "PLAYER 2 MISSED" : "MISSED!", kWhite);
        else label(x0 + 111, y0 - 33, 1.0f, laneOwner(who) + (training ? ": PRESS A OR B" : ": NEXT SHOTS"), !training ? kWhite : who ? kBlue : kRed);
        const float beat = static_cast<float>(1 - std::fmod(tick_ + 4800, 48.0) / 48);
        disc(x0, y0, 21 + 2 * beat, 21 + 2 * beat, {255, 255, 255, 230});
        disc(x0, y0, 18, 18, {10, 24, 48, 255});
        for (size_t i = song_.exchanges.size(), first = who ? match_->nextForPlayer2() : match_->nextForPlayer1(); i-- > first;) {
            const Exchange& e = song_.exchanges[i];
            const float x = x0 + static_cast<float>((who ? e.hit : e.answer) - tick_) * perTick;
            if (x > x0 + 236 || x < x0 - 16) continue;
            const bool fast = e.shot == Shot::Fast;
            disc(x, y0, 16, 16, {0, 0, 0, 255});
            disc(x, y0, 14, 14, fast ? kYellow : kBlue);
        }
        if (training) drawBurst(burst, x0 + static_cast<float>(burst.ahead) * perTick, y0);
    }

    std::string laneOwner(int who) const { return me_ < 0 ? text("PLAYER %d", who + 1) : who == me_ ? "YOU" : link_ ? "PARTNER" : "CPU"; }
    const char* name(int who) const { return me_ < 0 ? (who ? "P2" : "P1") : who == me_ ? "YOUR" : link_ ? "RIVAL" : "CPU"; }

    void hud() {
        for (int i = 0; i < 2; ++i) {
            const float x = i ? 300.0f : -300.0f;
            const double age = (tick_ - note_[i].tick) * song_.secondsPerTick;
            if (age >= 0 && age < 0.6) {
                SDL_Color c = note_[i].early ? kRed : judgeColour(note_[i].judge);
                c.a = static_cast<Uint8>(255 * std::min(1.0, (0.6 - age) * 5));
                label(x, -140 - 10 * static_cast<float>(age), 1.8f, note_[i].early ? "TOO EARLY!" : judgeText(note_[i].judge, note_[i].error), c);
            }
            if (mode_ == Mode::Versus) {
                label(i ? 405.0f : -405.0f, -205, 1.8f, match_->missLimit() ? text("%s MISSES: %d / %d", name(i), match_->misses(i), match_->missLimit()) : text("%s MISSES: %d", name(i), match_->misses(i)), match_->misses(i) ? kRed : kWhite, i ? 1 : -1);
            }
        }
        if (state_ == Playing) {
            // Easy: only Forthington's shots, on every screen. Against or with the computer: your own.
            for (int who = 0; who < 2; ++who)
                if (mode_ == Mode::CoopTraining || (mode_ == Mode::CoopEasy && who == (me_ < 0 || link_ ? 1 : me_))) cueLane(who);
        }
        if (link_ && online_) voiceSigns(-405, 405, 221);
        if (link_ && net_.count && state_ == Playing)
            label(0, 221, 1.0f, text("SHOTS ARRIVE AFTER %.0f ms", net_.sum / net_.count), kGrey);
        if (match_->tempo().rising) {
            const double since = (tick_ - Tempo::kFrom) / Tempo::kEvery;   // lights up for a beat when it changes
            const bool changed = since >= 0 && since < 10 && std::fmod(since, 1.0) < 1.5 / 16;
            label(0, -205, changed ? 2.4f : 1.8f, text("SPEED %.0f%%", match_->speed() * 100), changed ? kYellow : kWhite);
        }
        if (match_->missLimit() && state_ == Playing) {
            const int rally = match_->rally();
            if (rally != shownRally_) { shownRally_ = rally; rallyTick_ = tick_; }
            const float pop = static_cast<float>(std::clamp(1 - (tick_ - rallyTick_) / 12, 0.0, 1.0));   // a little bigger for a moment
            box(0, 158, rally > 99 ? 270.0f : 200.0f, 52, {10, 24, 48, 170});
            label(0, 175, 2.4f + 0.5f * pop, text("RALLY %d", rally), rally ? kYellow : kWhite);
            label(0, 198, 1.3f, text("TOTAL HITS %d", match_->totalHits()), kWhite);
        }
        if (mode_ == Mode::Versus && match_->server() >= 0 && state_ == Playing) {
            const double left = (match_->serveDue() - tick_) / 48;
            label(0, -175, 2, me_ < 0 ? (match_->server() ? "PLAYER 2 SERVES" : "PLAYER 1 SERVES") : match_->server() == me_ ? "YOU SERVE" : link_ ? "RIVAL SERVES" : "CPU SERVES", kWhite);
            if (left > 0 && left <= 3) label(0, -140, 5, text("%d", 4 - static_cast<int>(std::ceil(left))), kYellow);
        }
    }

    void results() {
        panel(-230, -140, 460, 260, 215);
        if (mode_ == Mode::Versus) {
            const int w = match_->winner();
            label(0, -95, 4, w < 0 ? "DRAW!" : me_ < 0 ? (w ? "PLAYER 2 WINS!" : "PLAYER 1 WINS!") : w == me_ ? "YOU WIN!" : link_ ? "RIVAL WINS!" : "CPU WINS!", kYellow);
            label(0, -30, 1.4f, me_ < 0 ? text("Misses: player 1 %d, player 2 %d", match_->misses(0), match_->misses(1))
                                        : text("Misses: %s %d, you %d", link_ ? "rival" : "CPU", match_->misses(1 - me_), match_->misses(me_)), kWhite);
            if (match_->missLimit()) label(0, 0, 1.2f, match_->tempo().rising ? text("CHALLENGE: out after %d, at speed %.0f%%", match_->missLimit(), endSpeed_ * 100) : text("CHALLENGE: out after %d", match_->missLimit()), kGrey);
            if (match_->missLimit()) label(0, 19, 1.4f, text("BEST RALLY %d     TOTAL HITS %d", match_->bestRally(), match_->totalHits()), kYellow);
        } else {
            label(0, -118, 1.5f, mode_ == Mode::CoopTraining ? "CO-OP: TRAINING" : mode_ == Mode::CoopEasy ? "CO-OP: EASY" : "CO-OP: MEMORY", kGrey);
            label(0, -80, 6, text("%.1f%%", match_->accuracy()), kYellow);
            for (int i = 0; i < 2; ++i) {
                const Tally& t = match_->tally(i);
                label(0, -30 + 38.0f * i, 1.6f, text("%s: %s  %.1f%%", kNames[i], laneOwner(i).c_str(), t.percent()), kWhite);
                label(0, -14 + 38.0f * i, 1.1f, text("perfect %d  good %d  near %d  missed %d%s", t.perfect, t.good, t.nearly, t.missed,
                      t.voided ? text("  (no shuttle: %d)", t.voided).c_str() : ""), kGrey);
            }
        }
        if (link_) label(0, 58, 1.1f, text("Their shots came %.0f ms after the hit (at most %.0f)", net_.count ? net_.sum / net_.count : 0.0, net_.worst), kGrey);
        if (link_ && mode_ == Mode::Versus) label(0, 38, 1.1f, "HIDE DELAY: " + hideText() + (online_ ? "" : "  (UP / DOWN)"), kGrey);
        if (link_ && link_->delayMs()) label(0, 78, 1.1f, text("PRETEND DELAY: %d ms EACH WAY  (in SETTINGS)", link_->delayMs()), kYellow);
        if (unread_) label(0, 78, 1.2f, unread_ == 1 ? "NEW MESSAGE IN THE LOBBY" : text("%d NEW MESSAGES IN THE LOBBY", unread_), kYellow);
        label(0, 98, 1.2f, link_ && link_->ready() ? (online_ ? "WAITING FOR THE OTHER PLAYER    ESC: LOBBY" : "WAITING FOR THE OTHER PLAYER    ESC: LEAVE") : online_ ? "ENTER: PLAY AGAIN    ESC: LOBBY" : "ENTER: PLAY AGAIN    ESC: MENU", kWhite);
    }

    // ---- menus
    enum Page { Main, Single, Couch, Lan, Online, Settings, EnterCode, kPages };
    // value: a setting, changed with left and right (act gets -1 or 1; Enter counts as right). Otherwise Enter does it (act gets 0).
    struct Item { std::string label, value, help; std::function<void(int)> act; };
    enum Control { Auto, KeysLeft, KeysRight, Pad1, Pad2, Pad3, Pad4, kControls };

    void openPage(Page p) {
        page_ = p;
        if (p == EnterCode) choice_[p] = 0;
        notice_.clear();
        typedNotice_.clear();
        typed_.clear();
        if (window_) p == EnterCode ? SDL_StartTextInput(window_) : SDL_StopTextInput(window_);
    }
    bool easy() const { return easyCourse_ || options_.easy; }
    void playHere(Mode mode, bool challenge) {
        Play p;
        p.mode = mode;
        p.cpu = page_ == Single;
        p.me = p.cpu ? side_ : -1;
        p.missLimit = challenge ? limit_ : 0;
        p.rising = rising_;
        p.punishing = punishing_;
        p.easyCourse = easy();
        begin(p);
    }
    void addModes(std::vector<Item>& v) {
        const bool lan = page_ == Lan, solo = page_ == Single;
        const std::string pre = lan ? "HOST: " : "", post = solo ? ": YOU VS CPU" : "";
        const auto add = [&](const std::string& label, const char* help, Mode mode, bool challenge) {
            v.push_back({pre + label, "", help, [this, lan, mode, challenge](int) {
                const Link::Setup setup{mode, easy(), challenge ? limit_ : 0, rising_, side_, punishing_};
                if (lan) openLink(true, setup);
                else playHere(mode, challenge);
            }});
        };
        add("CO-OP TRAINING", "Play the song together. Both players' next shots are shown: hit with A or B.", Mode::CoopTraining, false);
        add("CO-OP EASY", solo ? "Only your own next shots are shown: yellow is fast, blue is slow." : "Only Forthington's next shots are shown: yellow is fast, blue is slow.", Mode::CoopEasy, false);
        add("CO-OP MEMORY", "Nothing is shown. Listen, and hit on the beat with A or B.", Mode::CoopMemory, false);
        add("COMPETITIVE" + post, "A = FAST gives your rival 1 beat, B = SLOW gives 2. Fewest misses in one song wins.", Mode::Versus, false);
        add("CHALLENGE" + post, "Competitive without an end: whoever reaches the number of misses below first is out.", Mode::Versus, true);
    }
    void addOptions(std::vector<Item>& v) {
        v.push_back({"METRONOME", metronome_ ? "ON" : "OFF", "Ticks on every beat, in any mode.", [this](int) { metronome_ = !metronome_; save(); }});
        v.push_back({"PUNISHING MODE", punishing_ ? "ON" : "OFF", "One press per shuttle, no second chances.", [this](int) { punishing_ = !punishing_; save(); }});
        v.push_back({"SPEED", rising_ ? "50% TO 150%" : "NORMAL", "50% TO 150%: any mode starts at half speed and gets 10% faster every 16 beats.", [this](int) { rising_ = !rising_; save(); }});
        v.push_back({"COURSE", easyCourse_ ? "EASY" : "NORMAL", "EASY keeps the view clear: no cloud banks or snow in front of the planes later in the song.", [this](int) { easyCourse_ = !easyCourse_; save(); }});
        v.push_back({"CHALLENGE ENDS AFTER", text("%d %s", limit_, limit_ == 1 ? "MISS" : "MISSES"), "How often a player may miss before a challenge is over, from 1 to 15.",
                     [this](int d) { limit_ = std::clamp(limit_ + d, 1, 15); save(); }});
    }
    void addSide(std::vector<Item>& v) {
        v.push_back({"PLAY AS", side_ ? "FORTHINGTON" : "BAXTER", side_ ? "The cat on the right, who hits first in co-op." : "The dog on the left, who returns the shots in co-op.",
                     [this](int) { side_ = 1 - side_; save(); }});
    }
    void addTestCpu(std::vector<Item>& v) {   // TEST-CPU
        static const char* names[] = {"EASY", "MEDIUM", "HARD", "MASTER", "NEVER MISSES"};
        v.push_back({"TEST: COMPUTER PLAYS HERE", testCpu_ ? names[level_] : "OFF", "For testing alone. Set this on the other PC, then join from there: the computer plays that side.",
                     [this](int d) {
                         const int n = ((testCpu_ ? level_ + 1 : 0) + d + 6) % 6;
                         testCpu_ = n > 0;
                         if (n) { level_ = n - 1; save(); }
                     }});
    }
    std::vector<Item> menuItems() {
        std::vector<Item> v;
        const auto go = [this](Page p) { return [this, p](int) { openPage(p); }; };
        switch (page_) {
        case Main:
            v = {{"SINGLE PLAYER", "", "Play with or against the computer.", go(Single)},
                 {"COUCH PLAY", "", "Two players at this PC.", go(Couch)},
                 {"LAN PLAY", "", "With another PC on your network.", go(Lan)},
                 {"ONLINE PLAY", "", "With a friend over the internet, using a code.", go(Online)},
                 {"SETTINGS", "", "Screen, sound delay and network.", go(Settings)},
                 {"QUIT", "", "", [this](int) { quit_ = true; }}};
            return v;
        case Single:
            addModes(v);
            addSide(v);
            {
                static const char* names[] = {"EASY", "MEDIUM", "HARD", "MASTER", "NEVER MISSES"};
                static const char* helps[] = {"If you lose you need practice.", "A small challenge.", "Difficult to beat.",
                                              "Almost impossible to beat.",
                                              "The computer hits every shot. In Competitive, a draw is the best you can get."};
                v.push_back({"CPU SKILL", names[level_], helps[level_], [this](int d) { level_ = (level_ + d + 5) % 5; save(); }});
            }
            addOptions(v);
            break;
        case Couch:
            addModes(v);
            for (int who = 0; who < 2; ++who)
                v.push_back({who ? "PLAYER 2 (FORTHINGTON)" : "PLAYER 1 (BAXTER)", controlText(who), "What this player plays with. AUTO shares out the keys and gamepads there are.",
                             [this, who](int d) { changeControl(who, d); }});
            addOptions(v);
            break;
        case Lan:
            v.push_back({"JOIN A GAME", "", "Finds the game that is waiting on your network. The host has chosen the mode and the options.", [this](int) { openLink(false); }});
            addModes(v);
            addSide(v);
            addOptions(v);
            break;
        case Online:
            v.push_back({"HOST A GAME", "", "You get a code to send to a friend. You choose the mode together, once they are there.", [this](int) { openOnline(true, onlineSetup()); }});
            v.push_back({"JOIN WITH A CODE", "", "Your friend hosts and sends you a code.", go(EnterCode)});
            break;
        case EnterCode:
            if (!lastCode_.empty()) v.push_back({"USE PREVIOUS CODE (" + lastCode_ + ")", "", "", [this](int) { typed_.clear(); typeCode(lastCode_); }});
            v.push_back({"CONNECT", "", "", [this](int) { useTyped(); }});
            v.push_back({"PASTE THE CODE", "", "", [this](int) { pasteCode(); }});
            v.push_back({"BACK", "", "", go(Online)});
            return v;
        case Settings:
            v = {{"FULL SCREEN", (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) ? "ON" : "OFF", "Also with F11.", [this](int) { fullscreen(); }},
                 {"DELAY CORRECTION", text("%d ms", offsetMs_), "If you hear or see things late (TV, Bluetooth), raise this until hits feel right.",
                  [this](int d) { offsetMs_ = std::clamp(offsetMs_ + 5 * d, -100, 300); save(); }},
                 {"LAN: HIDE DELAY", hideText(), "Competitive. 1 never guesses. 2 plays your rival's swing on the beat, 3 also their racket.", [this](int d) { changeHide(d); }},
                 {"LAN: PRETEND DELAY", text("%d ms", netDelay_), "For testing on a LAN: holds up everything between the PCs. Online Play does not use it.",
                  [this](int d) { netDelay_ = std::clamp(netDelay_ + 10 * d, 0, 300); }}};
#ifndef FOR_FRIENDS
            addTestCpu(v);   // TEST-CPU
#endif
            break;
        default: break;
        }
        v.push_back({"BACK", "", "", go(Main)});
        return v;
    }
    void box(float x, float y, float w, float h, SDL_Color c) {   // x, y: the middle of its top edge
        const SDL_FRect v = scene_.view();
        const float k = scene_.viewScale();
        const SDL_FRect at{v.x + v.w / 2 + (x - w / 2) * k, v.y + v.h / 2 + y * k, w * k, h * k};
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
        SDL_RenderFillRect(r_, &at);
    }
    void menu() {
        const auto items = menuItems();
        choice_[page_] = std::clamp(choice_[page_], 0, static_cast<int>(items.size()) - 1);
        const int chosen = choice_[page_];
        const SDL_Color bar{255, 224, 70, 235}, dark{10, 24, 48, 255};
        if (page_ == Main) {
            label(0, -165, 5, "AIR RALLY FOR TWO", kYellow);
            for (size_t i = 0; i < items.size(); ++i) {
                const bool on = static_cast<int>(i) == chosen, big = i < 4;
                const float y = big ? -90.0f + 42 * i : 88.0f + 28 * (i - 4), h = big ? 36.0f : 23.0f, w = big ? 340.0f : 200.0f;
                box(0, y - h / 2, w, h, on ? bar : SDL_Color{10, 24, 48, 190});
                label(0, y, big ? 2.4f : 1.5f, items[i].label, on ? dark : kWhite, 0, !on);
            }
            box(0, 190, 832, 38, {10, 24, 48, 190});
        } else {
            static const char* titles[kPages] = {"", "SINGLE PLAYER", "COUCH PLAY", "LAN PLAY", "ONLINE PLAY", "SETTINGS", "JOIN WITH A CODE"};
            box(0, -228, 832, 456, {10, 24, 48, 185});
            label(0, -192, 4, titles[page_], kYellow);
            if (page_ == EnterCode) {
                label(0, -130, 1.5f, "Type the 12 letters and digits your friend sent you.", kWhite);
                codeBox(-70);
                label(0, -25, 1.3f, typedNotice_, kRed);
            }
            float y = page_ == EnterCode ? 20.0f : page_ == Settings ? -110.0f : -154.0f;
            bool options = false;
            for (size_t i = 0; i < items.size(); ++i) {
                const Item& item = items[i];
                const bool on = static_cast<int>(i) == chosen, setting = !item.value.empty(), last = i + 1 == items.size();
                if ((setting && !options && i) || last) y += 9;   // a gap before the options, and before BACK
                options = options || setting;
                const float h = setting ? 18.5f : last ? 21.0f : 23.0f;
                if (on) box(0, y - h / 2, last ? 200.0f : 640.0f, h, bar);
                if (setting) {
                    label(-305, y, 1.4f, item.label, on ? dark : kWhite, -1, !on);
                    label(150, y, 1.4f, on ? "< " + item.value + " >" : item.value, on ? dark : kYellow, 0, !on);
                } else {
                    label(0, y, last ? 1.5f : 1.9f, item.label, on ? dark : kWhite, 0, !on);
                }
                y += h + 1;
            }
        }
        if (page_ == EnterCode) { label(0, 193, 1.0f, "ENTER: select     CTRL+V: paste     ESC: back", kGrey); return; }
        const std::string& help = items[chosen].help;
        label(0, page_ == Main ? 201.0f : 172.0f, 1.1f, notice_.empty() ? help : notice_, notice_.empty() ? kWhite : kRed);
        if (page_ == Main) label(0, 218, 1.0f, "ARROWS or gamepad: choose     ENTER or A: select", kGrey);
        else {
            label(0, 193, 1.0f, page_ == Couch ? "A / B on the keys: Z / X or , / .     On a gamepad: bottom / right or left"
                                              : "A = Z, Space or ,     B = X or .     On a gamepad: A = bottom, B = right or left", kGrey);
            label(0, 212, 1.0f, "ENTER: select     LEFT / RIGHT: change     ESC: back     In a match, ESC or Start: menu", kGrey);
        }
    }

    // ---- who plays with what, at one PC
    // The owner of a set of keys (0: Z X, 1: , .) or of a gamepad, or -1. A choice counts first; AUTO gets what is left.
    int ownerOfKeys(int set) const {
        for (int who = 0; who < 2; ++who) if (control_[who] == (set ? KeysRight : KeysLeft)) return who;
        return control_[set] == Auto ? set : control_[1 - set] == Auto ? 1 - set : -1;
    }
    int ownerOfPad(size_t index) const {
        const auto taken = [&](size_t pad) { return control_[0] == static_cast<int>(Pad1 + pad) ? 0 : control_[1] == static_cast<int>(Pad1 + pad) ? 1 : -1; };
        if (taken(index) >= 0) return taken(index);
        size_t free = 0;
        for (size_t i = 0; i < index; ++i) free += taken(i) < 0;
        for (int who = 0; who < 2; ++who) if (control_[who] == Auto && free-- == 0) return who;
        return -1;
    }
    std::string controlText(int who) const {
        const int c = control_[who];
        if (c == KeysLeft) return "KEYS Z, X";
        if (c == KeysRight) return "KEYS COMMA, PERIOD";
        if (c >= Pad1) return text("GAMEPAD %d%s", c - Pad1 + 1, c - Pad1 < static_cast<int>(pads_.size()) ? "" : " (NOT THERE)");
        std::string s;
        const auto add = [&](const std::string& x) { s += (s.empty() ? "" : " OR ") + x; };
        if (ownerOfKeys(0) == who) add("Z, X");
        if (ownerOfKeys(1) == who) add("COMMA, PERIOD");
        for (size_t i = 0; i < pads_.size(); ++i) if (ownerOfPad(i) == who) add(text("PAD %d", static_cast<int>(i) + 1));
        return "AUTO: " + s;
    }
    void changeControl(int who, int d) {
        const int n = Pad1 + std::clamp(static_cast<int>(pads_.size()), 2, 4);
        do control_[who] = (control_[who] + d + n) % n;
        while (control_[who] != Auto && control_[who] == control_[1 - who]);
        save();
    }
    void codeBox(float y) {   // what has been typed so far
        std::string shown;
        for (int i = 0; i < 12; ++i) {
            if (i == 4 || i == 8) shown += '-';
            shown += i < static_cast<int>(typed_.size()) ? typed_[i] : '.';
        }
        box(0, y - 20, 420, 40, {10, 24, 48, 235});
        label(0, y, 3, shown, typed_.empty() ? kGrey : kYellow);
    }
    // Over the internet, until the other player is there.
    void onlineLobby() {
        panel(-390, -200, 780, 400, 225);
        const Uint64 now = SDL_GetTicksNS();
        const double waited = (now - roleSince_) / 1e9;
        const std::string copy = now - copiedAt_ < 1500000000ull && copiedAt_ ? "COPIED!" : "CTRL+C or gamepad X: COPY THE CODE";
        if (link_->host()) {
            label(0, -170, 2.6f, code_.empty() ? "ASKING YOUR ROUTER..." : "YOUR CODE", kYellow);
            if (code_.empty()) {
                label(0, -100, 1.3f, waited > 9 ? "No answer from the internet. Is this PC online?" : "This takes a few seconds.", waited > 9 ? kRed : kWhite);
            } else {
                box(0, -145, 500, 54, {10, 24, 48, 255});
                label(0, -118, 4, code_, kWhite);
                label(0, -76, 1.2f, copy, kGrey);
                label(0, -48, 1.3f, "Send it to your friend. They choose ONLINE PLAY, then JOIN WITH A CODE.", kWhite);
                label(0, -26, 1.2f, routerOpen_ ? "Your router lets them in, until you leave. Waiting for them..." : "Your router did not open the way, so they may have to send a code back.", routerOpen_ ? kGreen : kYellow);
                if (link_->strictRouter() && !routerOpen_) label(0, -8, 1.1f, "This router makes direct play difficult. If it fails, let your friend host.", kRed);
                label(0, 26, 1.3f, "Did they get a code too? Type it, or paste it (CTRL+V, gamepad Y):", kWhite);
                codeBox(62);
                label(0, 98, 1.2f, typedNotice_, typed_.size() == 12 && typedNotice_.starts_with("THANK") ? kGreen : kRed);
            }
        } else {
            label(0, -170, 2.6f, waited > 5 ? "NOT THROUGH YET..." : "CONNECTING...", kYellow);
            if (waited > 5 && !code_.empty()) {
                label(0, -110, 1.3f, "Send this code back to the host, who types it in on their screen.", kWhite);
                box(0, -80, 500, 54, {10, 24, 48, 255});
                label(0, -53, 4, code_, kWhite);
                label(0, -8, 1.2f, copy, kGrey);
                label(0, 30, 1.2f, "Stay on this screen: it connects by itself. Is your friend hosting right now?", kWhite);
                if (link_->strictRouter()) label(0, 60, 1.1f, "This router makes direct play difficult. If it fails, host the game yourself.", kRed);
            } else if (waited > 9) {
                label(0, -60, 1.3f, "No answer from the internet. Is this PC online?", kRed);
            }
        }
        label(0, 135, 1.1f, "A code contains your internet address in disguise. Only give it to people you know.", kGrey);
        label(0, 175, 1.2f, "ESC: LEAVE", kGrey);
    }
    // ---- the online lobby: the host chooses the match there, the guest sees every choice at once
    static constexpr int kOnlineModes = 5;
    Link::Setup onlineSetup() const {
        static const Mode modes[] = {Mode::Versus, Mode::Versus, Mode::CoopTraining, Mode::CoopEasy, Mode::CoopMemory};
        return {modes[onlineMode_], easy(), onlineMode_ == 1 ? limit_ : 0, rising_, side_, punishing_};
    }
    std::vector<Item> lobbyItems() {
        static const char* names[] = {"COMPETITIVE", "CHALLENGE", "CO-OP TRAINING", "CO-OP EASY", "CO-OP MEMORY"};
        static const char* helps[] = {"A = FAST gives your rival 1 beat, B = SLOW gives 2. Fewest misses in one song wins.",
                                      "Competitive without an end: whoever reaches the number of misses below first is out.",
                                      "Play the song together. Both players' next shots are shown: hit with A or B.",
                                      "Only Forthington's next shots are shown: yellow is fast, blue is slow.",
                                      "Nothing is shown. Listen, and hit on the beat with A or B."};
        std::vector<Item> v, own;
        const Link::Setup& g = link_->setup();
        const std::string ready = link_->ready() ? "WAITING FOR THE OTHER PLAYER..." : link_->peerReady() ? "START! (THE OTHER PLAYER IS READY)" : "READY!";
        v.push_back({ready, "", "The match starts when both players are ready.", [this](int) { if (computerHere()) return; if (link_->host()) link_->setSetup(onlineSetup()); link_->setReady(); }});   // ready for what is on the screen now
        if (link_->host()) {
            v.push_back({"MODE", names[onlineMode_], helps[onlineMode_], [this](int d) { onlineMode_ = (onlineMode_ + d + kOnlineModes) % kOnlineModes; save(); }});
            addSide(v);
            addOptions(own);
            v.insert(v.end(), own.begin() + 1, own.end() - (onlineMode_ == 1 ? 0 : 1));   // the metronome is each player's own; the number of misses is only for the challenge
        } else {
            const int mode = g.mode == Mode::Versus ? (g.missLimit ? 1 : 0) : g.mode == Mode::CoopTraining ? 2 : g.mode == Mode::CoopEasy ? 3 : 4;
            addOptions(own);
            v.push_back({"MODE", names[mode], "", nullptr});
            v.push_back({"PLAY AS", link_->side() ? "FORTHINGTON" : "BAXTER", "", nullptr});
            v.push_back({"PUNISHING MODE", g.punishing ? "ON" : "OFF", "", nullptr});
            v.push_back({"SPEED", g.rising ? "50% TO 150%" : "NORMAL", "", nullptr});
            v.push_back({"COURSE", g.easy ? "EASY" : "NORMAL", "", nullptr});
            if (g.missLimit) v.push_back({"CHALLENGE ENDS AFTER", text("%d %s", g.missLimit, g.missLimit == 1 ? "MISS" : "MISSES"), "", nullptr});
        }
        v.push_back(own.front());
        v.push_back({"HIDE DELAY", hideText(), "Competitive. 1 never guesses. 2 plays your rival's swing on the beat, 3 also their racket.", [this](int d) { changeHide(d); }});
        addVoice(v);
        v.push_back({"WRITE A MESSAGE", "", "Or press T. Enter sends it, Esc goes back to the options.", [this](int) { openWriting(); }});
        v.push_back({"LEAVE", "", "Ends the connection.", [this](int) { back(); }});
        lobbyChoice_ = std::clamp(lobbyChoice_, 0, static_cast<int>(v.size()) - 1);
        while (!v[lobbyChoice_].act) lobbyChoice_ = (lobbyChoice_ + 1) % static_cast<int>(v.size());
        return v;
    }
    bool inOnlineLobby() const { return state_ == Lobby && online_ && link_ && link_->synced(); }
    // ---- voice: while connected online. Off until this player turns it on.
    void voice() {
        const Uint64 now = SDL_GetTicksNS();
        if (!link_ || !link_->synced() || link_->ended() || !(online_ || options_.tone)) {
            if (talk_.speakerOpen()) talk_.close();
            micFailed_ = false;
            return;
        }
        if (!talk_.speakerOpen() && now > speakerTry_) {   // in the lobby, long before a match
            speakerTry_ = now + 5000000000ull;
            talk_.openSpeaker();
        }
        const bool match = state_ == Playing, lobbyOn = voiceMode_ != 0 || (state_ == Results && matchVoice_);
        const bool want = (!computerHere() || pretendDevices()) && (match ? matchVoice_ : lobbyOn);
        if (!want) {
            if (talk_.micOpen()) talk_.closeMic();
            micFailed_ = false;
        } else if (!talk_.micOpen() && !micFailed_) {
            micFailed_ = realMicForbidden() || !talk_.openMic();
        }
        const bool held = heldToTalk();
        const Talk::Send how = micMuted_ ? Talk::Send::No : match || voiceMode_ == 2 || (state_ == Results && matchVoice_) ? Talk::Send::Speaking : held ? Talk::Send::Always : Talk::Send::No;
        for (const VoiceFrame& f : talk_.listen(how)) { link_->sendVoice(f); ++voiceSent_; }
        if (options_.tone && match && now >= nextTone_) {   // tests: as much to send as somebody who never stops talking
            nextTone_ = std::max(nextTone_ + 20000000, now);
            VoiceSamples x;
            for (int i = 0; i < kVoiceSamples; ++i) x[i] = static_cast<Sint16>(SDL_rand(8000) - 4000);
            link_->sendVoice(toneMaker_.encode(x));
            ++voiceSent_;
        }
        talk_.setVolume(options_.mute && !pretendDevices() ? 0.0f : volume_ / 100.0f);
        for (const VoiceFrame& f : link_->takeVoice()) {
            ++voiceGot_;
            theirVoiceAt_ = now;
            if (testCpu_) { echo_.push_back({now + 1000000000, f}); continue; }   // TEST-CPU: the computer repeats what it hears
            if (!friendMuted_ && (!match || matchVoice_ || options_.tone)) talk_.hear(f);
        }
        while (!echo_.empty() && echo_.front().first <= now) {   // TEST-CPU
            VoiceFrame f = echo_.front().second;
            echo_.pop_front();
            link_->sendVoice(f);
        }
    }
    static bool pretendDevices() { const char* d = SDL_GetCurrentAudioDriver(); return d && std::string(d) == "disk"; }
    bool realMicForbidden() const { return options_.quietLog && !pretendDevices(); }   // tests never listen in the room
    bool heldToTalk() const {
        if (writing_ || voiceMode_ != 1 || state_ == Playing) return false;
        if (options_.hold) return true;
        if (SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_V]) return true;
        return std::any_of(pads_.begin(), pads_.end(), [](SDL_Gamepad* g) { return SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER); });
    }
    void voiceSigns(float left, float right, float y) {
        const Uint64 now = SDL_GetTicksNS();
        const bool talking = theirVoiceAt_ && now < theirVoiceAt_ + 250000000;
        const bool match = state_ == Playing;
        if (match ? matchVoice_ : voiceMode_ != 0 || (state_ == Results && matchVoice_)) {
            if (micFailed_) label(left, y, 1.0f, "NO MICROPHONE FOUND", kRed, -1);
            else if (micMuted_) label(left, y, 1.0f, "MIC: MUTED (F2)", kGrey, -1);
            else if (talk_.sending()) label(left, y, 1.0f, "MIC: SENDING", kGreen, -1);
            else label(left, y, 1.0f, !match && voiceMode_ == 1 ? "MIC: HOLD V" : "MIC: ON (F2)", kYellow, -1);
        }
        if (friendMuted_) label(right, y, 1.0f, "FRIEND: MUTED (F3)", kGrey, 1);
        else if (talking && (!match || matchVoice_)) label(right, y, 1.0f, "FRIEND: TALKING", kGreen, 1);
    }
    void addVoice(std::vector<Item>& v) {
        static const char* names[] = {"OFF", "HOLD V TO TALK", "OPEN MICROPHONE"};
        const std::string name = talk_.micName();
        const std::string mic = micFailed_ ? "No microphone was found. Windows' sound settings choose which one is used." : name.empty() ? "Your friend hears you only after you turn this on." : cleanText("Uses " + name, 90);
        v.push_back({"MY VOICE", names[voiceMode_], mic, [this](int d) { voiceMode_ = (voiceMode_ + d + 3) % 3; micFailed_ = false; save(); }});
        v.push_back({"VOICE IN MATCHES", matchVoice_ ? "ON" : "OFF", "ON: you hear each other during a match too, if your friend also turns it on.", [this](int) { matchVoice_ = !matchVoice_; micFailed_ = false; save(); }});
        v.push_back({"FRIEND'S VOICE", friendMuted_ ? "MUTED" : text("%d%%", volume_), "Left and right: how loud. F3, or Back on a gamepad, mutes your friend at any time.", [this](int d) {
                         if (friendMuted_) { friendMuted_ = false; return; }
                         volume_ = std::clamp(volume_ + 10 * d, 0, 200);
                         save();
                     }});
    }
    bool voiceKeys(SDL_Scancode k) {
        if (!link_ || !online_ || !link_->synced()) return false;
        if (k == SDL_SCANCODE_F2) micMuted_ = !micMuted_;
        else if (k == SDL_SCANCODE_F3) friendMuted_ = !friendMuted_;
        else return false;
        return true;
    }
    static constexpr size_t kLongestDraft = 120;   // letters
    void openWriting() {
        writing_ = true;
        writingSince_ = SDL_GetTicksNS();
        if (window_) SDL_StartTextInput(window_);
    }
    void closeWriting() {
        writing_ = false;
        if (window_) SDL_StopTextInput(window_);
    }
    void addDraft(const std::string& more) { draft_ = cleanText(draft_ + more, kLongestDraft); }
    void sayText(const std::string& s) {
        link_->say(s);
        chat_.push_back({true, s});
    }
    void sendDraft() {
        const size_t first = draft_.find_first_not_of(' ');
        if (first == std::string::npos) return closeWriting();
        sayText(draft_.substr(first));
        draft_.clear();
    }
    void readTexts() {
        for (const std::string& s : link_->takeTexts()) {
            chat_.push_back({false, cleanText(s, kLongestDraft)});
            if (state_ != Lobby) ++unread_;
            if (testCpu_) sayText(cleanText("The computer read: " + s, kLongestDraft));   // TEST-CPU
        }
        if (chat_.size() > 100) chat_.erase(chat_.begin(), chat_.end() - 100);
    }
    // The newest lines that fit, the newest at the bottom.
    void chatBox() {
        constexpr size_t kWide = 42;
        constexpr int kLines = 17;
        box(212, -118, 392, 270, {10, 24, 48, 235});
        label(24, -105, 1.3f, "CHAT", kYellow, -1);
        label(400, -105, 1.0f, writing_ ? "ENTER: send   ESC: done" : "T: write", kGrey, 1);
        struct Line { std::string text; SDL_Color color; };
        std::vector<Line> lines;
        for (const Said& m : chat_) {
            std::string rest = (m.mine ? "YOU: " : "FRIEND: ") + m.text;
            while (!rest.empty()) {
                size_t end = 0, space = 0;   // bytes
                for (size_t n = 0; end < rest.size() && n < kWide; ++n) {
                    if (rest[end] == ' ') space = end;
                    do ++end; while (end < rest.size() && (rest[end] & 0xC0) == 0x80);
                }
                if (end < rest.size() && rest[end] != ' ' && space > 8) end = space;
                lines.push_back({rest.substr(0, end), m.mine ? kBlue : kWhite});
                rest.erase(0, end);
                if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
            }
        }
        const int from = std::max(0, static_cast<int>(lines.size()) - kLines);
        for (int i = from; i < static_cast<int>(lines.size()); ++i) label(24, -86 + 12.5f * (i - from), 1.1f, lines[i].text, lines[i].color, -1);
        if (lines.empty()) label(212, 10, 1.1f, "No messages yet.", kGrey);
        box(212, 128, 384, 20, writing_ ? SDL_Color{40, 70, 110, 255} : SDL_Color{20, 38, 66, 255});
        std::string shown = draft_;
        while (letters(shown) > kWide - 1) do shown.erase(0, 1); while (!shown.empty() && (shown[0] & 0xC0) == 0x80);
        if (writing_ && SDL_GetTicksNS() / 400000000 % 2) shown += '_';
        label(24, 138, 1.1f, shown.empty() && !writing_ ? "Press T to write" : shown, writing_ ? kWhite : kGrey, -1);
    }
    void toLobby(const std::string& why) {   // from a match or its result, still connected
        sound_.stop();
        cpu_.clear();
        state_ = Lobby;
        lobbyNotice_ = why;
        lobbyChoice_ = 0;
        readyAt_ = SDL_GetTicksNS() + 1000000000ull;
        idle();
    }
    void matchLobby() {
        const auto items = lobbyItems();
        const SDL_Color bar{255, 224, 70, 235}, dark{10, 24, 48, 255};
        box(0, -228, 832, 456, {10, 24, 48, 185});
        label(0, -192, 4, "LOBBY", kYellow);
        const double ping = link_->roundTripMs();
        label(0, -158, 1.3f, text("You are %s, on the %s.", kNames[link_->side()], link_->side() ? "right" : "left"), kWhite);
        label(0, -140, 1.1f, text(ping > 60 ? "There and back: %.0f ms. That is far: the other player's hits may come late." : "There and back: %.0f ms", ping), ping > 60 ? kYellow : kGrey);
        float y = -106;
        for (size_t i = 0; i < items.size(); ++i) {
            const Item& item = items[i];
            const bool on = static_cast<int>(i) == lobbyChoice_ && !writing_, setting = !item.value.empty(), last = i + 1 == items.size();
            if (i == 1 || (item.label == "METRONOME" && item.act) || item.label == "MY VOICE" || item.label == "WRITE A MESSAGE") y += 5;   // what is each player's own stands apart
            const float h = i ? 15.0f : 24.0f;
            if (on && !writing_) box(-200, y - h / 2, 412, h, bar);
            if (setting) {
                label(-400, y, 1.2f, item.label, on ? dark : item.act ? kWhite : kGrey, -1, !on);
                label(0, y, 1.2f, on ? "< " + item.value + " >" : item.value, on ? dark : kYellow, 1, !on);
            } else {
                label(-200, y, 1.3f, item.label, on ? dark : kWhite, 0, !on);
            }
            y += h + 1;
        }
        chatBox();
        voiceSigns(20, 404, 160);
        unread_ = 0;
        const std::string who = computerHere() ? "THE COMPUTER PLAYS ON THIS PC." : link_->host() ? "" : "The host chooses the mode and the options.";
        const std::string& help = items[lobbyChoice_].help;
        label(0, 176, 1.1f, !lobbyNotice_.empty() ? lobbyNotice_ : lobbyChoice_ || who.empty() ? help : who, lobbyNotice_.empty() ? kWhite : kYellow);
        label(0, 193, 1.0f, "A = Z, Space or ,     B = X or .     On a gamepad: A = bottom, B = right or left", kGrey);
        label(0, 212, 1.0f, "ENTER: select     LEFT / RIGHT: change     ESC: leave     In a match, ESC or Start: back here", kGrey);
    }
    void lobby() {
        if (online_ && !link_->connected()) return onlineLobby();
        if (inOnlineLobby()) return matchLobby();
        panel(-330, -120, 660, 230, 215);
        const bool found = link_->connected(), set = found && link_->synced();
        label(0, -80, 2.6f, set ? "CONNECTED!" : found ? "SETTING THE CLOCKS..." : link_->host() || options_.lanAny ? "WAITING FOR A PLAYER..." : "LOOKING FOR A GAME...", kYellow);
        if (!found) label(0, -30, 1.3f, options_.lanAny ? "On the other PC: LAN PLAY, then JOIN or HOST" : link_->host() ? "On the other PC: LAN PLAY, then JOIN A GAME" : "On the other PC: LAN PLAY, then HOST", kWhite);
        if (set) {
            const Link::Setup& g = link_->setup();
            const char* mode = g.mode == Mode::CoopTraining ? "CO-OP TRAINING" : g.mode == Mode::CoopEasy ? "CO-OP EASY" : g.mode == Mode::CoopMemory ? "CO-OP MEMORY" : g.missLimit ? "CHALLENGE" : "COMPETITIVE";
            label(0, -48, 1.5f, g.missLimit ? text("%s, OUT AFTER %d", mode, g.missLimit) : mode, kWhite);
            label(0, -27, 1.1f, text("SPEED: %s     COURSE: %s     PUNISHING: %s", g.rising ? "50% TO 150%" : "NORMAL", g.easy ? "EASY" : "NORMAL", g.punishing ? "ON" : "OFF"), kGrey);
            label(0, -7, 1.3f, text("You are %s, on the %s", kNames[link_->side()], link_->side() ? "right" : "left"), kWhite);
            const bool far = online_ && link_->roundTripMs() > 60;
            label(0, 12, far ? 1.1f : 1.0f, text(far ? "There and back: %.0f ms. That is far: your rival's hits may come late" : "There and back: %.1f ms", link_->roundTripMs()), far ? kYellow : kGrey);
            label(0, 35, 1.6f, link_->ready() ? "WAITING FOR THE OTHER PLAYER..." : "PRESS ENTER WHEN YOU ARE READY", link_->ready() ? kGrey : kWhite);
        }
        if (set && link_->delayMs()) label(0, 62, 1.1f, text("PRETEND DELAY: %d ms EACH WAY  (in SETTINGS)", link_->delayMs()), kYellow);
        if (set) label(0, 78, 1.1f, "HIDE DELAY: " + hideText() + "  (UP / DOWN)", kGrey);
        label(0, 96, 1.2f, computerHere() ? "THE COMPUTER PLAYS ON THIS PC.  ESC: LEAVE" : "ESC: LEAVE", kGrey);
    }

    void render() {
        scene_.draw();
        if (state_ == Menu) menu();
        else if (state_ == Lobby) lobby();
        else {
            hud();
            if (state_ == Results) results();
        }
    }

    // ---- controls
    void changeHide(int delta) { hide_ = static_cast<Hide>(std::clamp(static_cast<int>(hide_) + delta, 0, 3)); }
    std::string hideText() const {
        static const char* names[] = {"OFF", "1  CALLS ON THE BEAT", "2  CALLS + SWING", "3  CALLS + RACKET"};
        return names[static_cast<int>(hide_)];
    }
    void choose(int delta) {
        if (inOnlineLobby()) {
            const auto items = lobbyItems();
            const int n = static_cast<int>(items.size());
            do lobbyChoice_ = (lobbyChoice_ + delta + n) % n; while (!items[lobbyChoice_].act);
            lobbyNotice_.clear();
            return;
        }
        if (link_ && !online_ && state_ != Playing) changeHide(delta);
        if (state_ != Menu) return;
        const int n = static_cast<int>(menuItems().size());
        choice_[page_] = (choice_[page_] + delta + n) % n;
        notice_.clear();
    }
    void adjust(int delta) {
        if (inOnlineLobby()) {
            const Item item = lobbyItems()[lobbyChoice_];
            if (!item.value.empty()) item.act(delta);
            lobbyNotice_.clear();
            return;
        }
        if (state_ != Menu) return;
        const Item item = menuItems()[choice_[page_]];
        if (!item.value.empty()) item.act(delta);
    }
    void accept() {
        if (inOnlineLobby()) {
            const Item item = lobbyItems()[lobbyChoice_];
            lobbyNotice_.clear();
            return item.act(item.value.empty() ? 0 : 1);
        }
        if (link_) { if (link_->synced() && !computerHere()) link_->setReady(); return; }
        if (state_ == Results) return begin(play_);
        if (state_ != Menu) return;
        const Item item = menuItems()[choice_[page_]];
        item.act(item.value.empty() ? 0 : 1);
    }
    void back() {
        if (link_ && online_ && !options_.lanCpu && (state_ == Playing || state_ == Results)) {
            logNet((state_ == Playing ? text("back to the lobby from this PC at beat %.1f: ", tick_ / 48) : "back to the lobby after the match: ") + netText());
            if (state_ == Playing) link_->leaveRound();
            return toLobby("");
        }
        if (link_) {
            if (options_.lanCpu) quit_ = true;
            rejoin_.reset();
            logNet("left from this PC, by key or button" + (state_ == Playing ? text(" at beat %.1f: ", tick_ / 48) + netText() : ""));
            return closeLink("");
        }
        if (rejoin_) { rejoin_.reset(); notice_.clear(); return; }   // TEST-CPU
        if (state_ == Menu && page_ == EnterCode) return openPage(Online);
        if (state_ == Menu && page_ != Main) return openPage(Main);
        if (state_ == Menu) { choice_[Main] = 5; return; }   // to QUIT; Enter then quits
        sound_.stop();
        state_ = Menu;
        idle();
    }
    void idle() {  // the scenery behind the menu
        scene_.reset(Mode::CoopEasy, static_cast<unsigned>(SDL_GetTicksNS()));
        idleMatch_ = std::make_unique<Match>(song_, Mode::CoopEasy);
        idleTick_ = -200;
        sound_.playMenu();
    }
    void fullscreen() { if (window_) SDL_SetWindowFullscreen(window_, !(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN)); }

    void handle(const SDL_Event& e) {
        switch (e.type) {
        case SDL_EVENT_QUIT:
            quit_ = true;
            break;
        case SDL_EVENT_TEXT_INPUT:
            if (writing_) {
                if (SDL_GetTicksNS() - writingSince_ < 80000000 && draft_.empty() && (e.text.text[0] == 't' || e.text.text[0] == 'T')) break;   // the key that opened it
                addDraft(e.text.text);
                break;
            }
            if (typing() && !(SDL_GetModState() & SDL_KMOD_CTRL)) typeCode(e.text.text);
            break;
        case SDL_EVENT_KEY_DOWN: {
            const SDL_Scancode s = e.key.scancode;
            if (!e.key.repeat && voiceKeys(s)) break;
            if (writing_) {
                if (s == SDL_SCANCODE_BACKSPACE && !draft_.empty()) {
                    while (draft_.size() > 1 && (draft_.back() & 0xC0) == 0x80) draft_.pop_back();
                    draft_.pop_back();
                }
                if (e.key.repeat) break;
                if (s == SDL_SCANCODE_ESCAPE) closeWriting();
                if (s == SDL_SCANCODE_RETURN || s == SDL_SCANCODE_KP_ENTER) sendDraft();
                if (s == SDL_SCANCODE_F11) fullscreen();
                if ((e.key.mod & SDL_KMOD_CTRL) && e.key.key == SDLK_V)
                    if (char* c = SDL_GetClipboardText()) { addDraft(std::string(c).substr(0, 1000)); SDL_free(c); }
                break;
            }
            if (typing() && s == SDL_SCANCODE_BACKSPACE) {
                if (!typed_.empty()) typed_.pop_back();
                typedNotice_.clear();
                break;
            }
            if (e.key.repeat) break;
            if ((e.key.mod & SDL_KMOD_CTRL) && state_ != Playing) {
                if (e.key.key == SDLK_V && typing()) pasteCode();
                if (e.key.key == SDLK_C && online_) copyCode();
                break;
            }
            if (e.key.key == SDLK_T && inOnlineLobby()) return openWriting();
            if (s == SDL_SCANCODE_ESCAPE) return back();
            if (s == SDL_SCANCODE_F11) return fullscreen();
            if (state_ != Playing) {
                if (s == SDL_SCANCODE_UP) choose(-1);
                if (s == SDL_SCANCODE_DOWN) choose(1);
                if (s == SDL_SCANCODE_LEFT) adjust(-1);
                if (s == SDL_SCANCODE_RIGHT) adjust(1);
                if (s == SDL_SCANCODE_RETURN || s == SDL_SCANCODE_KP_ENTER) accept();
                break;
            }
            const double t = sound_.tickAt(e.key.timestamp);
            if (s == SDL_SCANCODE_Z || s == SDL_SCANCODE_SPACE) press(ownerOfKeys(0), Button::A, t);
            if (s == SDL_SCANCODE_X) press(ownerOfKeys(0), Button::B, t);
            if (s == SDL_SCANCODE_COMMA || s == SDL_SCANCODE_KP_1) press(ownerOfKeys(1), Button::A, t);
            if (s == SDL_SCANCODE_PERIOD || s == SDL_SCANCODE_KP_2) press(ownerOfKeys(1), Button::B, t);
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
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {   // the left stick moves through the menus
            const int axis = e.gaxis.axis;
            if (state_ == Playing || axis > SDL_GAMEPAD_AXIS_LEFTY) break;
            const int now = e.gaxis.value > 20000 ? 1 : e.gaxis.value < -20000 ? -1 : std::abs(e.gaxis.value) < 10000 ? 0 : stick_[axis];
            if (now && now != stick_[axis]) axis == SDL_GAMEPAD_AXIS_LEFTY ? choose(now) : adjust(now);
            stick_[axis] = now;
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            const int b = e.gbutton.button;
            if (b == SDL_GAMEPAD_BUTTON_BACK && voiceKeys(SDL_SCANCODE_F3)) break;
            if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER && inOnlineLobby()) break;   // held to talk
            if (writing_) { closeWriting(); break; }
            if (b == SDL_GAMEPAD_BUTTON_START && link_ && state_ == Playing && SDL_GetTicksNS() < link_->startAt() + 2000000000ull) break;   // "ready" pressed twice
            if (b == SDL_GAMEPAD_BUTTON_START && (state_ == Playing || state_ == Results)) return back();
            if (state_ != Playing) {
                if (b == SDL_GAMEPAD_BUTTON_DPAD_UP) choose(-1);
                if (b == SDL_GAMEPAD_BUTTON_DPAD_DOWN) choose(1);
                if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT) adjust(-1);
                if (b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) adjust(1);
                if (b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_START) accept();
                if (b == SDL_GAMEPAD_BUTTON_WEST && online_) copyCode();
                if (b == SDL_GAMEPAD_BUTTON_NORTH && typing()) pasteCode();
                if (b == SDL_GAMEPAD_BUTTON_EAST) back();
                break;
            }
            int who = -1;
            for (size_t i = 0; i < pads_.size(); ++i)
                if (SDL_GetGamepadID(pads_[i]) == e.gbutton.which) who = ownerOfPad(i);
            const double t = sound_.tickAt(e.gbutton.timestamp);
            if (b == SDL_GAMEPAD_BUTTON_SOUTH) press(who, Button::A, t);
            if (b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_WEST) press(who, Button::B, t);
            break;
        }
        default:
            break;
        }
    }

    // ---- settings, kept next to the program
    std::string settingsPath() const {
        const char* base = SDL_GetBasePath();
        return std::string(base ? base : "") + "settings.txt";
    }
    std::string codePath() const { return settingsPath().substr(0, settingsPath().size() - 12) + "last-code.txt"; }
    void saveCode() const {
        if (options_.quietLog) return;   // tests
        if (FILE* f = std::fopen(codePath().c_str(), "w")) {
            std::fputs(lastCode_.c_str(), f);
            std::fclose(f);
        }
    }
    void loadCode() {
        if (options_.quietLog) return;   // tests
        if (FILE* f = std::fopen(codePath().c_str(), "r")) {
            char b[40] = "";
            if (std::fgets(b, sizeof b, f))
                if (const auto code = decodeCode(b)) lastCode_ = encodeCode(*code);
            std::fclose(f);
        }
    }
    void loadSettings() {   // "name number" pairs
        if (options_.quietLog) return;   // tests
        FILE* f = std::fopen(settingsPath().c_str(), "r");
        if (!f) return;
        char key[40];
        int v = 0;
        while (std::fscanf(f, "%39s %d", key, &v) == 2) {
            const std::string k = key;
            if (k == "delay_ms") offsetMs_ = std::clamp(v, -100, 300);
            if (k == "easy_course") easyCourse_ = v != 0;
            if (k == "challenge_misses") limit_ = std::clamp(v, 1, 15);
            if (k == "challenge_rising") rising_ = v != 0;
            if (k == "punishing") punishing_ = v != 0;
            if (k == "metronome") metronome_ = v != 0;
            if (k == "voice_mode") voiceMode_ = std::clamp(v, 0, 2);
            if (k == "voice_in_matches") matchVoice_ = v != 0;
            if (k == "voice_volume") volume_ = std::clamp(v, 0, 200);
            if (k == "host_token") token_ = static_cast<uint8_t>(std::clamp(v, 0, 127));
            if (k == "online_mode") onlineMode_ = std::clamp(v, 0, kOnlineModes - 1);
            if (k == "play_as") side_ = v != 0;
            if (k == "cpu_level") level_ = std::clamp(v, 0, 4);
            if (k == "controls_1") control_[0] = std::clamp(v, 0, kControls - 1);
            if (k == "controls_2") control_[1] = std::clamp(v, 0, kControls - 1);
        }
        if (control_[0] == control_[1]) control_[0] = control_[1] = Auto;
        std::fclose(f);
    }
    void save() const {
        if (options_.quietLog) return;   // tests
        if (FILE* f = std::fopen(settingsPath().c_str(), "w")) {
            std::fprintf(f, "delay_ms %d\neasy_course %d\nchallenge_misses %d\nchallenge_rising %d\nmetronome %d\npunishing %d\nplay_as %d\nonline_mode %d\nhost_token %d\nvoice_mode %d\nvoice_in_matches %d\nvoice_volume %d\ncpu_level %d\ncontrols_1 %d\ncontrols_2 %d\n",
                         offsetMs_, easyCourse_, limit_, rising_, metronome_, punishing_, side_, onlineMode_, token_, voiceMode_, matchVoice_, volume_, level_, control_[0], control_[1]);
            std::fclose(f);
        }
    }

    void report() const {
        std::printf("result: %.2f%%  player 1: %d perfect %d good %d near %d missed  player 2: %d perfect %d good %d near %d missed  misses %d-%d\n",
                    match_->accuracy(), match_->tally(0).perfect, match_->tally(0).good, match_->tally(0).nearly, match_->tally(0).missed,
                    match_->tally(1).perfect, match_->tally(1).good, match_->tally(1).nearly, match_->tally(1).missed,
                    match_->misses(0), match_->misses(1));
        if (match_->missLimit()) std::printf("best rally %d, total hits %d\n", match_->bestRally(), match_->totalHits());
        if (link_) std::printf("HIDE DELAY: %s\n", hideText().c_str());
        std::fflush(stdout);
    }

    // The simulated player's presses go in as ordinary key events, stamped with the exact moment.
    void runBot(double tickNow, Uint64 now) {
        for (; nextBot_ < bot_.size() && bot_[nextBot_].tick <= tickNow; ++nextBot_) {
            const BotPress& p = bot_[nextBot_];
            SDL_Event e{};
            e.type = SDL_EVENT_KEY_DOWN;
            e.key.timestamp = now - static_cast<Uint64>((tickNow - p.tick) * song_.secondsPerTick / match_->speed() * 1e9);
            e.key.scancode = p.who == 0 ? (p.button == Button::A ? SDL_SCANCODE_Z : SDL_SCANCODE_X)
                                        : p.button == Button::A ? SDL_SCANCODE_COMMA : SDL_SCANCODE_PERIOD;
            e.key.down = true;
            SDL_PushEvent(&e);
        }
    }

    int run() {
        if (!options_.autoplay) loadSettings();   // tests do not depend on what the player has chosen
        if (options_.metronome) metronome_ = true;
        sound_.load(options_.data, song_);
        if (!sound_.open(options_.mute)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Air Rally for two", "No sound device was found. The game keeps time by its sound, so it needs one.", window_);
            return 1;
        }
        if (!options_.record.empty()) sound_.record(options_.record);
        if (options_.stalls) std::printf("drawing with %s\n", SDL_GetRendererName(r_));
        std::printf("sound: %s, buffer %d frames, allowed-for delay %.1f ms\n", sound_.driver().c_str(), sound_.bufferFrames(), sound_.latencyMs());
        std::fflush(stdout);
        const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
        const double hz = m && m->refresh_rate > 30 ? std::min(240.0f, m->refresh_rate) : 60;
        const Uint64 period = static_cast<Uint64>(1e9 / hz);
        idle();
        netDelay_ = options_.netDelay;
        changeHide(options_.hide);
        if (options_.autoplay) beginTest(true);
        if (options_.lanHost || options_.lanJoin) {
            const std::string& m = options_.mode;
            openLink(options_.lanHost, {m == "training" ? Mode::CoopTraining : m == "memory" ? Mode::CoopMemory : m == "easy" ? Mode::CoopEasy : Mode::Versus, options_.easy, options_.limit, options_.rising, options_.side == 0 ? 0 : options_.lanHost && options_.solo ? 1 : 0, options_.punishing});
        }
        testCpu_ = options_.testCpu;   // TEST-CPU
        if (testCpu_) level_ = options_.level;   // TEST-CPU
        if (options_.token) token_ = static_cast<uint8_t>(options_.token & 127);
        loadCode();
        if (options_.voice >= 0) { voiceMode_ = options_.voice % 10; matchVoice_ = options_.voice / 10 % 10 != 0; friendMuted_ = options_.voice >= 100; options_.hold = voiceMode_ == 1; }
        if (options_.onlineHost) openOnline(true, onlineSetup());
        if (!options_.onlineJoin.empty()) {
            typed_ = tidyCode(options_.onlineJoin);
            useTyped();
            if (!link_) std::printf("that code is not right\n");
        }
        if (options_.previous) { openPage(EnterCode); accept(); }
        Uint64 company = SDL_GetTicksNS();   // last time another PC was with us
        Uint64 next = SDL_GetTicksNS(), last = next, resultsAt = 0;
        int frames = 0, slow = 0;
        // Presses are handled the moment they arrive, not once per picture, so their sound is not held up.
        Uint64 mark = SDL_GetTicksNS();
        const auto timed = [&](const char* part) {   // --test-stalls: say which part of the loop held everything up
            const Uint64 t = SDL_GetTicksNS();
            if (options_.stalls && t - mark > 100000000) { std::printf("stall: %s took %.0f ms at beat %.1f\n", part, (t - mark) / 1e6, tick_ / 48); std::fflush(stdout); }
            mark = t;
        };
        while (!quit_) {
            timed("waiting");
            const Uint64 now = SDL_GetTicksNS();
            if (options_.autoplay && state_ == Playing) {
                runBot(sound_.tickAt(now), now);
                if (sound_.tickAt(now) > options_.until * 48) {
                    report();
                    std::printf("sound clock jumps %d, latest request %.2f ms late\n", sound_.underruns(), sound_.jitterMs());
                    quit_ = true;
                }
            }
            if (link_ && link_->connected()) company = now;
            if (options_.minutes > 0 && now - company > options_.minutes * 60e9) quit_ = true;
            // Presses first, then the check for misses: a press made during a slow picture still counts.
            SDL_Event e;
            while (SDL_PollEvent(&e)) handle(e);
            timed("events");
            if (options_.restarts >= 0) restartTest();
            if (options_.tour) lobbyTour();
            if (link_) runLink(SDL_GetTicksNS());
            else if (rejoin_ && now > reopenAt_ + 1500000000ull) openOnline(false, {}, std::optional<Code>(*rejoin_));   // TEST-CPU: until ESC
            else if (options_.lanCpu && (options_.onlineHost || !options_.onlineJoin.empty())) quit_ = true;
            else if (options_.lanCpu && !quit_ && now > reopenAt_) openLink(options_.lanHost, hostSetup_);   // a computer partner waits for the next player
            // Whether the person hosts or joins: take turns doing the opposite until one fits.
            if (options_.lanAny && link_ && !link_->connected() && !link_->expecting(now) && now > roleSince_ + 1500000000ull) openLink(!link_->host(), hostSetup_);
            if (link_ && state_ == Playing && sound_.tickAt(now) > options_.until * 48) { reportNet(); quit_ = true; }
            voice();
            timed("network");
            if (now < next) {
                SDL_DelayPrecise(std::min<Uint64>(next - now, 1000000));
                continue;
            }
            const double dt = (now - last) / 1e9;
            last = now;
            next = std::max(next + period, now);
            ++frames;
            if (dt > 1.6 / hz) ++slow;
            if (state_ == Menu || state_ == Lobby) {
                idleTick_ += dt / song_.secondsPerTick;
                scene_.update(std::min(idleTick_, 700.0), dt, *idleMatch_);
            } else if (state_ == Playing) {
                step(sound_.tickAt(now), dt);
            } else {
                if (link_) match_->update(sound_.tickAt(now)), flush();
                scene_.update(sound_.tickAt(now), dt * match_->speed(), *match_);
            }
            timed("moving");
            render();
            timed("drawing");
            if (link_ && !options_.snap.empty() && !options_.tour) snapshot();
            SDL_RenderPresent(r_);
            timed("showing");
            if (options_.autoplay && state_ == Results) {
                if (!resultsAt) {
                    resultsAt = now;
                    report();
                    std::printf("pictures %d, late %d, sound clock jumps %d, clock jitter %.2f ms\n", frames, slow, sound_.underruns(), sound_.jitterMs());
                    std::fflush(stdout);
                }
                if (now - resultsAt > 3000000000ull) quit_ = true;
            }
        }
        link_.reset();   // tells the other PC
        talk_.close();
        sound_.close();
        for (SDL_Gamepad* g : pads_) SDL_CloseGamepad(g);
        return 0;
    }

    // Tests: Start at beat 20, then join again from the menu, a number of times.
    // Tests: the host picks CHALLENGE in the online lobby, plays, goes back, picks CO-OP MEMORY and plays again.
    void lobbyTour() {
        const bool there = inOnlineLobby() && !link_->ready() && !computerHere() && SDL_GetTicksNS() > readyAt_ + 1500000000ull;
        const bool playing = state_ == Playing && tick_ > 6 * 48;
        if (tourStep_ % 2 ? !playing : !there) return;
        const auto key = [&](SDL_Scancode s) { SDL_Event e{}; e.type = SDL_EVENT_KEY_DOWN; e.key.scancode = s; handle(e); };
        const auto shot = [&](const char* name) {
            render();
            if (options_.snap.empty()) return;
            if (SDL_Surface* p = SDL_RenderReadPixels(r_, nullptr)) { SDL_SavePNG(p, (options_.snap + name).c_str()); SDL_DestroySurface(p); }
        };
        if (tourStep_ % 2) {
            if (tourStep_ == 3) { reportNet(); quit_ = true; return; }
            key(SDL_SCANCODE_ESCAPE);
        } else {
            if (!tourStep_ && !tourSaid_) {
                tourSaid_ = true;
                for (const char* line : {"Hello! Shall we play a challenge first? Whoever misses three times is out.", "caf\xC3\xA9 \xE2\x80\x99 \xF0\x9F\x98\x80"}) {
                    openWriting();
                    writingSince_ = 0;
                    SDL_Event e{};
                    e.type = SDL_EVENT_TEXT_INPUT;
                    e.text.text = line;
                    handle(e);
                    key(SDL_SCANCODE_RETURN);
                }
                addDraft("Not sent yet");
                return;
            }
            if (!tourStep_ && chat_.size() < 4) return;   // the answers
            if (writing_) {
                shot("/chat.png");
                for (const Said& m : chat_) std::printf("chat %s: %s\n", m.mine ? "sent" : "received", m.text.c_str());
                key(SDL_SCANCODE_ESCAPE);
            }
            key(SDL_SCANCODE_DOWN);
            for (int i = 0; i < (tourStep_ ? 3 : 1); ++i) key(SDL_SCANCODE_RIGHT);
            shot(tourStep_ ? "/lobby_2.png" : "/lobby_1.png");
            key(SDL_SCANCODE_UP);
            key(SDL_SCANCODE_RETURN);
        }
        ++tourStep_;
    }
    void restartTest() {
        const int now = state_ == Menu ? 1 : state_ == Lobby && link_->synced() ? 2 : state_ == Playing && tick_ > 960 ? 3 : 0;
        if (!now || now == restartStep_) return;
        restartStep_ = now;
        std::printf("%.1f s: step %d, player %d, host %d\n", SDL_GetTicksNS() / 1e9, now, me_ + 1, link_ ? link_->host() : -1);
        std::fflush(stdout);
        if (now == 3) std::printf("beat %.1f as player %d, rival hits %d, easy course %d, restarts left %d\n", tick_ / 48, me_ + 1, net_.count, scene_.clearView(), options_.restarts);
        if (now == 3 && options_.restarts-- == 0) { quit_ = true; return; }
        if (now == 1) { page_ = Lan; choice_[Lan] = options_.restarts % 2 ? 4 : 0; }   // join, host, join...
        SDL_Event e{};
        e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        e.gbutton.button = SDL_GAMEPAD_BUTTON_START;
        SDL_PushEvent(&e);
    }

    // Tests: keep a picture of the lobby and of the result screen of a network game.
    void snapshot() {
        if (state_ == Lobby && online_ && !link_->connected() && !code_.empty() && SDL_GetTicksNS() - roleSince_ > 6000000000ull) {
            if (SDL_Surface* picture = SDL_RenderReadPixels(r_, nullptr)) {
                SDL_SavePNG(picture, (options_.snap + (link_->host() ? "/online_host.png" : "/online_guest.png")).c_str());
                SDL_DestroySurface(picture);
            }
        }
        const bool lobbyDone = state_ == Lobby && link_->synced() && !link_->ready(), end = state_ == Results;
        if (!lobbyDone && !end) return;
        if (SDL_Surface* picture = SDL_RenderReadPixels(r_, nullptr)) {
            SDL_SavePNG(picture, (options_.snap + (end ? "/net_result.png" : "/net_lobby.png")).c_str());
            SDL_DestroySurface(picture);
        }
        if (end) quit_ = true;
        else accept();
    }

    // Draw chosen moments to PNG without a window or sound.
    int shots(SDL_Surface* target) {
        beginTest(false);
        size_t n = 0;
        std::sort(options_.times.begin(), options_.times.end());
        for (double t = kStart; n < options_.times.size(); t += match_->tempo().speed(t) / 60.0 / song_.secondsPerTick) {
            for (; nextBot_ < bot_.size() && bot_[nextBot_].tick <= t; ++nextBot_) press(bot_[nextBot_].who, bot_[nextBot_].button, bot_[nextBot_].tick);
            step(t, 1 / 60.0);
            if (t / 48 >= options_.times[n]) {
                render();
                SDL_RenderPresent(r_);
                const std::string file = text("%s/%s_beat_%07.2f.png", options_.shots.c_str(), options_.mode.empty() ? "easy" : options_.mode.c_str(), options_.times[n]);
                if (!SDL_SavePNG(target, file.c_str())) { std::printf("cannot write %s: %s\n", file.c_str(), SDL_GetError()); return 1; }
                ++n;
            }
        }
        report();
        return 0;
    }

    void showMenuShot(SDL_Surface* target) {
        idle();
        for (int i = 0; i < 400; ++i) scene_.update(-200 + i, 1 / 60.0, *idleMatch_);
        state_ = Menu;
        for (int i = 0; i < kPages; ++i) {
            page_ = static_cast<Page>(i);
            choice_[i] = i == Couch ? 5 : i == Single ? 3 : 0;
            render();
            SDL_RenderPresent(r_);
            SDL_SavePNG(target, text("%s/menu_%d.png", options_.shots.c_str(), i).c_str());
        }
    }

private:
    struct Note { Judge judge = Judge::Good; double error = 0, tick = -1e9; bool early = false; };
    enum State { Menu, Lobby, Playing, Results };
    struct NetStats { bool lined = false; int count = 0, refused = 0; double sum = 0, worst = 0, low = 1e9, high = -1e9, nudged = 0, stall = 0; };
    SDL_Window* window_;
    SDL_Renderer* r_;
    Options options_;
    Json chart_, sceneData_;
    Song song_;
    Scene scene_;
    Sound sound_;
    std::unique_ptr<Match> match_, idleMatch_;
    std::vector<BotPress> bot_;
    size_t nextBot_ = 0;
    std::vector<Cpu> cpu_;                // empty unless playing against the computer
    std::unique_ptr<Link> link_;
    NetStats net_;
    int me_ = -1;                         // the only player at this PC, or -1 when both are
    Play play_;
    Link::Setup hostSetup_;
    Uint64 roleSince_ = 0, lastRun_ = 0, readyAt_ = 0, reopenAt_ = 0;
    Hide hide_ = Hide::Off;
    int limit_ = 3;                       // misses a challenge ends after
    bool rising_ = false, metronome_ = false, punishing_ = false;
    int level_ = 1;                       // of the computer: Level
    int side_ = 0;                        // the one person's player: 0 Baxter, 1 Forthington
    int control_[2] = {Auto, Auto}, stick_[2] = {0, 0};
    double nextTick_ = 0;                 // of the metronome
    int ticks_ = 0;
    double endSpeed_ = 1;
    int netDelay_ = 0, restartStep_ = 0;
    Page page_ = Main;
    int tourStep_ = 0;
    bool tourSaid_ = false;
    Talk talk_;
    int voiceMode_ = 0, volume_ = 100;    // 0 off, 1 hold V, 2 open
    bool matchVoice_ = false, micMuted_ = false, friendMuted_ = false, micFailed_ = false;
    Uint64 theirVoiceAt_ = 0, speakerTry_ = 0, nextTone_ = 0;
    int voiceSent_ = 0, voiceGot_ = 0;    // since the match or the connection began
    VoiceEncoder toneMaker_;
    std::deque<std::pair<Uint64, VoiceFrame>> echo_;   // TEST-CPU
    std::string lastCode_;                // the one typed last
    struct Said { bool mine; std::string text; };
    std::vector<Said> chat_;              // of this connection; never written to the disk
    std::string draft_;
    bool writing_ = false;
    Uint64 writingSince_ = 0;
    int unread_ = 0;
    int onlineMode_ = 0, lobbyChoice_ = 0;
    std::string lobbyNotice_;
    bool testCpu_ = false;            // TEST-CPU
    std::optional<Code> rejoin_;      // TEST-CPU
    bool online_ = false, asked_ = false, routerOpen_ = false;
    uint8_t token_ = 0;
    std::string code_, typed_, typedNotice_;   // our own code; the one being typed
    Uint64 copiedAt_ = 0;
    std::unique_ptr<Internet> internet_;
    std::vector<std::unique_ptr<Internet>> closing_;   // still closing a port
    std::string notice_;
    std::vector<SDL_Gamepad*> pads_;
    State state_ = Menu;
    Mode mode_ = Mode::CoopEasy;
    Note note_[2];
    double earlyDue_[2] = {-1, -1};
    int earlyCount_ = 0, shownRally_ = 0;
    double rallyTick_ = -1e9;             // when the rally counter last changed
    Burst bursts_[2];                     // the last dot of each player that broke up
    double tick_ = 0, idleTick_ = 0;
    int choice_[kPages] = {}, offsetMs_ = 0;
    bool easyCourse_ = false, quit_ = false;
};
}  // namespace

int main(int argc, char** argv) {
    SDL_SetMainReady();
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto value = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--data") o.data = value();
        else if (a == "--test-autoplay") o.autoplay = true;
        else if (a == "--test-shift-ms") o.shiftMs = std::atof(value().c_str());
        else if (a == "--test-until") o.until = std::atof(value().c_str());
        else if (a == "--test-drop") o.dropP1 = std::atoi(value().c_str());
        else if (a == "--test-drop2") o.dropP2 = std::atoi(value().c_str());
        else if (a == "--test-shots") o.shots = value();
        else if (a == "--test-beats") {
            std::stringstream s(value());
            for (std::string x; std::getline(s, x, ',');) o.times.push_back(std::atof(x.c_str()));
        } else if (a == "--cpu-misses") o.cpuMisses = std::clamp(std::atoi(value().c_str()), 0, 100);   // percent, over the network
        else if (a == "--test-challenge") o.limit = std::atoi(value().c_str());   // misses allowed
        else if (a == "--test-rising") o.rising = true;
        else if (a == "--test-cpu-level") o.level = std::clamp(std::atoi(value().c_str()), 0, 4);
        else if (a == "--test-punishing") o.punishing = true;
        else if (a == "--test-early") o.early = std::atoi(value().c_str());
        else if (a == "--test-solo") o.solo = true;                        // one person and the computer; as a host: the host is on the right
        else if (a == "--test-side") o.side = std::atoi(value().c_str());
        else if (a == "--test-metronome") o.metronome = true;
        else if (a == "--test-record") o.record = value();
        else if (a == "--hide-delay") o.hide = std::atoi(value().c_str());
        else if (a == "--test-restarts") o.restarts = std::atoi(value().c_str());
        else if (a == "--test-sounds") o.sounds = true;
        else if (a == "--test-stalls") o.stalls = true;
        else if (a == "--test-snap") o.snap = value();
        else if (a == "--test-mode") o.mode = value();
        else if (a == "--test-easy-course") o.easy = true;
        else if (a == "--lan-host") o.lanHost = true;
        else if (a == "--lan-join") o.lanJoin = true;
        else if (a == "--lan-any") o.lanHost = o.lanCpu = o.lanAny = true;   // a computer partner that hosts or joins, as needed
        else if (a == "--lan-cpu") o.lanCpu = true;             // the computer plays this PC's side
        else if (a == "--net-peer") o.peers.push_back(value());
        else if (a == "--test-stun") { if (auto p = parsePlace(value())) o.internet.servers.push_back(*p); }
        else if (a == "--test-router") { const std::string v = value(); o.internet.router = parsePlace(v); o.internet.noRouter = !o.internet.router; }   // an address, or "none"
        else if (a == "--test-no-lan") o.noLan = true;
        else if (a == "--test-token") o.token = std::atoi(value().c_str());
        else if (a == "--test-tone") o.tone = true;           // sends noise as voice all through a match
        else if (a == "--test-voice") o.voice = std::atoi(value().c_str());   // lobby mode, + 10 for matches, + 100 for the friend muted; 1 holds the key
        else if (a == "--test-previous") o.previous = true;
        else if (a == "--test-lobby-tour") o.tour = true;
        else if (a == "--test-no-log") o.quietLog = true;
        else if (a == "--test-computer-here") o.testCpu = true;   // TEST-CPU
        else if (a == "--online-host") o.onlineHost = true;
        else if (a == "--online-join") o.onlineJoin = value();
        else if (a == "--test-code-back") o.back = value();
        else if (a == "--test-ports") { o.port = static_cast<uint16_t>(std::atoi(value().c_str())); o.peerPort = static_cast<uint16_t>(std::atoi(value().c_str())); }  // two copies on one PC
        else if (a == "--net-delay") o.netDelay = std::atoi(value().c_str());
        else if (a == "--leave-after") o.minutes = std::atof(value().c_str());   // minutes without another player
        else if (a == "--test-disc") o.disc = value();         // first start of the version for other players: this disc image, without asking
        else if (a == "--mute") o.mute = true;
        else { std::printf("unknown option %s\n", a.c_str()); return 2; }
    }
    if (o.data.empty()) {
        const char* base = SDL_GetBasePath();
#ifdef FOR_FRIENDS
        o.data = std::string(base ? base : "") + "import";
#else
        o.data = std::string(base ? base : "") + "../import";
#endif
    }
    int result = 1;
    SDL_Window* window = nullptr;
    try {
        if (!o.shots.empty()) {
            SDL_Surface* target = SDL_CreateSurface(1248, 684, SDL_PIXELFORMAT_RGBA32);
            SDL_Renderer* r = SDL_CreateSoftwareRenderer(target);
            {
                Game game(nullptr, r, o);
                result = game.shots(target);
                game.showMenuShot(target);
            }
            SDL_DestroyRenderer(r);
            SDL_DestroySurface(target);
        } else {
            // The computer players of a test must not be disturbed by a gamepad that somebody is using.
            if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | (o.autoplay || o.lanCpu || o.testCpu || o.tour ? 0 : SDL_INIT_GAMEPAD))) throw std::runtime_error(SDL_GetError());
            SDL_Renderer* r = nullptr;
            if (!SDL_CreateWindowAndRenderer("Air Rally for two", 1248, 684, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &window, &r))
                throw std::runtime_error(SDL_GetError());
            bool ready = true;
#ifdef FOR_FRIENDS
            const char* base = SDL_GetBasePath();
            if (!SDL_GetPathInfo((o.data + "/scene.json").c_str(), nullptr)) ready = runSetup(window, r, base ? base : "", o.disc);
#endif
            if (ready) {
                Game game(window, r, o);
                result = game.run();
            }
            SDL_DestroyRenderer(r);
            SDL_DestroyWindow(window);
        }
    } catch (const std::exception& e) {
        const std::string message = std::string(e.what()) + 
#ifdef FOR_FRIENDS
            "\n\nIf this keeps happening, delete the folder \"import\" next to the game and start it again: it will ask for your disc image.";
#else
            "\n\nHas the disc been imported? See README.md.";
#endif
        std::printf("%s\n", message.c_str());
        if (o.shots.empty() && !o.autoplay) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Air Rally for two", message.c_str(), window);
    }
    SDL_Quit();
    return result;
}
