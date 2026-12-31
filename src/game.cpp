// SPDX-License-Identifier: GPL-3.0-or-later
#include "game.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr int kSwingSound = 714, kMissSound = 227;   // sound numbers on the disc
constexpr double kCallRest = 46;    // ticks: where the rest of the call begins; its "bums" fall on 48 and 96
constexpr double kGuessAhead = 8;   // ticks: enough for the sound to start exactly on the beat
constexpr double kCallSyllables[] = {48, 96};   // when the call is spoken after its start, for the talking picture
constexpr double kStrayGood = 1, kStrayNear = 4;     // the window left after a stray press
}

Song Song::load(const Json& chart, const Json& scene) {
    Song s;
    s.secondsPerTick = chart["seconds_per_tick"].num();
    s.musicStart = chart["music"]["start_tick"].num();
    s.musicVolume = chart["music"]["volume"].num();
    s.endTick = chart["end_tick"].num();
    s.earlySoundDelay = scene["constants"]["early_sound_delay"].num();
    for (const Json& r : chart["rules"].items) {
        Rule rule;
        const Json& id = r["sounds"];
        rule.distance = r["distance"].num();
        rule.playerSound[0] = id["player_fast"].i();
        rule.playerSound[1] = id["player_slow"].i();
        rule.cpuSound[0] = id["cpu_fast"].i();
        rule.cpuSound[1] = id["cpu_slow"].i();
        rule.voice = id["cpu_voice"].i();
        rule.change = id["change"].i();
        for (int i = 0; i < 4; ++i) {
            rule.count[i] = id["count"].at(i).i();
            rule.window[i] = r["window_ticks"].at(i).num();
        }
        s.rules.push_back(rule);
    }
    for (const Json& d : chart["distances"].items) s.distances.push_back({d["tick"].num(), d["index"].i()});
    for (const Json& h : chart["hits"].items) {
        if (h["who"].text != "cpu") continue;
        Exchange e;
        e.hit = h["tick"].num();
        e.answer = e.hit + h["flight_ticks"].num();
        e.shot = h["shot"].text == "slow" ? Shot::Slow : Shot::Fast;
        s.exchanges.push_back(e);
    }
    if (s.exchanges.empty() || s.rules.empty()) throw std::runtime_error("the imported chart is empty");
    s.exchanges.back().catches = true;
    for (const Json& c : chart["cues"].items) {
        const std::string& kind = c["kind"].text;
        Cue cue{c["tick"].num(), c["sound"].i(), c.has("count") ? c["count"].i() : 0,
                c.has("volume") ? c["volume"].num() : 1.0};
        if (kind == "scene") s.ambience.push_back(cue);
        if (kind == "catch") s.catchSound = cue.sound;
        // The exchange this voice belongs to: counts follow a hit, the "change" call comes before one.
        auto after = std::find_if(s.exchanges.begin(), s.exchanges.end(), [&](const Exchange& e) { return e.hit > cue.tick; });
        if (kind == "count") {
            if (after == s.exchanges.begin()) s.intro.push_back(cue);
            else (after - 1)->counts.push_back(cue);
        } else if (kind == "change" && after != s.exchanges.end()) {
            // It is spoken well ahead, with another hit in between: it belongs to the next slow one.
            while (after != s.exchanges.end() && after->shot != Shot::Slow) ++after;
            if (after != s.exchanges.end()) {
                after->hasCall = true;
                after->call = cue;
            }
        } else if (kind == "cpu_voice" && c.has("silent") && c["silent"].b()) {
            for (Exchange& e : s.exchanges)
                if (e.hit == cue.tick) e.voiced = false;
        }
    }
    return s;
}

double Song::looped(double tick) {
    return tick < kLoopEnd ? tick : kLoopStart + std::fmod(tick - kLoopStart, kLoop);
}

double Tempo::speed(double tick) const {
    if (!rising) return fixed;
    return tick < kFrom ? 0.5 : (6 + std::min(9.0, std::floor((tick - kFrom) / kEvery))) / 10;
}

double Tempo::seconds(double tick) const {
    if (!rising) return tick * secondsPerTick / fixed;
    if (tick <= kFrom) return tick * secondsPerTick / 0.5;
    double sum = kFrom / 0.5, at = kFrom;
    for (; at < kTop && tick > at + kEvery; at += kEvery) sum += kEvery / speed(at);
    return (sum + (tick - at) / speed(at)) * secondsPerTick;
}

double Tempo::tick(double seconds) const {
    double left = seconds / secondsPerTick;   // ticks at normal speed
    if (!rising) return left * fixed;
    if (left <= kFrom / 0.5) return left * 0.5;
    left -= kFrom / 0.5;
    double at = kFrom;
    for (; at < kTop && left > kEvery / speed(at); at += kEvery) left -= kEvery / speed(at);
    return at + left * speed(at);
}

int Song::distanceAt(double tick) const {
    int row = distances.empty() ? 2 : distances.front().second;
    for (const auto& d : distances)
        if (d.first <= tick) row = d.second;
    return std::clamp(row, 0, static_cast<int>(rules.size()) - 1);
}

Match::Match(const Song& song, Mode mode, int firstServer, int missLimit, bool rising)
    : song_(song), mode_(mode), missLimit_(!duel(mode) ? 0 : mode == Mode::Copycat && missLimit <= 0 ? kCopyLimit : missLimit), tempo_(song.tempo(rising && mode != Mode::Copycat)), lastHit_(missLimit_ ? 1e18 : song.endTick - 2 * kBeat) {
    turn_ = from_ = firstServer;
    if (duel(mode_)) {
        serveVersus(firstServer, song_.exchanges.front().hit);
    } else {
        const Exchange& e = song_.exchanges.front();
        pending_[1] = {true, e.hit, e.shot, 0, false};
    }
}

// Slow and fast shots sound the same at the nearest distances, and in versus the sound is the only cue.
int Match::row(double tick) const {
    const int r = song_.distanceAt(missLimit_ ? Song::looped(tick) : tick);
    return duel(mode_) ? std::max(3, r) : r;
}

double Match::accuracy() const {
    const double notes = 2.0 * song_.exchanges.size();
    return (tally_[0].points() + tally_[1].points()) / notes;
}

int Match::winner() const {
    return misses(0) == misses(1) ? -1 : misses(0) < misses(1) ? 0 : 1;
}

Judge Match::judge(int who, double due, double tick) const {
    std::array<double, 4> w;
    for (int i = 0; i < 4; ++i) w[i] = song_.rules[row(due)].window[i] * wider(due);
    double outerEarly = w[0], early = w[1], late = w[2], outerLate = w[3];
    if (tick < strayUntil_[who]) {
        early = -kStrayGood * wider(due); late = -early;
        outerEarly = -kStrayNear * wider(due); outerLate = -outerEarly;
    }
    const double e = tick - due;
    if (e < outerEarly || e > outerLate) return Judge::Void;
    if (e < early || e > late) return Judge::Near;
    const double middle = (w[1] + w[2]) / 2, quarter = (w[2] - w[1]) / 4;
    return std::abs(e - middle) <= quarter ? Judge::Perfect : Judge::Good;
}

void Match::record(int who, Judge j, double due, double tick) {
    Tally& t = tally_[player(who)];
    if (j == Judge::Perfect) ++t.perfect;
    else if (j == Judge::Good) ++t.good;
    else if (j == Judge::Near) ++t.nearly;
    else if (j == Judge::Void) ++t.voided;
    else ++t.missed;
    if (j == Judge::Perfect || j == Judge::Good) {
        ++hits_;
        bestRally_ = std::max(bestRally_, ++rally_);
    } else {
        rally_ = 0;
    }
    if (j != Judge::Void) events_.push_back({Event::Judged, tick, who, Shot::Fast, j, due, tick - due, -1, player(who)});
}

void Match::hitSound(int who, Shot shot, double due, double tick) {
    const Rule& r = song_.rules[row(due)];
    const int slow = shot == Shot::Slow;
    // As in the original: after an early press the hit is heard a little closer to the beat.
    const double at = tick < due ? tick + (due - tick) * song_.earlySoundDelay : tick;
    const bool ahead = guessed(who);
    if (who == 0 && !ahead) sound(kSwingSound, tick);
    if (!ahead || hide_ != Hide::Hit || shot != lastShot_[who]) sound(who == 0 ? r.playerSound[slow] : r.cpuSound[slow], at);
}

// Their hit is due now and the news of it still on its way.
void Match::guess(int who) {
    const Pending& p = pending_[who];
    if (hide_ < Hide::Swing || mode_ != Mode::Versus || !remote_[who] || !p.active || guessed(who) || lost(who) || now_ < p.due - kGuessAhead * wider(p.due)) return;
    guess_[who] = p.due;
    const Rule& r = song_.rules[row(p.due)];
    const int slow = lastShot_[who] == Shot::Slow;
    if (who == 0 || hide_ == Hide::Swing) sound(kSwingSound, p.due);
    if (hide_ == Hide::Hit) sound(who == 0 ? r.playerSound[slow] : r.cpuSound[slow], p.due);
}

void Match::whiff(int who, double tick) {
    strayUntil_[who] = tick + kStrayTicks;
    sound(kSwingSound, tick);
    events_.push_back({Event::Whiff, tick, who});
}

void Match::press(int who, Button button, double tick) {
    if (finished_ || remote_[who]) return;
    if (mode_ == Mode::Copycat && (who != turn_ || plane() < 0)) return;   // hands off while the other one has the turn
    const int at = mode_ == Mode::Copycat ? plane() : who;
    const Pending& p = pending_[at];
    const Outcome o{who, button, p.active && !lost(at) ? judge(at, p.due, tick) : Judge::Void, tick, p.due};
    outcomes_.push_back(o);
    resolve(o);
}

bool Match::coming(int who, double tick) const {
    const Pending& p = pending_[who];
    if (!p.active || tick > p.due) return false;
    const bool versus = duel(mode_);
    if (!versus && who == 1 && pending_[0].active) return false;   // co-op: it is still on its way to player 1
    const bool serve = versus ? p.serve : who == 1 && !inPlay_;
    return serve ? tick >= p.due - kTossTicks : tick >= since_[who];
}

// Over a network the news of the hit may come after a press that was made once it was on its way. The press is then judged as
// it would be on one PC: by the time of the hit and its own, which both PCs have. A press that would have been good is left alone.
void Match::arrive(int who, double at) {
    since_[who] = at;
    const Pending& p = pending_[who];
    if (punishing_ && p.active && !lost(who))
        for (double t : strays_[who])
            if (t >= at && tooEarly(who, t)) {
                lost_[who] = p.due;
                events_.push_back({Event::Early, t, who});
                break;
            }
    strays_[who].clear();
}

bool Match::tooEarly(int who, double tick) const {
    const double due = pending_[who].due;
    return tick < due + song_.rules[row(due)].window[1] * wider(due);
}

bool Match::apply(const Outcome& o) {
    if (!remote_[o.who] || (mode_ == Mode::Copycat && (o.who != turn_ || plane() < 0))) return false;
    const Pending& p = pending_[mode_ == Mode::Copycat ? plane() : o.who];
    if ((o.judge != Judge::Void && (!p.active || std::abs(p.due - o.due) > 0.5))) return false;
    resolve(o);
    return true;
}

void Match::resolve(Outcome o) {
    if (mode_ == Mode::Copycat) o.who = plane();   // from here on it is about the plane
    const bool versus = duel(mode_);
    if (o.judge == Judge::Void) {
        if (punishing_) strays_[o.who].push_back(o.tick);
        const bool knew = std::abs(o.due - pending_[o.who].due) < 0.5;   // else pressed before the news that it was coming: as in arrive()
        if (punishing_ && !lost(o.who) && coming(o.who, o.tick) && (knew || tooEarly(o.who, o.tick))) {
            lost_[o.who] = pending_[o.who].due;
            events_.push_back({Event::Early, o.tick, o.who});
        }
        whiff(o.who, o.tick);
    } else if (o.judge == Judge::Near || o.judge == Judge::Miss) versus ? failVersus(o.who, o.judge, o.tick) : failCoop(o.who, o.judge, o.tick);
    else if (mode_ == Mode::Copycat && !adding() && (o.button == Button::A ? Shot::Fast : Shot::Slow) != listShot()) failVersus(o.who, Judge::Miss, o.tick, true);
    else versus ? hitVersus(o) : hitCoop(o);
}

// Either button hits any shot: the song decides whether it is fast or slow.
void Match::hitCoop(const Outcome& o) {
    const int who = o.who;
    const Judge j = o.judge;
    const double tick = o.tick;
    Pending& p = pending_[who];
    const Exchange& e = song_.exchanges[p.index];
    const size_t index = p.index;
    record(who, j, p.due, tick);
    hitSound(who, e.shot, p.due, tick);
    inPlay_ = true;
    tossed_ = false;
    p.active = false;
    if (who == 1) {
        events_.push_back({Event::Hit, tick, 1, e.shot, j, e.answer, tick - e.hit});
        if (e.voiced) sound(song_.rules[row(e.hit)].voice, tick);
        for (const Cue& c : e.counts) {
            sound(c.sound, c.tick);
            events_.push_back({Event::Talk, c.tick + 12, 1});
        }
        pending_[0] = {true, e.answer, e.shot, index, false};
        arrive(0, tick);
        next2_ = index + 1;
        if (next2_ < song_.exchanges.size()) {
            const Exchange& n = song_.exchanges[next2_];
            pending_[1] = {true, n.hit, n.shot, next2_, false};
        }
    } else {
        arrive(1, tick);
        const double back = e.answer + (e.answer - e.hit);
        events_.push_back({Event::Hit, tick, 0, e.shot, j, back, tick - e.answer});
        if (e.catches) {
            sound(song_.catchSound, song_.endTick);
            events_.push_back({Event::Catch, song_.endTick, 1});
        }
    }
}

void Match::failCoop(int who, Judge j, double tick) {
    Pending& p = pending_[who];
    const size_t index = p.index;
    record(who, j, p.due, tick);
    if (j == Judge::Miss) {
        events_.push_back({Event::Drop, tick, who});
    } else {
        sound(kSwingSound, tick);
        sound(kMissSound, tick);
        events_.push_back({Event::Pop, tick, who, Shot::Fast, j, p.due, tick - p.due});
    }
    p.active = false;
    inPlay_ = false;
    tossed_ = false;
    if (who == 1) {
        record(0, Judge::Void, song_.exchanges[index].answer, tick);  // player 1 has nothing to return
        next2_ = index + 1;
        if (next2_ < song_.exchanges.size()) {
            const Exchange& n = song_.exchanges[next2_];
            pending_[1] = {true, n.hit, n.shot, next2_, false};
        }
    }
}

void Match::serveVersus(int who, double due) {
    inPlay_ = tossed_ = false;
    if (due > lastHit_) {
        finishAt_ = std::min(finishAt_, song_.endTick);
        return;
    }
    pending_[who] = {true, due, Shot::Fast, 0, true};
    const int count = mode_ == Mode::Copycat ? 4 : 3;
    for (int i = 0; i < count; ++i) {
        const double at = due - (count - i) * kBeat - kBeat / 2;   // each is spoken half a beat into its sound
        sound(song_.rules[row(at)].count[i], at);
        events_.push_back({Event::Talk, at + 12, 1});
    }
}

void Match::hitVersus(const Outcome& o) {
    const int who = o.who;
    const Judge j = o.judge;
    const double tick = o.tick;
    Pending& p = pending_[who];
    const Shot shot = o.button == Button::A ? Shot::Fast : Shot::Slow;
    const double due = p.due, next = due + (shot == Shot::Fast ? kBeat : 2 * kBeat);
    record(who, j, due, tick);
    const bool added = mode_ == Mode::Copycat && adding();
    if (mode_ == Mode::Copycat) {
        if (added) {
            list_.push_back(shot);
            step_ = 0;
            bestList_ = std::max(bestList_, static_cast<int>(list_.size()));
        } else ++step_;
    }
    if (sabotage_ && !p.serve && j == Judge::Perfect && ++meter_[who] == full_[who]) {
        meter_[who] = 0;
        attack(who, due);
    }
    hitSound(who, shot, due, tick);
    lastShot_[who] = shot;
    const Rule& r = song_.rules[row(due)];
    if (shot == Shot::Fast) {
        voice(who, Own::Fast, r.voice, tick);
    } else {
        // The call without its pickup: "bum" on the hit, a beat later, and on the answer.
        if (tempo_.rising || tempo_.fixed != 1) {   // each on its own beat; the second and third start 2 ticks of normal speed ahead of it
            voice(who, Own::Slow, r.change * 10 + 1, tick);
            for (int i = 1; i < 3; ++i) voice(who, Own::SlowRest, r.change * 10 + 2 + i, due + i * kBeat - 2 * tempo_.speed(due + i * kBeat));
        } else if (away(who) && hide_ != Hide::Off) {
            voice(who, Own::Slow, r.change * 10 + 1, tick);
            voice(who, Own::SlowRest, r.change * 10 + 2, due + kCallRest);
        } else {
            voice(who, Own::Slow, r.change * 10, tick);
        }
        for (double syllable : kCallSyllables) events_.push_back({Event::Talk, tick + syllable, who});
    }
    p.active = false;
    inPlay_ = true;
    tossed_ = false;
    events_.push_back({Event::Hit, tick, who, shot, j, next, tick - due});
    if (added) {   // the turn is over
        sound(song_.catchSound, next);
        events_.push_back({Event::Catch, next, 1 - who});
        turn_ = 1 - turn_;
        retrying_ = false;
        serveVersus(from_, onBar(next + kHandOver));
    } else if (next > lastHit_) {  // the song is over before another exchange
        sound(song_.catchSound, next);
        events_.push_back({Event::Catch, next, 1 - who});
        finishAt_ = std::min(finishAt_, song_.endTick);
    } else {
        pending_[1 - who] = {true, next, shot, 0, false};
        arrive(1 - who, tick);
    }
}

// wrong: copycat, on time but the other shot than the list has.
void Match::failVersus(int who, Judge j, double tick, bool wrong) {
    Pending& p = pending_[who];
    const double due = p.due;
    record(who, j, due, tick);
    meter_[who] = 0;
    if (wrong) events_.push_back({Event::Wrong, tick, who, listShot(), Judge::Miss, due, 0, -1, player(who)});
    step_ = 0;   // copycat: the same list again, from its start
    retrying_ = true;
    if (j == Judge::Miss && !wrong) {
        events_.push_back({Event::Drop, tick, who});
    } else {
        if (!guessed(who)) sound(kSwingSound, tick);
        events_.push_back({Event::Pop, tick, who, Shot::Fast, j, due, tick - due});
    }
    sound(kMissSound, tick);
    p.active = false;
    if (missLimit_ && misses(player(who)) >= missLimit_) {   // that was one too many
        inPlay_ = tossed_ = false;
        finishAt_ = due + 3 * kBeat;
        return;
    }
    if (mode_ == Mode::Copycat) serveVersus(from_, onBar(due + kRetry));   // the same player tries again
    else serveVersus(who, due + 4 * kBeat);
}

void Match::attack(int attacker, double due) {
    const int victim = 1 - attacker;
    // The kind is a scramble of the beat and the attacker: both PCs have both, and no clock or message is needed.
    uint64_t x = static_cast<uint64_t>(std::llround(due)) * 2 + attacker + 0x9E3779B97F4A7C15ull;
    x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ x >> 27) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    constexpr int kinds = 4;
    int kind = static_cast<int>(x % kinds);
    if (kind == lastKind_[victim]) kind = static_cast<int>((kind + 1 + (x >> 32) % (kinds - 1)) % kinds);   // never twice running
    lastKind_[victim] = kind;
    double start = due + kSabotageDelay;
    for (const Attack& a : attacks_)
        if (a.victim == victim) start = std::max(start, a.end);   // one at a time
    attacks_.push_back({victim, static_cast<Sabotage>(kind), start, start + kSabotageLength});
}

const Attack* Match::attackOn(int victim, double tick) const {
    if (!finished_)
        for (const Attack& a : attacks_)
            if (a.victim == victim && tick >= a.start && tick < a.end) return &a;
    return nullptr;
}

const Attack* Match::warningOn(int victim, double tick) const {
    if (!finished_)
        for (const Attack& a : attacks_)
            if (a.victim == victim && tick >= a.start - kSabotageDelay && tick < a.start) return &a;
    return nullptr;
}

float Match::strength(int victim, Sabotage kind, double tick) const {
    const Attack* a = attackOn(victim, tick);
    if (!a || a->kind != kind) return 0;
    return static_cast<float>(std::clamp(std::min(tick - a->start, a->end - tick) / kSabotageFade, 0.0, 1.0));
}

void Match::update(double tick) {
    now_ = std::max(now_, tick);
    while (nextAmbience_ < song_.ambience.size() && song_.ambience[nextAmbience_].tick <= now_ + kLookahead) {
        const Cue& c = song_.ambience[nextAmbience_++];
        sound(c.sound, c.tick, c.volume);
    }
    if (finished_) return;
    if (!duel(mode_)) {
        while (nextIntro_ < song_.intro.size() && song_.intro[nextIntro_].tick <= now_ + kLookahead) {
            const Cue& c = song_.intro[nextIntro_++];
            sound(c.sound, c.tick);
            events_.push_back({Event::Talk, c.tick + 12, 1});
        }
        for (; nextCall_ < song_.exchanges.size(); ++nextCall_) {
            const Exchange& e = song_.exchanges[nextCall_];
            if (!e.hasCall) continue;
            if (e.call.tick > now_ + kLookahead) break;
            if (tempo_.rising) {   // "ba bum bum bum", each in its place in the beat
                const int part = e.call.sound * 10;
                const double t = e.call.tick;
                sound(part + 5, t);
                sound(part + 1, t + 24);
                sound(part + 3, t + 72 - 2 * tempo_.speed(t + 72));
                sound(part + 4, t + 120 - 2 * tempo_.speed(t + 120));
            } else {
                sound(e.call.sound, e.call.tick);
            }
            events_.push_back({Event::Talk, e.call.tick + 12, 1});
        }
        if (now_ >= song_.endTick + 2 * kBeat) finishAt_ = std::min(finishAt_, now_);
    }
    for (int who = 0; who < 2; ++who) {
        guess(who);
        // Player 1 first: in co-op their miss decides whether player 2 needs a new toss.
        Pending& p = pending_[who];
        if (p.active && !away(who) && now_ > p.due + song_.rules[row(p.due)].window[3] * wider(p.due) + grace) {
            const Outcome o{player(who), Button::A, Judge::Miss, now_, p.due};
            outcomes_.push_back(o);
            resolve(o);
        }
    }
    for (int who = 0; who < 2; ++who) {
        const Pending& p = pending_[who];
        const bool serves = duel(mode_) ? p.serve : who == 1;
        if (p.active && serves && !inPlay_ && !tossed_ && now_ >= p.due - kTossTicks) {
            tossed_ = true;
            events_.push_back({Event::Toss, p.due - kTossTicks, who, Shot::Fast, Judge::Good, p.due});
        }
    }
    if (now_ >= finishAt_) finished_ = true;
}

void Cpu::setLevel(Level level) {
    static const double range[][2] = {{0.21, 0.235}, {0.09, 0.11}, {0.05, 0.06}, {0, 0}, {0, 0}};   // a little inside the promised ones
    const double* r = range[static_cast<int>(level)];
    levelled_ = true;
    level_ = level;
    share_ = r[0] + (r[1] - r[0]) * chance();
}

// Copycat: the length of list at which each level first loses its way. It then gets the last shot of it wrong. The next try goes
// well, and it loses its way again when the list has grown a little.
bool Cpu::forgets(const Match& match) {
    static constexpr int length[][2] = {{4, 6}, {7, 10}, {11, 15}, {18, 24}};
    if (level_ == Level::Perfect) return false;
    const int low = length[static_cast<int>(level_)][0], high = length[static_cast<int>(level_)][1];
    if (const int misses = match.misses(who_); misses != forgot_) {
        forgetAt_ = forgot_ < 0 ? between(low, high) : std::max(forgetAt_, static_cast<int>(match.listLength()) + between(1, high - low + 1));
        forgot_ = misses;
    }
    return static_cast<int>(match.listLength()) >= forgetAt_ && match.listStep() + 1 == match.listLength();
}

// One miss in every 1 / share_ shots, at a random place among them. Serves count as shots but are never missed.
bool Cpu::misses(const Match& match, double due) {
    if (level_ == Level::Perfect) return false;
    const bool master = level_ == Level::Master;
    if (missAt_ < 0) {
        if (master) {
            const double first = 24 * 48, last = (match.missLimit() ? Song::kLoopEnd : match.endTick()) - 12 * 48;
            missAt_ = missed_ ? Song::kLoopEnd + Song::kLoop * (missed_ - 1) + (Song::kLoop - 12 * 48) * chance() : first + (last - first) * chance();
        } else {
            missAt_ = (missed_ + chance()) / share_;
        }
    }
    const bool troubled = match.attackOn(who_, due) != nullptr;   // sabotaged: about twice as often
    const int shot = shots_;
    if (!master) shots_ += troubled ? 2 : 1;
    if ((master ? due : shot) < missAt_ || match.serving(who_))   // Master has no rate to double: once more its one in a song
        return master && troubled && !match.serving(who_) && chance() < 3 * Match::kBeat / (match.missLimit() ? Song::kLoop : match.endTick());
    ++missed_;
    missAt_ = master && !match.missLimit() ? 1e18 : -1;
    return true;
}

void Cpu::update(Match& match, double tick) {
    const bool copy = match.mode() == Mode::Copycat;   // a levelled one then loses points by forgetting, not by missing
    const int plane = copy ? (match.turn() == who_ ? match.plane() : -1) : who_;
    if (plane < 0 || !match.expected(plane)) return;
    const double due = match.due(plane);
    if (due == decided_ || tick < due - ahead_) return;
    decided_ = due;
    const double loose = match.attackOn(who_, due) ? 2 * missChance_ : missChance_;
    if (levelled_ ? !copy && misses(match, due) : !match.serving(who_) && sinceMiss_ >= (missChance_ > 0.2 ? 1 : 4) && random_() % 1000 < loose * 1000) {
        sinceMiss_ = 0;
        return;
    }
    if (copy) {
        bool slow = match.adding() ? random_() % 2 != 0 : match.listShot() == Shot::Slow;
        if (!match.adding() && forgets(match)) slow = !slow;
        ++hits_;
        match.press(who_, slow ? Button::B : Button::A, due);
        return;
    }
    if (left_ == 0) {
        button_ = button_ == Button::A ? Button::B : Button::A;
        left_ = button_ == Button::A ? between(4, 7) : between(3, 5);
    }
    --left_;
    ++sinceMiss_;
    ++hits_;
    match.press(who_, button_, due);
}
