// SPDX-License-Identifier: GPL-3.0-or-later
// A match with two shuttles (twin.h): the parts of Game that differ from app_match.cpp.
#include "app.h"

namespace {
const SDL_Color kShuttleColour[2] = {{255, 60, 40, 255}, {40, 130, 255, 255}};
const char* const kShuttleName[2] = {"RED", "BLUE"};
}

void Game::beginTwin(const Play& p, bool withSound) {
    play_ = p;
    mode_ = Mode::Versus;
    me_ = p.me;
    cpu_.clear();
    twinCpu_.clear();
    const bool test = options_.autoplay || !options_.shots.empty();
    const unsigned seed = options_.shots.empty() ? static_cast<unsigned>(SDL_GetTicksNS() / 1000) : 7u;
    const Level level = static_cast<Level>(test ? options_.level : level_);
    for (int who = 0; who < 2; ++who)
        if (test || (p.cpu && who != me_)) twinCpu_.emplace_back(who, seed + who, level);   // a test has nobody at the keys
    const double speed = (test ? options_.speed : trialSpeed_) / 100.0;
    // match_ is never played here: the scenery, the metronome and the delay setting ask it about the song and its speed.
    match_ = std::make_unique<Match>(song_, Mode::Versus, 1);
    match_->setSpeed(speed);
    twin_ = std::make_unique<Twin>(song_, test ? 1 : static_cast<int>(SDL_GetTicksNS() / 1000 % 2), speed);
    scene_.reset(Mode::Versus, seed, p.easyCourse);
    scene_.setPair(true);
    note_[0] = note_[1] = {};
    bot_.clear();
    nextBot_ = 0;
    tick_ = kStart;
    nextTick_ = song_.musicStart;
    if (withSound) {
        sound_.setSpeed(speed, options_.data + text("/music_%d.wav", static_cast<int>(std::lround(speed * 100))));
        sound_.start(kStart);
    }
    writing_ = false;
    state_ = Playing;
}

void Game::flushTwin() {
    for (const Outcome& o : twin_->takeOutcomes()) if (link_) link_->send(o, SDL_GetTicksNS());
    for (const SoundRequest& s : twin_->takeSounds()) {
        sound_.play(s);
        if (options_.sounds) std::printf("beat %.2f: sound %d for beat %.2f\n", tick_ / 48, s.sound, s.tick / 48);
    }
    for (const Event& e : twin_->takeEvents()) {
        if (e.type == Event::Judged) note_[e.who] = {e.judge, e.error, std::max(tick_, e.tick)};
        scene_.event(e);
    }
}

void Game::stepTwin(double tick, double seconds) {
    tick_ = std::max(tick_, tick);
    metronome();
    if (!link_) for (TwinCpu& c : twinCpu_) c.update(*twin_, tick_, song_.endTick);
    twin_->grace = 3 + std::max(0.0, offsetTicks(tick_));
    twin_->update(tick_);
    flushTwin();
    scene_.update(shown(tick_), seconds * match_->speed(), *match_);
    if (twin_->finished() && state_ == Playing) {
        state_ = Results;
        if (link_) endNetRound();
    }
}

void Game::reportTwin() const {
    std::printf("two shuttles at %.0f%%: total hits %d  misses %d-%d\n", match_->speed() * 100, twin_->totalHits(), twin_->misses(0), twin_->misses(1));
    std::fflush(stdout);
}

void Game::twinScreen() {
    // A trail of dots in the shuttle's colour behind each one; the shuttle itself is tinted by the scene.
    if (state_ == Playing)
        for (int i = 0; i < 2; ++i)
            for (int k = 9; k >= 1; --k) {
                SDL_FPoint p;
                float size = 1;
                if (!scene_.shuttleSpot(i, shown(tick_) - 2.2 * k, p, size)) continue;
                SDL_Color c = kShuttleColour[i];
                c.a = static_cast<Uint8>(230 - 20 * k);
                const float r = (9.5f - 0.7f * k) * std::max(0.7f, size);
                disc(p.x, p.y, r, r, c);
            }
    for (int i = 0; i < 2; ++i) {
        const float x = i ? 300.0f : -300.0f;
        const double age = (tick_ - note_[i].tick) * song_.secondsPerTick / match_->speed();
        if (age >= 0 && age < 0.6)
            label(x, -140, 1.8f, note_[i].judge == Judge::Perfect ? "PERFECT" : note_[i].judge == Judge::Good ? "GOOD" : note_[i].judge == Judge::Near ? (note_[i].error < 0 ? "TOO EARLY" : "TOO LATE") : "MISS",
                  note_[i].judge == Judge::Perfect ? kYellow : note_[i].judge == Judge::Good ? kGreen : kRed);
        label(i ? 405.0f : -405.0f, -205, 1.8f, text("%s MISSES: %d", name(i), twin_->misses(i)), twin_->misses(i) ? kRed : kWhite, i ? 1 : -1);
    }
    if (link_ && room_) voiceSigns(-405, 405, 221);
    const auto player = [this](int who) -> std::string {
        return me_ < 0 ? text("PLAYER %d", who + 1) : who == me_ ? "YOU" : link_ ? "RIVAL" : "CPU";
    };
    if (state_ == Results) {
        panel(-230, -110, 460, 200, 215);
        const int w = twin_->winner();
        label(0, -65, 4, w < 0 ? "DRAW!" : me_ < 0 ? text("PLAYER %d WINS!", w + 1) : w == me_ ? "YOU WIN!" : link_ ? "RIVAL WINS!" : "CPU WINS!", kYellow);
        label(0, -10, 1.4f, text("Misses: %s %d, %s %d", player(0).c_str(), twin_->misses(0), player(1).c_str(), twin_->misses(1)), kWhite);
        label(0, 20, 1.4f, link_ ? text("TWO SHUTTLES: %d hits", twin_->totalHits()) : text("TWO SHUTTLES at %.0f%%: %d hits", match_->speed() * 100, twin_->totalHits()), kGrey);
        if (link_) label(0, 42, 1.1f, text("Their shots came %.0f ms after the hit (at most %.0f)", net_.count ? net_.sum / net_.count : 0.0, net_.worst), kGrey);
        if (unread_) label(0, 80, 1.2f, unread_ == 1 ? "NEW MESSAGE IN THE LOBBY" : text("%d NEW MESSAGES IN THE LOBBY", unread_), kYellow);
        label(0, 65, 1.2f, link_ && link_->ready() ? "WAITING FOR THE OTHER PLAYER    ESC: LOBBY" : link_ ? "ENTER: PLAY AGAIN    ESC: LOBBY" : "ENTER: PLAY AGAIN    ESC: MENU", kWhite);
        return;
    }
    for (int i = 0; i < 2; ++i) {
        const Twin::Ball& b = twin_->ball(i);
        if (!b.alive || !b.serve) continue;
        const bool joining = twin_->ball(1 - i).alive;
        const std::string who = player(b.target) + (me_ >= 0 && b.target == me_ ? " SERVE " : " SERVES ");
        label(0, -176, 2, who + kShuttleName[i], kShuttleColour[i]);
        const double left = (b.due - shown(tick_)) / 48;
        if (left > 0 && left <= 3) label(0, -150, joining ? 3.0f : 5.0f, text("%d", 4 - static_cast<int>(std::ceil(left))), kYellow);
    }
    for (int who = 0; who < 2; ++who)
        if (twin_->doubled(who) && (me_ < 0 || who == me_)) {
            const float x = who ? 200.0f : -200.0f;
            box(x, -116, 290, 62, {10, 24, 48, 215});
            label(x, -96, 3.5f, "DOUBLE!", kYellow);
            label(x, -68, 1.1f, "A: RED FAST     B: BLUE FAST", kWhite);
        }
    const bool one = twin_->ball(0).alive != twin_->ball(1).alive;
    const int missing = twin_->ball(0).alive ? 1 : 0;
    if (one && twin_->run() < Twin::kJoinAfter)
        label(0, 196, 1.3f, text("%s JOINS AFTER %d MORE GOOD HITS", kShuttleName[missing], std::max(1, Twin::kJoinAfter - twin_->run())), kShuttleColour[missing]);
    label(0, 214, 1.0f, "A = FAST (1 beat)     B = SLOW (2 beats)", kWhite);
}
