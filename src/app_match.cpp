// SPDX-License-Identifier: GPL-3.0-or-later
// A match: from the presses to the sounds, and everything written over the picture while it runs.
#include "app.h"

namespace {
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
}  // namespace

void Game::begin(const Play& p, bool withSound) {
    twin_.reset();
    if (withSound) sound_.setSpeed(1);
    if (p.twin) return beginTwin(p, withSound);
    play_ = p;
    mode_ = p.mode;
    me_ = p.me;
    cpu_.clear();
    const bool test = options_.autoplay || !options_.shots.empty();
    const unsigned seed = options_.shots.empty() ? static_cast<unsigned>(SDL_GetTicksNS() / 1000) : 7u;
    if (p.cpu) {
        const double ahead = (p.rising && mode_ != Mode::Copycat ? 9 : 6) + std::max(0.0, (pictureMs_ - offsetMs_) / 1000.0 / song_.secondsPerTick * (p.rising ? 1.5 : 1));   // its hits must be there when the picture gets to them
        cpu_.emplace_back(1 - me_, seed, 0.0, ahead);
        cpu_.back().setLevel(!duel(mode_) ? Level::Perfect : static_cast<Level>(test ? options_.level : level_));   // as a partner it never misses
        if (test) cpu_.emplace_back(me_, seed + 1, 0.0, ahead);   // a stand-in for the person
    }
    if (test && !p.cpu && mode_ == Mode::Copycat)   // a fixed list of presses cannot copy
        for (int who = 0; who < 2; ++who) cpu_.emplace_back(who, seed + who, 0.0, 6).setLevel(static_cast<Level>(options_.level));
    match_ = std::make_unique<Match>(song_, mode_, test ? 1 : static_cast<int>(SDL_GetTicksNS() / 1000 % 2), p.missLimit, p.rising);
    match_->setPunishing(p.punishing);
    match_->setSabotage(p.sabotage && p.me >= 0);   // not on one screen for two: it would hit both
    if (p.cpu) match_->setMeterFull(1 - me_, Match::kCpuMeterFull[test ? options_.level : level_]);
    announced_ = 0;
    scene_.reset(mode_, seed, p.easyCourse);
    theirs_ = {};
    setVoices();
    note_[0] = note_[1] = {};
    bursts_[0] = bursts_[1] = {};
    bot_ = botPresses(song_, mode_, options_.shiftMs / 1000 / song_.secondsPerTick, options_.dropP1, options_.dropP2, p.missLimit > 0);
    if (p.cpu) bot_.clear();
    nextBot_ = 0;
    shownRally_ = 0;
    rallyTick_ = -1e9;
    wrongAt_ = -1e9;
    copied_ = {};
    tick_ = kStart;
    nextTick_ = song_.musicStart;
    if (withSound) sound_.start(kStart, match_->missLimit() > 0, match_->tempo().rising);
    writing_ = false;
    voiceSent_ = voiceGot_ = 0;
    state_ = Playing;
}

void Game::flush() {
    for (const Outcome& o : match_->takeOutcomes())
        if (link_) link_->send(o, SDL_GetTicksNS());
    for (SoundRequest s : match_->takeSounds()) {
        const int clip = clipOf(s.plane, s.own == Own::Fast ? kFastClip : kSlowClip);
        if (s.own != Own::None && ownVoice(s.who, clip)) {
            if (s.own == Own::SlowRest) continue;
            s.sound = voiceId(s.who, clip);
            sayOwn(s.who, clip, s.tick);
        }
        sound_.play(s);
        if (options_.sounds) std::printf("beat %.2f: sound %d for beat %.2f\n", sound_.tickAt(SDL_GetTicksNS()) / 48, s.sound, s.tick / 48);
    }
    for (const Event& e : match_->takeEvents()) {
        if (e.type == Event::Judged) {
            note_[e.who] = {e.judge, e.error, std::max(tick_, e.tick)};
            if (mode_ == Mode::CoopTraining && (e.judge == Judge::Near || e.judge == Judge::Miss)) burstDots(e);
            if ((e.judge == Judge::Near || e.judge == Judge::Miss) && ownVoice(e.by, clipOf(e.who, kMissClip))) {   // on top of the miss sound
                sound_.play({voiceId(e.by, clipOf(e.who, kMissClip)), e.tick, 1});
                sayOwn(e.by, clipOf(e.who, kMissClip), e.tick);
            }
        }
        if (options_.early && (e.type == Event::Early || (e.type == Event::Judged && e.judge == Judge::Miss))) std::printf("%s player %d at beat %.3f, frame %.3f, due %.3f\n", e.type == Event::Early ? "EARLY" : "MISS", e.who + 1, e.tick / 48, tick_ / 48, match_->due(e.who) / 48);
        if (e.type == Event::Early) note_[e.who] = {Judge::Miss, 0, std::max(tick_, e.tick), true};
        if (e.type == Event::Wrong) {   // copycat: after its "miss", say what it was
            note_[e.who] = {Judge::Miss, 0, std::max(tick_, e.tick), false, true};
            wrongAt_ = std::max(tick_, e.tick);
            wrongWho_ = e.by;
            wrongShot_ = e.shot;
        }
        if (mode_ == Mode::Copycat && e.type == Event::Hit)   // name it as it is played; the list as a whole is never shown
            copied_ = {std::max(tick_, e.tick), e.shot, static_cast<int>(match_->listStep() ? match_->listStep() : match_->listLength())};
        scene_.event(e);
    }
    for (; announced_ < match_->attacks().size(); ++announced_) {   // the same lines on both PCs
        const Attack& a = match_->attacks()[announced_];
        const std::string line = text("sabotage %s on player %d, beat %.0f to %.0f", kSabotageNames[static_cast<int>(a.kind)], a.victim + 1, a.start / 48, a.end / 48);
        if (link_) logNet(line);
        if (options_.autoplay || options_.lanCpu || !options_.shots.empty()) { std::printf("%s\n", line.c_str()); std::fflush(stdout); }
    }
}

// Only what was done to the person at this PC.
Veil Game::veil() const {
    Veil v;
    if (state_ != Playing || !match_->sabotage()) return v;
    v.clouds = match_->strength(me_, Sabotage::Clouds, tick_);
    v.night = match_->strength(me_, Sabotage::Night, tick_);
    v.flip = match_->strength(me_, Sabotage::UpsideDown, tick_);
    return v;
}

void Game::sabotageSigns() {
    for (int i = 0; i < 2; ++i)   // the meters, under the misses
        for (int k = 0; k < match_->meterFull(i); ++k) {
            const float x = i ? 401.0f - 12 * (match_->meterFull(i) - 1 - k) : -401.0f + 12 * k;
            disc(x, -188, 5, 5, {10, 24, 48, 200});
            disc(x, -188, 3.5f, 3.5f, k < match_->meter(i) ? kYellow : SDL_Color{90, 105, 130, 200});
        }
    if (state_ != Playing) return;
    for (int who = 0; who < 2; ++who) {
        const Attack* a = match_->warningOn(who, tick_);
        if (!a) continue;
        const char* kind = kSabotageNames[static_cast<int>(a->kind)];
        if (who == me_) label(0, -100, 2.4f, text("SABOTAGE: %s", kind), kYellow);
        else label(0, -76, 1.3f, text("%s: %s", link_ ? "RIVAL" : "CPU", kind), kGrey);
    }
}

void Game::press(int who, Button b, double tick) {
    if (state_ != Playing) return;
    if (me_ >= 0) who = me_;   // one person at this PC: every control is theirs
    if (who < 0) return;
    if (computerHere()) return;
    if (twin_) {
        twin_->press(who, b, tick - offsetTicks(tick));
        return flushTwin();
    }
    match_->press(who, b, tick - offsetTicks(tick));
    flush();
}

// One tick a beat, a higher one on the first beat of the bar.
void Game::metronome() {
    if (!metronome_) return;
    for (; nextTick_ <= tick_ + 24 * match_->tempo().speed(tick_) && !match_->finished(); nextTick_ += 48) {
        if (!match_->missLimit() && nextTick_ > song_.endTick) return;
        if (nextTick_ < tick_ - 12) continue;
        const long long beat = std::llround(nextTick_ / 48);
        sound_.play({(beat % 4 + 4) % 4 == 0 ? Sound::kTickHigh : Sound::kTickLow, nextTick_, 1});
    }
}

void Game::step(double tick, double seconds) {
    if (twin_) return stepTwin(tick, seconds);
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
    sound_.musicLevel(me_ < 0 ? 1.0f : 1 - match_->strength(me_, Sabotage::Silence, tick_));
    scene_.update(shown(tick_), seconds * match_->speed(), *match_);   // the scenery and the players keep to the song's speed
    if (match_->finished() && state_ == Playing) {
        state_ = Results;
        sound_.musicLevel(1);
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
void Game::burstDots(const Event& e) {
    for (const Exchange& x : song_.exchanges) {
        if ((e.who ? x.hit : x.answer) != e.due) continue;
        bursts_[e.who] = {tick_, e.due - shown(tick_), x.shot, false};
        if (e.who == 1) bursts_[0] = {tick_, x.answer - shown(tick_), x.shot, true};
    }
}

void Game::drawBurst(const Burst& b, float x, float y) {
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

// The target and what comes to it, each with a line down its middle: the moment to press is when the two lines are one.
void Game::cueRing(float x, float y, float beat, float size) {
    disc(x, y, (21 + 2 * beat) * size, (21 + 2 * beat) * size, {255, 255, 255, 230});
    disc(x, y, 18 * size, 18 * size, {10, 24, 48, 255});
    box(x, y - 27 * size, 2.5f * size, 54 * size, kWhite);
}

void Game::cueDot(float x, float y, SDL_Color c, float size) {
    disc(x, y, 16 * size, 16 * size, {0, 0, 0, 255});
    disc(x, y, 14 * size, 14 * size, c);
    box(x, y - 20 * size, 2.5f * size, 40 * size, {0, 0, 0, 255});
}

// What a player must hit next: a dot reaches the ring on the beat. Either button will do.
void Game::cueLane(int who) {   // co-op: Easy shows player 2's, Training both
    const float x0 = who ? 150.0f : -372.0f, y0 = 192, perTick = 1.25f;
    panel(x0 - 34, y0 - 44, 290, 74, 170);
    const bool training = mode_ == Mode::CoopTraining;
    const Burst& burst = bursts_[who];
    const bool told = training && (tick_ - burst.tick) * song_.secondsPerTick < 1.2;
    if (told) label(x0 + 111, y0 - 35, 1.2f, burst.cancelled ? "PLAYER 2 MISSED" : "MISSED!", kWhite);
    else label(x0 + 111, y0 - 35, 1.0f, laneOwner(who) + (training ? ": PRESS A OR B" : ": NEXT SHOTS"), !training ? kWhite : who ? kBlue : kRed);
    const double at = shown(tick_);
    cueRing(x0, y0, static_cast<float>(1 - std::fmod(at + 4800, 48.0) / 48));
    for (size_t i = song_.exchanges.size(), first = who ? match_->nextForPlayer2() : match_->nextForPlayer1(); i-- > first;) {
        const Exchange& e = song_.exchanges[i];
        const float x = x0 + static_cast<float>((who ? e.hit : e.answer) - at) * perTick;
        if (x > x0 + 236 || x < x0 - 16) continue;
        cueDot(x, y0, e.shot == Shot::Fast ? kYellow : kBlue);
    }
    if (training) drawBurst(burst, x0 + static_cast<float>(burst.ahead) * perTick, y0);
}

void Game::hud() {
    for (int i = 0; i < 2; ++i) {
        const float x = i ? 300.0f : -300.0f;
        const double age = (tick_ - note_[i].tick) * song_.secondsPerTick;
        if (age >= 0 && age < 0.6) {
            SDL_Color c = note_[i].early ? kRed : judgeColour(note_[i].judge);
            c.a = static_cast<Uint8>(255 * std::min(1.0, (0.6 - age) * 5));
            label(x, -140 - 10 * static_cast<float>(age), 1.8f, note_[i].early ? "TOO EARLY!" : note_[i].wrong ? "WRONG!" : judgeText(note_[i].judge, note_[i].error), c);
        }
        if (duel(mode_)) {
            label(i ? 405.0f : -405.0f, -205, 1.8f, match_->missLimit() ? text("%s MISSES: %d / %d", name(i), match_->misses(i), match_->missLimit()) : text("%s MISSES: %d", name(i), match_->misses(i)), match_->misses(i) ? kRed : kWhite, i ? 1 : -1);
        }
    }
    if (state_ == Playing) {
        // Easy: only Forthington's shots, on every screen. Against or with the computer: your own.
        for (int who = 0; who < 2; ++who)
            if (mode_ == Mode::CoopTraining || (mode_ == Mode::CoopEasy && who == (me_ < 0 || link_ ? 1 : me_))) cueLane(who);
    }
    if (match_->sabotage()) sabotageSigns();
    if (link_ && online_) voiceSigns(-405, 405, 221);
    else if (link_ && friendMuted_) label(405, 221, 1.0f, "FRIEND: MUTED (F3)", kGrey, 1);   // a LAN has no voice chat, but own voices
    if (link_ && net_.count && state_ == Playing)
        label(0, 221, 1.0f, text("SHOTS ARRIVE AFTER %.0f ms", net_.sum / net_.count), kGrey);
    if (match_->tempo().rising) {
        const double since = (tick_ - Tempo::kFrom) / Tempo::kEvery;   // lights up for a beat when it changes
        const bool changed = since >= 0 && since < 10 && std::fmod(since, 1.0) < 1.5 / 16;
        label(0, -205, changed ? 2.4f : 1.8f, text("SPEED %.0f%%", match_->speed() * 100), changed ? kYellow : kWhite);
    }
    if (mode_ == Mode::Copycat && state_ == Playing) copycatSigns();
    else if (match_->missLimit() && state_ == Playing) {
        const int rally = match_->rally();
        if (rally != shownRally_) { shownRally_ = rally; rallyTick_ = tick_; }
        const float pop = static_cast<float>(std::clamp(1 - (tick_ - rallyTick_) / 12, 0.0, 1.0));   // a little bigger for a moment
        box(0, 158, rally > 99 ? 270.0f : 200.0f, 52, {10, 24, 48, 170});
        label(0, 175, 2.4f + 0.5f * pop, text("RALLY %d", rally), rally ? kYellow : kWhite);
        label(0, 198, 1.3f, text("TOTAL HITS %d", match_->totalHits()), kWhite);
    }
    if (mode_ == Mode::Versus && match_->server() >= 0 && state_ == Playing) {
        const double left = (match_->serveDue() - shown(tick_)) / 48;
        label(0, -175, 2, me_ < 0 ? (match_->server() ? "PLAYER 2 SERVES" : "PLAYER 1 SERVES") : match_->server() == me_ ? "YOU SERVE" : link_ ? "RIVAL SERVES" : "CPU SERVES", kWhite);
        if (left > 0 && left <= 3) label(0, -140, 5, text("%d", 4 - static_cast<int>(std::ceil(left))), kYellow);
    }
}

// Two people at one screen: the colour of their plane. Else green is you.
SDL_Color Game::turnColour(int who) const {
    return me_ < 0 ? (who ? SDL_Color{40, 130, 255, 255} : SDL_Color{240, 50, 40, 255}) : who == me_ ? SDL_Color{40, 190, 70, 255} : SDL_Color{95, 100, 115, 255};
}

// Whose turn it is: a frame in their colour all through it, and a banner with the count before it. The list itself is never shown.
void Game::copycatSigns() {
    const int who = match_->turn();
    const bool mine = me_ < 0 || who == me_;
    const SDL_Color colour = turnColour(who);
    const std::string player = me_ < 0 ? text("PLAYER %d", who + 1) : mine ? "YOU" : link_ ? "RIVAL" : "CPU";
    const float w = scene_.view().w / scene_.viewScale(), h = scene_.view().h / scene_.viewScale(), edge = 9;
    box(0, -h / 2, w, edge, colour);
    box(0, h / 2 - edge, w, edge, colour);
    box(-(w - edge) / 2, -h / 2, edge, h, colour);
    box((w - edge) / 2, -h / 2, edge, h, colour);

    const int length = static_cast<int>(match_->listLength()), step = static_cast<int>(match_->listStep());
    if (match_->server() >= 0) {
        const double left = (match_->serveDue() - shown(tick_)) / 48;
        box(0, -186, w, 104, {colour.r, colour.g, colour.b, 225});
        const bool again = match_->retrying();
        label(0, -160, 4.5f, me_ >= 0 && mine ? (again ? "TRY AGAIN!" : "YOUR TURN!") : player + (again ? " TRIES AGAIN" : "'S TURN"), kWhite);
        if (left > 0 && left <= 4) label(0, -112, 5, text("%d", 5 - static_cast<int>(std::ceil(left))), kYellow);
        else if (again) label(0, -112, 2, text("MISS %d OF %d: SAME LIST FROM THE START", match_->misses(who), match_->missLimit()), kWhite);
        else label(0, -112, 2, mine ? "YOU FLY BOTH PLANES" : "WATCH AND REMEMBER", kWhite);
    } else {
        const std::string sign = mine && me_ >= 0 ? "YOUR TURN: YOU FLY BOTH PLANES" : me_ < 0 ? player + " FLIES BOTH PLANES" : player + "'S TURN: WATCH AND REMEMBER";
        box(0, -186, 16 * static_cast<float>(sign.size()) + 30, 28, colour);
        label(0, -172, 2, sign, kWhite);
    }
    box(0, 148, 390, 62, {10, 24, 48, 190});
    const bool add = match_->adding();
    std::string sign = !length ? "START WITH ANY SHOT" : add ? "NOW ADD ANY SHOT" : match_->server() >= 0 ? text("REPEAT %d, THEN ADD 1", length) : text("REPEAT %d OF %d", step + 1, length);
    if (!mine) sign = !length ? "STARTS THE LIST" : add ? "ADDS A SHOT" : match_->server() >= 0 ? text("REPEATS %d, ADDS 1", length) : text("REPEATS %d OF %d", step + 1, length);
    label(0, 167, 2, sign, !mine ? kWhite : add ? kGreen : kYellow);
    label(0, 196, 1.3f, text("BEST LIST %d", match_->bestList()), kWhite);
    if (tick_ >= copied_.tick && tick_ - copied_.tick < 44) {
        box(0, 98, 250, 40, {10, 24, 48, 215});
        label(0, 118, 3, text("%d: %s", copied_.number, copied_.shot == Shot::Fast ? "FAST" : "SLOW"), copied_.shot == Shot::Fast ? kYellow : kBlue);
    }
    if ((tick_ - wrongAt_) * song_.secondsPerTick < 2.0) {   // which shot would have been right
        const std::string by = me_ < 0 ? text("P%d: ", wrongWho_ + 1) : wrongWho_ == me_ ? "" : link_ ? "RIVAL: " : "CPU: ";
        box(0, -84, 590, 32, {10, 24, 48, 215});
        label(0, -68, 2.4f, by + (wrongShot_ == Shot::Fast ? "WRONG! IT WAS FAST (A)" : "WRONG! IT WAS SLOW (B)"), wrongShot_ == Shot::Fast ? kYellow : kBlue);
    }
}

void Game::results() {
    panel(-230, -140, 460, 260, 215);
    if (duel(mode_)) {
        const int w = match_->winner();
        label(0, -95, 4, w < 0 ? "DRAW!" : me_ < 0 ? (w ? "PLAYER 2 WINS!" : "PLAYER 1 WINS!") : w == me_ ? "YOU WIN!" : link_ ? "RIVAL WINS!" : "CPU WINS!", kYellow);
        label(0, -30, 1.4f, me_ < 0 ? text("Misses: player 1 %d, player 2 %d", match_->misses(0), match_->misses(1))
                                    : text("Misses: %s %d, you %d", link_ ? "rival" : "CPU", match_->misses(1 - me_), match_->misses(me_)), kWhite);
        const char* kind = mode_ == Mode::Copycat ? "COPYCAT" : "CHALLENGE";
        if (match_->missLimit()) label(0, 0, 1.2f, match_->tempo().rising ? text("%s: out after %d, at speed %.0f%%", kind, match_->missLimit(), endSpeed_ * 100) : text("%s: out after %d", kind, match_->missLimit()), kGrey);
        if (mode_ == Mode::Copycat) label(0, 19, 1.4f, text("BEST LIST %d     TOTAL HITS %d", match_->bestList(), match_->totalHits()), kYellow);
        else if (match_->missLimit()) label(0, 19, 1.4f, text("BEST RALLY %d     TOTAL HITS %d", match_->bestRally(), match_->totalHits()), kYellow);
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
    if (link_ && duel(mode_)) label(0, 38, 1.1f, "HIDE DELAY: " + hideText() + (online_ ? "" : "  (UP / DOWN)"), kGrey);
    if (link_ && link_->delayMs()) label(0, 78, 1.1f, text("PRETEND DELAY: %d ms EACH WAY  (in SETTINGS)", link_->delayMs()), kYellow);
    if (unread_) label(0, 78, 1.2f, unread_ == 1 ? "NEW MESSAGE IN THE LOBBY" : text("%d NEW MESSAGES IN THE LOBBY", unread_), kYellow);
    label(0, 98, 1.2f, link_ && link_->ready() ? (online_ ? "WAITING FOR THE OTHER PLAYER    ESC: LOBBY" : "WAITING FOR THE OTHER PLAYER    ESC: LEAVE") : online_ ? "ENTER: PLAY AGAIN    ESC: LOBBY" : "ENTER: PLAY AGAIN    ESC: MENU", kWhite);
}

void Game::report() const {
    if (twin_) return reportTwin();
    std::printf("result: %.2f%%  player 1: %d perfect %d good %d near %d missed  player 2: %d perfect %d good %d near %d missed  misses %d-%d\n",
                match_->accuracy(), match_->tally(0).perfect, match_->tally(0).good, match_->tally(0).nearly, match_->tally(0).missed,
                match_->tally(1).perfect, match_->tally(1).good, match_->tally(1).nearly, match_->tally(1).missed,
                match_->misses(0), match_->misses(1));
    if (match_->missLimit()) std::printf("best rally %d, total hits %d\n", match_->bestRally(), match_->totalHits());
    if (mode_ == Mode::Copycat) std::printf("best list %d\n", match_->bestList());
    if (link_) std::printf("HIDE DELAY: %s\n", hideText().c_str());
    std::fflush(stdout);
}
