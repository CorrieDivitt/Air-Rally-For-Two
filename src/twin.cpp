// SPDX-License-Identifier: GPL-3.0-or-later
#include "twin.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr int kSwingSound = 714, kMissSound = 227;   // as in game.cpp
}

Twin::Twin(const Song& song, int firstServer, double speed) : song_(song), speed_(speed), lastHit_(song.endTick - 2 * kBeat) {
    serve(0, firstServer, song.exchanges.front().hit);
}

int Twin::row(double tick) const { return std::max(3, song_.distanceAt(tick)); }   // as in Competitive

bool Twin::doubled(int who) const {
    const Ball &a = balls_[0], &b = balls_[1];
    return a.alive && b.alive && a.target == who && b.target == who && std::abs(a.due - b.due) < 0.5;
}

Judge Twin::judge(int who, double due, double tick) const {
    const Rule& r = song_.rules[row(due)];
    double outerEarly = r.window[0], early = r.window[1], late = r.window[2], outerLate = r.window[3];
    if (tick < strayUntil_[who]) { early = -1; late = 1; outerEarly = -4; outerLate = 4; }
    const double e = tick - due;
    if (e < outerEarly || e > outerLate) return Judge::Void;
    if (e < early || e > late) return Judge::Near;
    const double middle = (r.window[1] + r.window[2]) / 2, quarter = (r.window[2] - r.window[1]) / 4;
    return std::abs(e - middle) <= quarter ? Judge::Perfect : Judge::Good;
}

void Twin::serve(int i, int who, double due) {
    if (due > lastHit_) return;   // the song is nearly over
    balls_[i] = {true, true, false, who, due};
    for (int k = 0; k < 3; ++k) {
        const double at = due - (3 - k) * kBeat - kBeat / 2;
        sound(song_.rules[row(at)].count[k], at);
        events_.push_back({Event::Talk, at + 12, 1});
    }
}

// The missing shuttle is tossed four beats on, by the player the other one would be flying away from if every shot until
// then were fast: so that the two cross. Slow shots on the way only turn it into a double or back.
void Twin::join(double from) {
    const int gone = balls_[0].alive ? 1 : 0;
    const Ball& other = balls_[1 - gone];
    if (balls_[gone].alive || !other.alive) return;
    const double due = from + kServeDelay;
    const long long beats = std::llround((due - other.due) / kBeat);
    const int there = beats % 2 == 0 ? other.target : 1 - other.target;
    serve(gone, 1 - there, due);
}

void Twin::press(int who, Button button, double tick) {
    if (finished_) return;
    double due = 1e18;
    for (const Ball& b : balls_)
        if (b.alive && b.target == who && b.due < due && judge(who, b.due, tick) != Judge::Void) due = b.due;
    if (due == 1e18) {
        strayUntil_[who] = tick + kBeat;
        sound(kSwingSound, tick);
        events_.push_back({Event::Whiff, tick, who});
        return;
    }
    const Judge j = judge(who, due, tick);
    if (j == Judge::Near) fail(who, j, due, tick);
    else hit(who, button, j, due, tick);
}

void Twin::hit(int who, Button button, Judge j, double due, double tick) {
    const bool both = doubled(who);
    const Rule& r = song_.rules[row(due)];
    if (who == 0) sound(kSwingSound, tick);
    events_.push_back({Event::Judged, tick, who, Shot::Fast, j, due, tick - due});
    for (int i = 0; i < 2; ++i) {
        Ball& ball = balls_[i];
        if (!ball.alive || ball.target != who || std::abs(ball.due - due) > 0.5) continue;
        // A alone: fast. A on a double: red fast, blue slow. B the other way round.
        const bool slow = both ? (i == 0) == (button == Button::B) : button == Button::B;
        const Shot shot = slow ? Shot::Slow : Shot::Fast;
        const double next = due + (slow ? 2 : 1) * kBeat;
        Tally& t = tally_[who];
        ++(j == Judge::Perfect ? t.perfect : t.good);
        ++hits_;
        ++run_;
        const double at = tick < due ? tick + (due - tick) * song_.earlySoundDelay : tick;
        sound(who == 0 ? r.playerSound[slow] : r.cpuSound[slow], at);
        if (slow) {   // only the slow shot is called: "bum" on the hit, a beat later, and on the answer
            sound(r.change * 10 + 1, tick);
            for (int k = 1; k < 3; ++k) sound(r.change * 10 + 2 + k, due + k * kBeat - 2 * speed_);
            for (double syllable : {48.0, 96.0}) events_.push_back({Event::Talk, tick + syllable, who});
        }
        events_.push_back({Event::Hit, tick, who, shot, j, next, tick - due, i});
        ball = {true, false, false, 1 - who, next};
        if (next > lastHit_) {   // caught: the song is over before another exchange
            ball.alive = false;
            sound(song_.catchSound, next);
            events_.push_back({Event::Catch, next, 1 - who, Shot::Fast, j, next, 0, i});
        }
    }
    if (run_ >= kJoinAfter) join(due);
}

void Twin::fail(int who, Judge j, double due, double tick) {
    int first = -1;
    events_.push_back({Event::Judged, tick, who, Shot::Fast, j, due, tick - due});
    for (int i = 0; i < 2; ++i) {
        Ball& ball = balls_[i];
        if (!ball.alive || ball.target != who || std::abs(ball.due - due) > 0.5) continue;
        if (first < 0) first = i;
        ++(j == Judge::Near ? tally_[who].nearly : tally_[who].missed);
        ball.alive = false;
        events_.push_back({j == Judge::Near ? Event::Pop : Event::Drop, tick, who, Shot::Fast, j, due, tick - due, i});
    }
    if (first < 0) return;
    run_ = 0;
    if (j == Judge::Near) sound(kSwingSound, tick);
    sound(kMissSound, tick);
    if (!balls_[0].alive && !balls_[1].alive) serve(first, who, due + kServeDelay);   // none left: the misser serves
}

void Twin::update(double tick) {
    now_ = std::max(now_, tick);
    while (nextAmbience_ < song_.ambience.size() && song_.ambience[nextAmbience_].tick <= now_ + kLookahead) {
        const Cue& c = song_.ambience[nextAmbience_++];
        sound(c.sound, c.tick, c.volume);
    }
    if (finished_) return;
    for (;;) {   // the windows that have closed, the earliest first
        const Ball* late = nullptr;
        for (const Ball& b : balls_)
            if (b.alive && now_ > b.due + song_.rules[row(b.due)].window[3] + grace && (!late || b.due < late->due)) late = &b;
        if (!late) break;
        fail(late->target, Judge::Miss, late->due, now_);
    }
    for (int i = 0; i < 2; ++i) {
        Ball& b = balls_[i];
        if (b.alive && b.serve && !b.tossed && now_ >= b.due - kTossTicks) {
            b.tossed = true;
            events_.push_back({Event::Toss, b.due - kTossTicks, b.target, Shot::Fast, Judge::Good, b.due, 0, i});
        }
    }
    if (now_ >= song_.endTick) finished_ = true;
}

TwinCpu::TwinCpu(int who, unsigned seed, Level level) : who_(who), level_(level), random_(seed) {
    static const double range[][2] = {{0.21, 0.235}, {0.09, 0.11}, {0.05, 0.06}, {0, 0}, {0, 0}};   // as Cpu::setLevel
    const double* r = range[static_cast<int>(level)];
    share_ = r[0] + (r[1] - r[0]) * chance();
}

void TwinCpu::update(Twin& twin, double tick, double songEnd) {
    double due = 1e18;
    int count = 0;
    bool serving = false;
    for (int i = 0; i < 2; ++i) {
        const Twin::Ball& b = twin.ball(i);
        if (!b.alive || b.target != who_ || b.due == decided_ || b.due > due) continue;
        count = b.due < due ? 1 : count + 1;
        serving = b.serve;
        due = b.due;
    }
    if (!count || tick < due - 6) return;
    decided_ = due;
    serving = serving && count == 1;   // never misses a serve of its own
    if (level_ == Level::Master) {     // one miss in a song
        if (missAt_ < 0) missAt_ = 24 * 48 + (songEnd - 36 * 48) * chance();
        if (!serving && due >= missAt_) { missAt_ = 1e18; return; }
    } else if (level_ != Level::Perfect) {   // the level's share of its shots, at random places
        if (missAt_ < 0) missAt_ = chance() / share_;
        const int shot = shots_;
        shots_ += count;
        if (!serving && shot + count - 1 >= missAt_) {
            missed_ += count;
            missAt_ = (missed_ + chance()) / share_;
            return;
        }
    }
    if (left_ == 0) {
        button_ = button_ == Button::A ? Button::B : Button::A;
        left_ = button_ == Button::A ? between(4, 7) : between(3, 5);
    }
    --left_;
    twin.press(who_, button_, due);
}
