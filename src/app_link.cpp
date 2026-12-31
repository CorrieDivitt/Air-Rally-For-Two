// SPDX-License-Identifier: GPL-3.0-or-later
// Playing with another PC: opening and closing the connection, codes, and the news of a match.
#include "app.h"

#include <filesystem>

namespace {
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
}  // namespace

// ---- TEST-CPU: SIMULATED PLAYER. It takes the other role of ours, on this PC only.
void Game::endPretend() {
    pretendDone_ = false;
    if (!pretendProcess_) return;
    SDL_KillProcess(pretendProcess_, true);
    SDL_WaitProcess(pretendProcess_, true, nullptr);
    SDL_DestroyProcess(pretendProcess_);
    pretendProcess_ = nullptr;
}

void Game::runPretend(Uint64 now) {
    if (!pretend_ || pretendDone_ || !room_ || link_->connected() || now < roleSince_ + (link_->host() && online_ ? 6000000000ull : 2000000000ull)) return;   // time to see the page with the code
    pretendDone_ = true;
#ifndef FOR_FRIENDS
    const char* base = SDL_GetBasePath();
    std::vector<std::string> a{std::string(base ? base : "") + "air-rally.exe", "--data", options_.data, "--mute", "--test-no-log", "--lan-cpu", "--test-computer-here", "--leave-after", "0.5", "--test-ports", "47811", std::to_string(options_.port)};
    const auto add = [&](std::initializer_list<const char*> more) { a.insert(a.end(), more.begin(), more.end()); };
    if (!online_) add({link_->host() ? "--lan-join" : "--lan-host", "--net-peer", "127.0.0.1"});
    else {
        add({"--test-no-lan", "--test-router", "none", "--test-stun", "127.0.0.1:9"});   // asks nobody outside
        if (link_->host()) { add({"--online-join"}); a.push_back(encodeCode({*parsePlace("127.0.0.1:" + std::to_string(options_.port)), token_})); }
        else add({"--online-host", "--test-token", "99"});
    }
    std::vector<const char*> args;
    for (const std::string& s : a) args.push_back(s.c_str());
    args.push_back(nullptr);
    SDL_Environment* env = SDL_CreateEnvironment(true);
    SDL_SetEnvironmentVariable(env, "SDL_VIDEO_DRIVER", "offscreen", true);
    SDL_SetEnvironmentVariable(env, "SDL_AUDIO_DRIVER", "dummy", true);
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    pretendProcess_ = SDL_CreateProcessWithProperties(p);
    if (!pretendProcess_) std::printf("simulated player: %s\n", SDL_GetError());
    SDL_DestroyProperties(p);
    SDL_DestroyEnvironment(env);
#endif
}

// ---- playing with another PC
// Over the internet: straight to the other PC, whose address is in the code.
void Game::openOnline(bool host, const Link::Setup& setup, const std::optional<Code>& code) {
    openLink(host, setup);
    online_ = room_ = true;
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
    code_.clear();
    typed_.clear();
    typedNotice_.clear();
    if (host && window_) SDL_StartTextInput(window_);
}

// Our own code, as soon as we know where we can be reached. The router's answer counts most, if it is on the internet itself.
void Game::findCode(Uint64 now) {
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

void Game::typeCode(const std::string& more) {
    const size_t before = typed_.size();
    typed_ = tidyCode(typed_ + more);
    typedNotice_.clear();
    if (typed_.size() == 12 && before < 12) useTyped();
}

void Game::useTyped() {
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

void Game::pasteCode() {
    char* c = SDL_GetClipboardText();
    typed_.clear();
    typeCode(c ? std::string(c).substr(0, 200) : "");
    if (typed_.empty()) typedNotice_ = "THERE IS NO CODE TO PASTE. COPY IT FIRST.";
    SDL_free(c);
}

void Game::copyCode() {
    if (code_.empty()) return;
    SDL_SetClipboardText(code_.c_str());
    copiedAt_ = SDL_GetTicksNS();
}

// What happened to the connection, next to the program. Never any addresses.
void Game::logNet(const std::string& what) const {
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

const char* Game::modeName() const {
    return mode_ == Mode::Copycat ? "copycat" : mode_ == Mode::Versus ? (match_ && match_->missLimit() ? "challenge" : "competitive") : mode_ == Mode::CoopTraining ? "co-op training" : mode_ == Mode::CoopEasy ? "co-op easy" : "co-op memory";
}

std::string Game::netText() const {
    const char* mode = modeName();
    return text("%s, hide delay %s; %d shots arrived, on average %.0f and at most %.0f ms after the hit; round trip %.0f ms, longest silence %.0f ms, songs apart %.1f to %.1f ms; voice pieces sent %d, received %d, hidden gaps %d",
                mode, hideText().c_str(), net_.count, net_.count ? net_.sum / net_.count : 0.0, net_.worst, link_->roundTripMs(), link_->longestSilenceMs(), net_.low, net_.high, voiceSent_, voiceGot_, const_cast<Talk&>(talk_).hidden());
}

void Game::openLink(bool host, const Link::Setup& setup) {
    endPretend();
    rejoin_.reset();
    chat_.clear();
    echo_.clear();
    voiceSent_ = voiceGot_ = 0;
    draft_.clear();
    writing_ = false;
    unread_ = 0;
    online_ = room_ = over_ = false;
    lobbyChoice_ = 0;
    lobbyNotice_.clear();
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
    theirs_ = {};
    if (useVoices_) link_->offerClips(packClips(own_));
    roleSince_ = SDL_GetTicksNS();
    if (arriving) idle();
}

// On the local network, without a code; the lobby is the same.
void Game::openLan(bool host) {
    openLink(host, onlineSetup());
    room_ = true;
}

void Game::closeLink(const std::string& why) {
    endPretend();
    if (state_ == Playing && options_.lanCpu) reportNet();
    if (state_ != Lobby) sound_.stop();   // from the lobby the menu music carries on
    link_.reset();
    theirs_ = {};
    me_ = -1;
    cpu_.clear();
    setVoices();   // theirs go with the connection
    state_ = Menu;
    const Page from = online_ ? Online : Lan;
    if (over_) settingsFrom_ = from, lostNotice_ = why;   // whoever is in the settings stays there
    else page_ = from;
    online_ = room_ = over_ = false;
    if (internet_) { internet_->stop(); closing_.push_back(std::move(internet_)); }   // closes the router's port again
    if (window_) SDL_StopTextInput(window_);
    notice_ = why;
    idle();
    reopenAt_ = SDL_GetTicksNS() + 300000000;
}

void Game::beginRound(const Link::Round& round) {
    over_ = false;   // the host may have begun in the same moment as the settings were opened
    cal_.step = Calibration::Off;
    if (recording()) stopRecording();
    mode_ = round.setup.mode;
    me_ = link_->side();
    match_ = std::make_unique<Match>(song_, mode_, round.firstServer, round.setup.missLimit, round.setup.rising);
    match_->setPunishing(round.setup.punishing);
    match_->setSabotage(round.setup.sabotage);
    announced_ = 0;
    twin_.reset();
    match_->setRemote(1 - me_);
    match_->setHide(hide_);
    theirs_ = {};
    if (const ClipSet* c = link_->theirClips()) theirs_ = *c;   // all of theirs, or the original sounds for this match
    setVoices();
    {
        const int theirs = static_cast<int>(std::count_if(theirs_.begin(), theirs_.end(), [](const ClipSamples& c) { return !c.empty(); }));
        const int mine = useVoices_ ? static_cast<int>(std::count_if(own_.begin(), own_.end(), [](const ClipSamples& c) { return !c.empty(); })) : 0;
        logNet(text("own voices for the next match: %d here, %d from the other player", mine, theirs));
        if (options_.sounds) std::printf("own voices: %d here, %d from the other player\n", mine, theirs);
    }
    const unsigned seed = static_cast<unsigned>(SDL_GetTicksNS() / 1000);
    scene_.reset(mode_, seed, round.setup.easy);
    twinCpu_.clear();
    if (round.setup.twin) {   // match_ is then only asked about the song and its speed, as in beginTwin
        twin_ = std::make_unique<Twin>(song_, round.firstServer);
        twin_->setNetwork(1 - me_, link_->host(), hide_);
        scene_.setPair(true);
        if (computerHere()) twinCpu_.emplace_back(me_, seed, testCpu_ && !options_.lanCpu ? static_cast<Level>(level_) : options_.cpuMisses ? Level::Easy : Level::Perfect, 0.0);
    }
    note_[0] = note_[1] = {};
    bursts_[0] = bursts_[1] = {};
    bot_.clear();
    nextBot_ = 0;
    cpu_.clear();
    if (computerHere() && !twin_) cpu_.emplace_back(me_, seed, options_.cpuMisses / 100.0, 0.0);
    if (testCpu_ && !options_.lanCpu && !twin_) cpu_.back().setLevel(static_cast<Level>(level_));   // TEST-CPU
    logNet(text("match %u starts, %s: this PC has player %d%s, round trip %.0f ms", round.number, modeName(), me_ + 1, computerHere() ? ", played by the computer" : "", link_->roundTripMs()) + (match_->sabotage() ? ", sabotage on" : ""));
    net_ = {};
    shownRally_ = 0;
    rallyTick_ = -1e9;
    wrongAt_ = -1e9;
    copied_ = {};
    tick_ = kNetStart;
    nextTick_ = song_.musicStart;
    sound_.startAt(kNetStart, round.startAt, match_->missLimit() > 0, match_->tempo().rising);
    writing_ = false;
    voiceSent_ = voiceGot_ = 0;
    state_ = Playing;
}

void Game::leaveIfEnded() {
    if (!link_->ended()) return;
    logNet(text("ended %s at beat %.1f: %s; ", state_ == Playing ? "in a match" : "outside a match", tick_ / 48, link_->error().c_str()) + netText());
    if (options_.lanCpu) std::printf("left at beat %.1f: %s\n", tick_ / 48, link_->error().c_str());
    closeLink(std::string(link_->error()));
}

void Game::runLink(Uint64 now) {
    if (state_ == Playing) link_->setTick(sound_.tickAt(now));
    if (lastRun_ && state_ == Playing) net_.stall = std::max(net_.stall, (now - lastRun_) / 1e6);
    lastRun_ = now;
    link_->holdClips(state_ == Playing);
    link_->update(now);
    if (options_.readyAfter > 0 && !link_->connected()) readyAt_ = now + static_cast<Uint64>(options_.readyAfter * 1e9);
    if (online_) findCode(now);
    runPretend(now);
    if (link_->connected()) {
        readTexts();
        if (window_ && !writing_ && SDL_TextInputActive(window_)) SDL_StopTextInput(window_);
        if (room_ && state_ != Playing) link_->setSetup(onlineSetup());
        if (state_ == Playing && link_->peerLeftRound() && !link_->ended()) {
            logNet(text("the other player went back to the lobby at beat %.1f: ", tick_ / 48) + netText());
            toLobby("The other player went back to the lobby.");
        }
        if (link_->takeChanged() && state_ != Playing) {
            if (state_ == Results) toLobby("");
            lobbyNotice_.clear();
        }
    }
    if (computerHere() && !over_ && state_ != Playing && link_->synced() && now > readyAt_) link_->setReady();
    if (link_->host() && state_ != Playing && link_->synced() && link_->ready() && link_->peerReady())
        link_->startRound(now + 1000000000, options_.lanCpu ? 1 : static_cast<int>(now / 1000 % 2));
    if (auto round = link_->takeRound()) beginRound(*round);
    const auto outcomes = link_->takeOutcomes();
    const auto theirs = link_->takePeerTick();
    if (state_ != Playing && state_ != Results) return leaveIfEnded();
    const double tick = sound_.tickAt(now), ms = song_.secondsPerTick * 1000 / match_->tempo().speed(tick);
    for (const Outcome& o : outcomes) {
        if (options_.sounds) std::printf("[HIDE DELAY: %s] beat %.2f: news, %s %s, due on beat %.2f\n", hideText().c_str(), tick / 48, o.button == Button::A ? "A" : "B", o.judge == Judge::Miss ? "MISS" : "hit", o.due / 48);
        if (!(twin_ ? twin_->apply(o) : match_->apply(o))) ++net_.refused;
        if (o.judge == Judge::Perfect || o.judge == Judge::Good) {
            const double late = (tick - o.tick) * ms;
            net_.sum += late;
            net_.worst = net_.count++ ? std::max(net_.worst, late) : late;
        }
        twin_ ? flushTwin() : flush();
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
    for (TwinCpu& c : twinCpu_) c.update(*twin_, tick, song_.endTick);
    twin_ ? flushTwin() : flush();
}

void Game::reportNet() const {
    report();
    std::printf("network: %d shots arrived, on average %.1f ms and at most %.1f ms after they were hit; round trip %.2f ms; pretend delay %d ms\n",
                net_.count, net_.count ? net_.sum / net_.count : 0.0, net_.worst, link_ ? link_->roundTripMs() : 0.0, link_ ? link_->delayMs() : 0);
    std::printf("songs apart: %.2f to %.2f ms; lined up by %.2f ms; out of step %d; sound clock jumps %d; longest stall %.0f ms, longest silence %.0f ms\n",
                net_.low, net_.high, net_.nudged, net_.refused, sound_.underruns(), net_.stall, link_ ? link_->longestSilenceMs() : 0.0);
    std::fflush(stdout);
}
