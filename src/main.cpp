// SPDX-License-Identifier: GPL-3.0-or-later
// Settings, controls, the main loop, and the command line.
#define SDL_MAIN_HANDLED
#include "app.h"
#include "devices.h"
#include "pictures.h"

#include <SDL3/SDL_main.h>

#include <sstream>

#ifdef FOR_FRIENDS
#include "setup.h"
#endif

void Game::render() {
    scene_.draw(state_ == Playing ? veil() : Veil{});
    if (menuOpen()) menu();
    else if (state_ == Lobby) lobby();
    else if (twin_) twinScreen();
    else {
        hud();
        if (state_ == Results) results();
    }
}

std::string Game::hideText() const {
    static const char* names[] = {"OFF", "1  CALLS ON THE BEAT", "2  CALLS + SWING", "3  CALLS + RACKET"};
    return names[static_cast<int>(hide_)];
}

void Game::choose(int delta) {
    if (inLobby()) {
        const auto items = lobbyItems();
        const int n = static_cast<int>(items.size());
        do lobbyChoice_ = (lobbyChoice_ + delta + n) % n; while (!items[lobbyChoice_].act);
        lobbyNotice_.clear();
        return;
    }
    if (!menuOpen()) return;
    const int n = static_cast<int>(menuItems().size());
    if (page_ == Voices || page_ == Buttons) {   // up and down move by a row of the grid
        const int wide = page_ == Voices ? 3 : 2, grid = page_ == Voices ? 3 * kClips : 8;
        int& c = choice_[page_];
        if (c < grid) c = c + wide * delta < 0 ? n - 1 : std::min(grid, c + wide * delta);
        else c = c == grid && delta < 0 ? grid - wide : (c + delta) % n;
        notice_.clear();
        return;
    }
    choice_[page_] = (choice_[page_] + delta + n) % n;
    notice_.clear();
}

void Game::adjust(int delta) {
    if (inLobby()) {
        const Item item = lobbyItems()[lobbyChoice_];
        if (!item.value.empty()) item.act(delta);
        lobbyNotice_.clear();
        return;
    }
    if (!menuOpen()) return;
    if (page_ == Voices && choice_[Voices] < 3 * kClips) {
        int& c = choice_[Voices];
        c = c / 3 * 3 + (c % 3 + delta + 3) % 3;
        notice_.clear();
        return;
    }
    if (page_ == Buttons && choice_[Buttons] < 8) {
        choice_[Buttons] ^= 1;
        notice_.clear();
        return;
    }
    const Item item = menuItems()[choice_[page_]];
    if (!item.value.empty()) item.act(delta);
}

void Game::accept() {
    if (inLobby()) {
        const Item item = lobbyItems()[lobbyChoice_];
        lobbyNotice_.clear();
        return item.act(item.value.empty() ? 0 : 1);
    }
    if (link_ && !over_) { if (link_->synced() && !computerHere()) link_->setReady(); return; }
    if (state_ == Results) return begin(play_);
    if (!menuOpen()) return;
    const Item item = menuItems()[choice_[page_]];
    item.act(item.value.empty() ? 0 : 1);
}

void Game::back() {
    if (menuOpen() && page_ == Settings) return closeSettings();
    if (menuOpen() && page_ == Buttons) return openPage(Controls);
    if (menuOpen() && settingsPage(page_)) return openPage(Settings);
    if (link_ && room_ && !options_.lanCpu && (state_ == Playing || state_ == Results)) {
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
    if (state_ == Menu && page_ == ModePage) return openPage(solo_ ? Single : Couch);
    if (state_ == Menu && page_ != Main) return openPage(Main);
    if (state_ == Menu) { choice_[Main] = 5; return; }   // to QUIT; Enter then quits
    sound_.stop();
    state_ = Menu;
    idle();
}

void Game::idle() {  // the scenery behind the menu
    twin_.reset();
    sound_.setSpeed(1);
    scene_.reset(Mode::CoopEasy, static_cast<unsigned>(SDL_GetTicksNS()));
    idleMatch_ = std::make_unique<Match>(song_, Mode::CoopEasy);
    idleTick_ = -200;
    if (!calibrating() && !recording()) sound_.playMenu();   // the lobby may end while somebody calibrates over it
}

void Game::handle(const SDL_Event& e) {
    if (SDL_Event as; triggerButton(e, as)) return handle(as);
    if (asking_ >= 0 && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || e.type == SDL_EVENT_TEXT_INPUT))
        return takeButton(e);
    if (recording() && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || e.type == SDL_EVENT_TEXT_INPUT)) {
        const bool cancel = (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE) ||
                            (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && (e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST || e.gbutton.button == SDL_GAMEPAD_BUTTON_START));
        if (cancel) { stopRecording(); notice_ = "CANCELLED. NOTHING WAS CHANGED."; }
        return;
    }
    if (calibrating() && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || e.type == SDL_EVENT_TEXT_INPUT))
        return calibrationKey(e);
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
        if (e.key.key == SDLK_T && inLobby()) return openWriting();
        if (s == SDL_SCANCODE_ESCAPE) return back();
        if (s == SDL_SCANCODE_F11) return fullscreen();
        if (s == SDL_SCANCODE_F1) return openSettings();
        if (state_ != Playing) {
            if (s == SDL_SCANCODE_UP) choose(-1);
            if (s == SDL_SCANCODE_DOWN) choose(1);
            if (s == SDL_SCANCODE_LEFT) adjust(-1);
            if (s == SDL_SCANCODE_RIGHT) adjust(1);
            if (s == SDL_SCANCODE_RETURN || s == SDL_SCANCODE_KP_ENTER) accept();
            if (s == SDL_SCANCODE_DELETE && menuOpen() && page_ == Buttons) clearButton();
            break;
        }
        int who = -1;
        if (Button hit{}; hitOf(e, who, hit)) press(who, hit, sound_.tickAt(e.key.timestamp));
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
        if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER && inLobby()) break;   // held to talk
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
            if (b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) openSettings();
            break;
        }
        int who = -1;
        if (Button hit{}; hitOf(e, who, hit)) press(who, hit, sound_.tickAt(e.gbutton.timestamp));
        break;
    }
    default:
        break;
    }
}

// ---- settings, kept next to the program
static const char* const kDeviceNames[6] = {"device_1", "device_1_id", "device_1_nth", "device_2", "device_2_id", "device_2_nth"};

std::string Game::settingsPath() const {
    const char* base = SDL_GetBasePath();
    return std::string(base ? base : "") + "settings.txt";
}

void Game::saveCode() const {
    if (options_.quietLog) return;   // tests
    if (FILE* f = std::fopen(codePath().c_str(), "w")) {
        std::fputs(lastCode_.c_str(), f);
        std::fclose(f);
    }
}

void Game::loadCode() {
    if (options_.quietLog) return;   // tests
    if (FILE* f = std::fopen(codePath().c_str(), "r")) {
        char b[40] = "";
        if (std::fgets(b, sizeof b, f))
            if (const auto code = decodeCode(b)) lastCode_ = encodeCode(*code);
        std::fclose(f);
    }
}

void Game::loadSettings() {   // "name number" pairs
    if (options_.quietLog) return;   // tests
    FILE* f = std::fopen(settingsPath().c_str(), "r");
    if (!f) return;
    char key[40];
    int v = 0;
    while (std::fscanf(f, "%39s %d", key, &v) == 2) {
        const std::string k = key;
        if (k == "delay_ms") offsetMs_ = std::clamp(v, Taps::kLeast, Taps::kMost), pictureMs_ = std::max(0, offsetMs_);   // older settings have only this one, for both
        if (k == "picture_ms") pictureMs_ = std::clamp(v, 0, Taps::kMost);   // the first calibration also wrote a habit of pressing early here
        if (k == "picture_late_ms") pictureMs_ = std::clamp(v, Taps::kLeast, Taps::kMost);
        if (k == "easy_course") easyCourse_ = v != 0;
        if (k == "challenge_misses") limit_ = std::clamp(v, 1, 15);
        if (k == "challenge_rising") rising_ = v != 0;
        if (k == "punishing") punishing_ = v != 0;
        if (k == "sabotage") sabotage_ = v != 0;
        if (k == "metronome") metronome_ = v != 0;
        if (k == "use_voices") useVoices_ = v != 0;
        if (k == "full_screen") fullScreen_ = v != 0;
        if (k == "hear_voices") hearVoices_ = v != 0;
        if (k == "voice_mode") voiceMode_ = std::clamp(v, 0, 2);
        if (k == "voice_in_matches") matchVoice_ = v != 0;
        if (k == "microphone") microphone_ = std::max(0, v);
        if (k == "mute_friend") friendMuted_ = v != 0;
        if (k == "voice_volume") volume_ = std::clamp(v, 0, 200);
        if (k == "host_token") token_ = static_cast<uint8_t>(std::clamp(v, 0, 127));
        if (k == "online_mode") onlineMode_ = std::clamp(v, 0, kOnlineModes - 1);
        if (k == "hide_delay") hide_ = static_cast<Hide>(std::clamp(v, 0, 3));
        if (k == "play_as") side_ = v != 0;
        if (k == "cpu_level") level_ = std::clamp(v, 0, 4);
        for (int n = 0; n < 6; ++n)
            if (k == kDeviceNames[n]) {
                Device& d = device_[n / 3];
                if (n % 3 == 0) d.kind = static_cast<Device::Kind>(std::clamp(v, 0, 2));
                else (n % 3 == 1 ? d.id : d.nth) = v;
            }
        for (int n = 0; n < 8; ++n) {
            if (k == text("key_%d", n)) (&keyOf_[0][0][0])[n] = v > 0 && v < SDL_SCANCODE_COUNT ? v : 0;
            if (k == text("pad_%d", n)) (&padOf_[0][0][0])[n] = (v >= 0 && v < SDL_GAMEPAD_BUTTON_COUNT) || v == kLeftTrigger || v == kRightTrigger ? v : -1;
        }
    }
    if (device_[0].kind == Device::Pad && device_[0] == device_[1]) device_[1] = {};
    for (int who = 0; who < 2; ++who)
        for (int b = 0; b < 2; ++b) if (!keyOf_[who][b][0] || padOf_[who][b][0] < 0) normalButtons(who);   // a damaged file must not leave a shot without a button
    std::fclose(f);
}

void Game::save() const {
    if (options_.quietLog) return;   // tests
    if (FILE* f = std::fopen(settingsPath().c_str(), "w")) {
        std::fprintf(f, "delay_ms %d\npicture_late_ms %d\neasy_course %d\nchallenge_misses %d\nchallenge_rising %d\nmetronome %d\npunishing %d\nplay_as %d\nonline_mode %d\nhost_token %d\nvoice_mode %d\nvoice_in_matches %d\nvoice_volume %d\ncpu_level %d\nsabotage %d\nuse_voices %d\nhear_voices %d\nhide_delay %d\nfull_screen %d\nmicrophone %d\nmute_friend %d\n",
                     offsetMs_, pictureMs_, easyCourse_, limit_, rising_, metronome_, punishing_, side_, onlineMode_, token_, voiceMode_, matchVoice_, volume_, level_, sabotage_, useVoices_, hearVoices_, static_cast<int>(hide_), fullScreen_, microphone_, friendMuted_);
        for (int n = 0; n < 6; ++n) std::fprintf(f, "%s %d\n", kDeviceNames[n], n % 3 == 0 ? device_[n / 3].kind : n % 3 == 1 ? device_[n / 3].id : device_[n / 3].nth);
        for (int n = 0; n < 8; ++n) std::fprintf(f, "key_%d %d\npad_%d %d\n", n, (&keyOf_[0][0][0])[n], n, (&padOf_[0][0][0])[n]);
        std::fclose(f);
    }
}

int Game::run() {
    if (!options_.autoplay) loadSettings();   // tests do not depend on what the player has chosen
    if (fullScreen_ && window_) SDL_SetWindowFullscreen(window_, true);
    if (options_.metronome) metronome_ = true;
    sound_.load(options_.data, song_);
    if (!sound_.open(options_.mute)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Air Rally for two", "No sound device was found. The game keeps time by its sound, so it needs one.", window_);
        return 1;
    }
    if (!options_.record.empty()) sound_.record(options_.record);
    loadVoices();
    if (options_.stalls) std::printf("drawing with %s\n", SDL_GetRendererName(r_));
    std::printf("sound: %s, buffer %d frames, allowed-for delay %.1f ms\n", sound_.driver().c_str(), sound_.bufferFrames(), sound_.latencyMs());
    std::fflush(stdout);
    const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
    const double hz = m && m->refresh_rate > 30 ? std::min(240.0f, m->refresh_rate) : 60;
    const Uint64 period = static_cast<Uint64>(1e9 / hz);
    idle();
    netDelay_ = options_.netDelay;
    if (options_.hide >= 0) hide_ = static_cast<Hide>(std::clamp(options_.hide, 0, 3));
    if (options_.open == "controls") openPage(Controls);
    if (options_.open == "calibration") openPage(Calibrate);
    if (options_.autoplay) beginTest(true);
    if (options_.recordVoices) {
        if (!pretendDevices()) { std::printf("--test-record-voices needs SDL_AUDIO_DRIVER=disk\n"); return 2; }
        openPage(Voices);
    }
    if (options_.lanHost || options_.lanJoin) {
        const std::string& m = options_.mode;
        const Mode mode = m == "training" ? Mode::CoopTraining : m == "memory" ? Mode::CoopMemory : m == "easy" ? Mode::CoopEasy : m == "copycat" ? Mode::Copycat : Mode::Versus;
        openLink(options_.lanHost, {mode, options_.easy, mode == Mode::Copycat && !options_.limit ? Match::kCopyLimit : options_.limit, options_.rising, options_.side == 0 ? 0 : options_.lanHost && options_.solo ? 1 : 0, options_.punishing, options_.sabotage, m == "twin"});
    }
    testCpu_ = options_.testCpu;   // TEST-CPU
    if (testCpu_) level_ = options_.level;   // TEST-CPU
    if (options_.token) token_ = static_cast<uint8_t>(options_.token & 127);
    loadCode();
    if (options_.ownOnly) hearVoices_ = false;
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
        runRecording(SDL_GetTicksNS());
        runCalibration(SDL_GetTicksNS());
        if (!options_.calibrate.empty()) calibrationTest();
        if (!options_.controls.empty()) controlsTest();
        if (!options_.pretend.empty()) pretendTest();
        if (options_.recordVoices) recordingTest();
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
            scene_.update(shown(sound_.tickAt(now)), dt * match_->speed(), *match_);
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
    recorder_.close();
    talk_.close();
    sound_.close();
    for (SDL_Gamepad* g : pads_) SDL_CloseGamepad(g);
    return 0;
}

int main(int argc, char** argv) {
    SDL_SetMainReady();
    Options o;
    std::string pictures;
    bool devices = false;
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
        else if (a == "--test-sabotage") o.sabotage = true;
        else if (a == "--test-early") o.early = std::atoi(value().c_str());
        else if (a == "--test-solo") o.solo = true;                        // one person and the computer; as a host: the host is on the right
        else if (a == "--test-side") o.side = std::atoi(value().c_str());
        else if (a == "--test-metronome") o.metronome = true;
        else if (a == "--test-speed") o.speed = std::clamp(std::atoi(value().c_str()), 50, 100);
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
        else if (a == "--test-menu") {}                          // from an older version: TEST TOOLS is always in Settings now
        else if (a == "--test-pretend") o.pretend = value();
        else if (a == "--test-controls") o.controls = value();
        else if (a == "--online-host") o.onlineHost = true;
        else if (a == "--online-join") o.onlineJoin = value();
        else if (a == "--test-code-back") o.back = value();
        else if (a == "--test-ports") { o.port = static_cast<uint16_t>(std::atoi(value().c_str())); o.peerPort = static_cast<uint16_t>(std::atoi(value().c_str())); }  // two copies on one PC
        else if (a == "--net-delay") o.netDelay = std::atoi(value().c_str());
        else if (a == "--leave-after") o.minutes = std::atof(value().c_str());   // minutes without another player
        else if (a == "--test-disc") o.disc = value();         // first start of the version for other players: this disc image, without asking
        else if (a == "--mute") o.mute = true;
        else if (a == "--devices") devices = true;              // for the launcher: what is connected
        else if (a == "--pictures") pictures = value();          // for the launcher: draws them from --data and ends
        else if (a == "--open") o.open = value();                // for the launcher: "controls" or "calibration"
        else if (a == "--test-voices") o.voices = value();
        else if (a == "--test-calibrate") o.calibrate = value();
        else if (a == "--test-offsets") std::sscanf(value().c_str(), "%d,%d", &o.offsets[0], &o.offsets[1]);
        else if (a == "--test-own-only") o.ownOnly = true;
        else if (a == "--test-record-voices") o.recordVoices = true;
        else if (a == "--test-ready-after") o.readyAfter = std::atof(value().c_str());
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
        if (devices) {
            result = listDevices();
        } else if (!pictures.empty()) {
            result = drawPictures(o.data, pictures);
        } else if (!o.shots.empty()) {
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
            if (!o.controls.empty())   // the pretend gamepads only
                for (const char* h : {SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_XINPUT_ENABLED, SDL_HINT_JOYSTICK_DIRECTINPUT, SDL_HINT_JOYSTICK_RAWINPUT, SDL_HINT_JOYSTICK_WGI, SDL_HINT_JOYSTICK_GAMEINPUT}) SDL_SetHint(h, "0");
            // The computer players of a test must not be disturbed by a gamepad that somebody is using.
            if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | (o.autoplay || o.lanCpu || o.testCpu || o.tour || o.restarts >= 0 || !o.calibrate.empty() ? 0 : SDL_INIT_GAMEPAD))) throw std::runtime_error(SDL_GetError());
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
        if (o.shots.empty() && pictures.empty() && !o.autoplay) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Air Rally for two", message.c_str(), window);
    }
    SDL_Quit();
    return result;
}
