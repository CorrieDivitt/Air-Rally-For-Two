// SPDX-License-Identifier: GPL-3.0-or-later
// Only for tests: pretend players, tours through the menus, pictures.
#include "app.h"

std::vector<BotPress> botPresses(const Song& song, Mode mode, double shift, int dropP1, int dropP2, bool endless) {
    std::vector<BotPress> out;
    if (mode == Mode::Copycat) return out;   // a fixed list of presses cannot copy: the computer plays instead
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

void Game::beginTest(bool withSound) {
    const std::string& m = options_.mode;
    Play p;
    p.twin = m == "twin";
    p.mode = m == "training" ? Mode::CoopTraining : m == "memory" ? Mode::CoopMemory : m == "versus" || m == "cpu" || m == "twin" ? Mode::Versus : m == "copycat" || m == "copycat-couch" ? Mode::Copycat : Mode::CoopEasy;
    p.cpu = m == "cpu" || m == "copycat" || options_.solo;
    p.me = p.cpu ? options_.side : -1;
    p.missLimit = options_.limit;
    p.rising = options_.rising;
    p.punishing = options_.punishing;
    p.sabotage = options_.sabotage;
    p.easyCourse = options_.easy;
    begin(p, withSound);
}

// The simulated player's presses go in as ordinary key events, stamped with the exact moment.
void Game::runBot(double tickNow, Uint64 now) {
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

// Tests: the host picks CHALLENGE in the online lobby, plays, goes back, picks CO-OP MEMORY and plays again.
void Game::lobbyTour() {
    const bool there = inLobby() && !link_->ready() && !computerHere() && SDL_GetTicksNS() > readyAt_ + 1500000000ull;
    const bool playing = state_ == Playing && tick_ > 6 * 48;
    if (tourStep_ % 2 ? !playing : !there) return;
    const auto key = [&](SDL_Scancode s) { SDL_Event e{}; e.type = SDL_EVENT_KEY_DOWN; e.key.scancode = s; handle(e); };
    if (tourStep_ % 2) {
        if (tourStep_ == 3) reportNet();
        key(SDL_SCANCODE_ESCAPE);
        if (tourStep_ == 3) {   // the other player goes while the settings are open: they stay open, and the news waits behind them
            key(SDL_SCANCODE_F1);
            closeLink("GONE");
            const bool stays = state_ == Menu && page_ == Settings && !link_;
            key(SDL_SCANCODE_ESCAPE);
            std::printf("settings over a lost lobby: %s\n", stays && page_ == Online && notice_ == "GONE" ? "right" : "WRONG");
            quit_ = true;
            return;
        }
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
            drawAndSnap("/chat.png");
            for (const Said& m : chat_) std::printf("chat %s: %s\n", m.mine ? "sent" : "received", m.text.c_str());
            key(SDL_SCANCODE_ESCAPE);
        }
        if (!tourStep_) {   // the settings, over the lobby
            link_->setReady();
            key(SDL_SCANCODE_F1);
            const bool open = over_ && page_ == Settings && !link_->ready() && !inLobby() && !typing();
            drawAndSnap("/lobby_settings.png");
            key(SDL_SCANCODE_RETURN);
            const bool deeper = page_ == Calibrate;
            key(SDL_SCANCODE_ESCAPE);
            const bool back = over_ && page_ == Settings;
            key(SDL_SCANCODE_ESCAPE);
            std::printf("settings over the lobby: %s\n", open && deeper && back && inLobby() && !link_->ended() ? "right" : "WRONG");
        }
        key(SDL_SCANCODE_DOWN);
        for (int i = 0; i < (tourStep_ ? 3 : 1); ++i) key(SDL_SCANCODE_RIGHT);
        drawAndSnap(tourStep_ ? "/lobby_2.png" : "/lobby_1.png");
        key(SDL_SCANCODE_UP);
        key(SDL_SCANCODE_RETURN);
    }
    ++tourStep_;
}

// Tests: Start at beat 20, then join again from the menu, a number of times.
void Game::restartTest() {
    const int now = state_ == Menu ? 1 : state_ == Lobby && link_->synced() ? 2 : state_ == Playing && tick_ > 960 ? 3 : 0;
    if (!now || now == restartStep_) return;
    const bool over = restartStep_ == 3;
    restartStep_ = now;
    std::printf("%.1f s: step %d, player %d, host %d\n", SDL_GetTicksNS() / 1e9, now, me_ + 1, link_ ? link_->host() : -1);
    std::fflush(stdout);
    if (now == 3) std::printf("beat %.1f as player %d, rival hits %d, easy course %d, restarts left %d\n", tick_ / 48, me_ + 1, net_.count, scene_.clearView(), options_.restarts);
    if (now == 3 && options_.restarts-- == 0) { quit_ = true; return; }
    if (now == 1) { page_ = Lan; choice_[Lan] = options_.restarts % 2 ? 0 : 1; }   // join, host, join...
    if (now == 2 && over) return back();   // from the match to the lobby, and on to the menu
    SDL_Event e{};
    e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    e.gbutton.button = SDL_GAMEPAD_BUTTON_START;
    SDL_PushEvent(&e);
}

// Tests: SIMULATED PLAYER, through the menus: lan-host, lan-join, online-host or online-join.
void Game::pretendTest() {
    static int step = 0;
    const auto open = [&](Page p, int row) { openPage(p); choice_[p] = row; accept(); };
    if (step == 0) {
        pretend_ = true;
        const std::string& h = options_.pretend;
        if (h == "lan-host") open(Lan, 0);
        else if (h == "lan-join") open(Lan, 1);
        else if (h == "online-host") open(Online, 0);
        else open(EnterCode, static_cast<int>(!lastCode_.empty()));
        step = 1;
    } else if (step == 1 && inLobby() && link_->peerReady()) {
        drawAndSnap(("/pretend_" + options_.pretend + ".png").c_str());
        accept();
        step = 2;
    } else if (step == 2 && state_ == Playing && tick_ > 20 * 48) {
        std::printf("%s: in the lobby and on beat 20, %d shots arrived\n", options_.pretend.c_str(), net_.count);
        quit_ = true;
    }
}

// Tests: the controls menu, through the real events of two pretend gamepads. "check" only shows what the settings file brought back.
void Game::controlsTest() {
    static size_t step = 0;
    static Uint64 last = 0;
    static SDL_JoystickID ids[2] = {};
    static int wrong = 0;
    const Uint64 now = SDL_GetTicksNS();
    if (now - last < 120000000) return;   // a step at a time, so that the events arrive in between
    last = now;
    const auto key = [&](SDL_Scancode s) { SDL_Event e{}; e.type = SDL_EVENT_KEY_DOWN; e.key.scancode = s; handle(e); };
    const auto attach = [&](int n) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.vendor_id = n ? 0x054c : 0x045e;
        d.product_id = n ? 0x0ce6 : 0x02ea;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = n ? "DualSense Wireless Controller" : "Xbox One Controller";
        ids[n] = SDL_AttachVirtualJoystick(&d);
    };
    const auto stick = [&](int n) { return SDL_GetJoystickFromID(ids[n]); };
    const auto button = [&](int n, int b, bool down) { SDL_SetJoystickVirtualButton(stick(n), b, down); };
    const auto trigger = [&](int n, Sint16 v) { SDL_SetJoystickVirtualAxis(stick(n), SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, v); };
    const auto check = [&](const char* what, bool ok) { std::printf("%s: %s\n", what, ok ? "right" : "WRONG"); std::fflush(stdout); wrong += !ok; };
    const auto hit = [&](SDL_Scancode s, int who, Button b) {
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.scancode = s;
        int w = -2;
        Button x{};
        return hitOf(e, w, x) && w == who && x == b;
    };
    const auto padHit = [&](int n, int b, int who, Button want) {
        SDL_Event e{};
        e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        e.gbutton.which = ids[n];
        e.gbutton.button = static_cast<Uint8>(b);
        int w = -2;
        Button x{};
        return hitOf(e, w, x) && w == who && x == want;
    };
    const bool again = options_.controls == "check";
    const std::vector<std::function<void()>> steps = {
        [&] { attach(0); attach(1); },
        [&] { check("two gamepads", pads_.size() == 2 && SDL_GetGamepadType(pads_[1]) == SDL_GAMEPAD_TYPE_PS5); if (again) { check("kept", deviceText(0).find("DUALSENSE") == 0 && deviceText(1) == "AUTO" && padOf_[0][0][0] == kRightTrigger && hit(SDL_SCANCODE_Q, 1, Button::A) && hit(SDL_SCANCODE_COMMA, 1, Button::B) && hit(SDL_SCANCODE_X, 1, Button::A)); quit_ = true; } },
        [&] {
            check("automatic", padHit(0, SDL_GAMEPAD_BUTTON_SOUTH, 0, Button::A) && padHit(1, SDL_GAMEPAD_BUTTON_WEST, 1, Button::A) && padHit(1, SDL_GAMEPAD_BUTTON_NORTH, 1, Button::B) && hit(SDL_SCANCODE_Z, 0, Button::A) && hit(SDL_SCANCODE_KP_2, 1, Button::B));
            openPage(Controls);
            choice_[Controls] = 0;
            for (int i = 0; i < 3; ++i) key(SDL_SCANCODE_RIGHT);   // auto, keyboard, Xbox, DualSense
            check("chosen", padHit(1, SDL_GAMEPAD_BUTTON_SOUTH, 0, Button::A) && padHit(0, SDL_GAMEPAD_BUTTON_SOUTH, 1, Button::A) && hit(SDL_SCANCODE_Z, 1, Button::A));   // whoever plays with a gamepad leaves the keys
            drawAndSnap("/controls.png");
            choice_[Controls] = 2;
            key(SDL_SCANCODE_RETURN);
            choice_[Buttons] = 4;
            key(SDL_SCANCODE_RETURN);
            drawAndSnap("/buttons_ask.png");
        },
        [&] { trigger(1, -32768); },
        [&] { trigger(1, 30000); },
        [&] { trigger(1, -32768); check("a trigger", page_ == Buttons && asking_ < 0 && padOf_[0][0][0] == kRightTrigger && padHit(1, kRightTrigger, 0, Button::A) && !padHit(1, SDL_GAMEPAD_BUTTON_SOUTH, 0, Button::A)); },
        [&] { choice_[Buttons] = 6; key(SDL_SCANCODE_RETURN); button(1, SDL_GAMEPAD_BUTTON_NORTH, true); },   // B's first, taken from B's second
        [&] { button(1, SDL_GAMEPAD_BUTTON_NORTH, false); check("two of one shot swapped", padOf_[0][1][0] == SDL_GAMEPAD_BUTTON_NORTH && padOf_[0][1][1] == SDL_GAMEPAD_BUTTON_EAST); },
        [&] {
            choice_[Buttons] = 0; key(SDL_SCANCODE_RETURN); key(SDL_SCANCODE_Q);
            choice_[Buttons] = 2; key(SDL_SCANCODE_RETURN); key(SDL_SCANCODE_COMMA);   // the other player's A: they get X for it
            check("a key of the other player", keyOf_[0][1][0] == SDL_SCANCODE_COMMA && keyOf_[1][0][0] == SDL_SCANCODE_X && keyOf_[0][0][0] == SDL_SCANCODE_Q);
            choice_[Buttons] = 3; key(SDL_SCANCODE_RETURN); key(SDL_SCANCODE_Q);
            check("no shot without a key", keyOf_[0][0][0] == SDL_SCANCODE_Q && !keyOf_[0][1][1]);
            choice_[Buttons] = 0; key(SDL_SCANCODE_RETURN); key(SDL_SCANCODE_F1); check("a key of the game", asking_ == 0); key(SDL_SCANCODE_ESCAPE);
            choice_[Buttons] = 1; key(SDL_SCANCODE_DELETE);
            check("cancelled and cleared", asking_ < 0 && page_ == Buttons && keyOf_[0][0][0] == SDL_SCANCODE_Q && !keyOf_[0][0][1]);
            drawAndSnap("/buttons.png");
        },
        [&] {   // in a match
            Play p;
            p.mode = Mode::Versus;
            solo_ = false;
            begin(p);
        },
        [&] { button(0, SDL_GAMEPAD_BUTTON_SOUTH, true); trigger(1, 30000); },
        [&] { check("still playing", state_ == Playing); button(0, SDL_GAMEPAD_BUTTON_START, true); },
        [&] { check("start leaves", state_ == Menu); SDL_DetachVirtualJoystick(ids[1]); },
        [&] { check("unplugged", pads_.size() == 1 && deviceText(0) == "GAMEPAD NOT CONNECTED" && hit(SDL_SCANCODE_Q, 0, Button::A) && padHit(0, kRightTrigger, 0, Button::A)); attach(1); },
        [&] { check("back again", pads_.size() == 2 && padHit(1, kRightTrigger, 0, Button::A)); std::printf("controls: %d wrong\n", wrong); quit_ = true; }};
    if (step < steps.size() && !quit_) steps[step++]();
}

// Tests: keep a picture of what has just been drawn.
void Game::snap(const char* name) {
    if (options_.snap.empty()) return;
    if (SDL_Surface* p = SDL_RenderReadPixels(r_, nullptr)) {
        SDL_SavePNG(p, (options_.snap + name).c_str());
        SDL_DestroySurface(p);
    }
}

// Tests: record all the clips from the pretend microphone, one after the other, and quit.
void Game::recordingTest() {
    if (!recording()) {
        if (testRecorded_) std::printf("%s: %s, %zu samples\n", kClipFiles[testRecorded_ - 1], notice_.c_str(), own_[testRecorded_ - 1].size());
        std::fflush(stdout);
        if (testRecorded_ == kClips) { drawAndSnap("/voices.png"); quit_ = true; }
        else startRecording(testRecorded_++);
    }
    if (recording() && recordingSlow() && !rec_.snapped && SDL_GetTicksNS() - rec_.began > 2650000000ull) {
        drawAndSnap("/recording.png");
        rec_.snapped = true;
    }
}

// Tests: keep a picture of the lobby and of the result screen of a network game.
void Game::snapshot() {
    if (state_ == Lobby && online_ && !link_->connected() && !code_.empty() && SDL_GetTicksNS() - roleSince_ > 6000000000ull)
        snap(link_->host() ? "/online_host.png" : "/online_guest.png");
    const bool lobbyDone = state_ == Lobby && link_->synced() && !link_->ready(), end = state_ == Results;
    if (!lobbyDone && !end) return;
    snap(end ? "/net_result.png" : "/net_lobby.png");
    if (end) quit_ = true;
    else accept();
}

// Draw chosen moments to PNG without a window or sound.
int Game::shots(SDL_Surface* target) {
    offsetMs_ = options_.offsets[0];
    pictureMs_ = options_.offsets[1];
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

void Game::showMenuShot(SDL_Surface* target) {
    idle();
    scene_.reset(Mode::CoopEasy, 1);   // the same clouds every time, so that two versions can be compared
    for (int i = 0; i < 400; ++i) scene_.update(-200 + i, 1 / 60.0, *idleMatch_);
    state_ = Menu;
    for (int i = 0; i < kPages; ++i) {
        page_ = static_cast<Page>(i);
        choice_[i] = i == Couch ? 5 : i == Single ? 3 : 0;
        for (int k = 0; k < (i == ModePage ? 2 * kOnlineModes : 1); ++k) {   // every mode, alone and for two
            pick_ = k / 2;
            solo_ = k % 2 == 0;
            render();
            SDL_RenderPresent(r_);
            SDL_SavePNG(target, (i == ModePage ? text("%s/menu_mode_%02d.png", options_.shots.c_str(), k) : text("%s/menu_%d.png", options_.shots.c_str(), i)).c_str());
        }
    }
}
