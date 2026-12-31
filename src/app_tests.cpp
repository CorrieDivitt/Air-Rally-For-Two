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
    const bool there = inOnlineLobby() && !link_->ready() && !computerHere() && SDL_GetTicksNS() > readyAt_ + 1500000000ull;
    const bool playing = state_ == Playing && tick_ > 6 * 48;
    if (tourStep_ % 2 ? !playing : !there) return;
    const auto key = [&](SDL_Scancode s) { SDL_Event e{}; e.type = SDL_EVENT_KEY_DOWN; e.key.scancode = s; handle(e); };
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
            drawAndSnap("/chat.png");
            for (const Said& m : chat_) std::printf("chat %s: %s\n", m.mine ? "sent" : "received", m.text.c_str());
            key(SDL_SCANCODE_ESCAPE);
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
        render();
        SDL_RenderPresent(r_);
        SDL_SavePNG(target, text("%s/menu_%d.png", options_.shots.c_str(), i).c_str());
    }
}
