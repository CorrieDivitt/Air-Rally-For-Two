// SPDX-License-Identifier: GPL-3.0-or-later
#include "seesaw_rules.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace seesaw {

Chart Chart::load(const Json& c, const Json& scene) {
    Chart out;
    for (const Json& r : c["tempo"].items) out.tempo.push_back({r["beats"].num(), r["samples"].num()});
    out.rate = c["music"]["sample_rate"].num();
    out.musicStart = c["music"]["start_tick"].num();
    out.musicVolume = c["music"]["volume"].num();
    out.firstLaunch = c["first_launch"].num();
    out.endTick = c["end_tick"].num();
    out.tintTick = c["tint_tick"].num();
    out.tintTicks = c["tint_ticks"].num();
    out.burstTick = c["burst_tick"].num();
    for (const Json& l : c["landings"].items)
        out.landings.push_back({l["tick"].num(), l["who"].i(), l["from"].i(), l["to"].i(), l["flight"].num()});
    for (const Json& h : c["high"].items) out.high.push_back({h["tick"].num(), h["on"].b()});
    for (const Json& p : c["poses"].items) out.poses.push_back({p["tick"].num(), p["who"].i(), p["kind"].i()});
    const Json& k = scene["constants"];
    const char* const names[4] = {"window_early", "window_good_early", "window_good_late", "window_late"};
    for (int i = 0; i < 4; ++i) out.window[i] = k[names[i]].num();
    out.heightBig = k["height_big"].num();
    out.heightPlain = k["height_plain"].num();
    out.heightStep = k["height_step"].num();
    if (out.tempo.empty() || out.landings.size() < 4) throw std::runtime_error("the imported chart is empty");
    return out;
}

// Samples of the music up to this beat of it. Before the first and after the last part, their speed goes on.
double Chart::samplesAt(double beat) const {
    double sum = 0;
    if (beat < 0) return beat * tempo.front().samples / tempo.front().beats;
    for (const Row& r : tempo) {
        if (beat <= r.beats) return sum + beat * r.samples / r.beats;
        beat -= r.beats;
        sum += r.samples;
    }
    return sum + beat * tempo.back().samples / tempo.back().beats;
}

double Chart::seconds(double t) const { return (samplesAt((t - musicStart) / kBeat) - samplesAt(-musicStart / kBeat)) / rate; }

double Chart::tick(double s) const {
    double samples = s * rate + samplesAt(-musicStart / kBeat), beat = 0;
    if (samples < 0) return musicStart + samples * tempo.front().beats / tempo.front().samples * kBeat;
    for (const Row& r : tempo) {
        if (samples <= r.samples) return musicStart + (beat + samples * r.beats / r.samples) * kBeat;
        samples -= r.samples;
        beat += r.beats;
    }
    return musicStart + (beat + samples * tempo.back().beats / tempo.back().samples) * kBeat;
}

double Chart::bpm(double t) const {
    double beat = (t - musicStart) / kBeat;
    for (const Row& r : tempo) {
        if (beat < r.beats) return 60 * r.beats * rate / r.samples;
        beat -= r.beats;
    }
    return 60 * tempo.back().beats * rate / tempo.back().samples;
}

// The original's last press is the right player's; after it the left one flies home.
double Chart::lastDue() const { return landings[landings.size() - 2].tick; }

uint32_t Chart::fingerprint() const {
    uint32_t h = 2166136261u;
    const auto add = [&](double v) {
        const long long x = std::llround(v * 1000);
        for (int i = 0; i < 8; ++i) h = (h ^ static_cast<uint8_t>(x >> (8 * i))) * 16777619u;
    };
    for (const char c : std::string("SEESAW 1")) add(c);
    for (const Row& r : tempo) add(r.beats), add(r.samples);
    for (const Landing& l : landings) add(l.tick), add(l.who), add(l.to);
    for (const Zone& z : high) add(z.tick), add(z.high);
    for (const double w : window) add(w);
    return h;
}

Rally::Rally(const Chart& chart, Kind kind) : chart_(chart), kind_(kind) {
    Flight f;
    f.who = kLeft;
    f.from = kGround;
    f.to = kind_ == Kind::Versus ? -1 : chart_.landings.front().to;
    f.launch = chart_.firstLaunch;
    f.due = chart_.landings.front().tick;
    f.length = f.due - f.launch;
    flights_.push_back(f);
    sound(snd::kRide, f.launch);
    for (int i = 0; i < 2; ++i) sound(snd::kPiecesBlack, chart_.burstTick);   // both burst at the end
}

Judge Rally::judge(double e, bool stray) const {
    if (stray) return std::abs(e) <= kStrayGood ? Judge::Perfect : std::abs(e) <= kStrayNear ? Judge::Near : Judge::Void;
    if (e >= chart_.window[1] / 2 && e <= chart_.window[2] / 2) return Judge::Perfect;
    if (e >= chart_.window[1] && e <= chart_.window[2]) return Judge::Good;
    if (e >= chart_.window[0] && e <= chart_.window[3]) return Judge::Near;
    return Judge::Void;
}

void Rally::press(int who, Button button, double tick) {
    if (who < 0 || who > 1 || remote_[who]) return;
    const Flight* f = current();
    if (!f || f->who != who || f->last) {
        strayBefore_[who] = strayUntil_[who];
        strayUntil_[who] = tick + kStrayTicks;
        stray_[who] = tick;
        strayButton_[who] = button;
        return;
    }
    const Judge j = judge(tick - f->due, tick < strayUntil_[who]);
    if (j == Judge::Void) {   // as in the original: nothing to see or hear, but the next beat's windows are tiny
        strayUntil_[who] = tick + kStrayTicks;
        // Competitive: he took a long flight for a short one. Fooled is fooled, until this landing is over; otherwise a
        // press on every beat would fit both lengths and nobody could be tripped up.
        if (kind_ == Kind::Versus && f->from != kGround && tick > f->due - f->length + kBeat / 2)
            strayUntil_[who] = std::max(strayUntil_[who], f->due + chart_.window[3] + kGrace);
        return;
    }
    const Outcome o{who, button, j, tick, f->due};
    outcomes_.push_back(o);
    land(o);
}

bool Rally::apply(const Outcome& o) {
    const Flight* f = current();
    if (!f || f->last || f->who != o.who || std::abs(f->due - o.due) > 0.5 || o.judge == Judge::Void) return false;
    land(o);
    return true;
}

void Rally::update(double tick) {
    now_ = std::max(now_, tick);
    while (const Flight* f = current()) {
        if (f->last) {
            if (now_ < f->due) break;
            land({f->who, Button::A, Judge::Perfect, f->due, f->due});
        } else if (!remote_[f->who] && now_ > f->due + chart_.window[3] + kGrace) {
            const Outcome o{f->who, Button::A, Judge::Miss, f->due + chart_.window[3], f->due};
            outcomes_.push_back(o);
            land(o);
        } else {
            break;
        }
    }
}

void Rally::land(const Outcome& o) {
    const Flight f = flights_.back();
    const bool good = o.judge == Judge::Perfect || o.judge == Judge::Good;
    Landed l;
    l.who = o.who;
    l.tick = o.tick;
    l.due = f.due;
    l.judge = o.judge;
    l.button = o.button;
    l.automatic = f.last;
    l.high = f.high;
    // Where he ends up: in co-op where the song says; else where he chose, and without a press on the outer end.
    l.place = kind_ != Kind::Versus || f.last ? f.to : o.judge == Judge::Miss || o.button == Button::B ? kOuter : kInner;
    place_[o.who] = l.place;
    landed_.push_back(l);
    if (f.last) {
        sound(l.place == kGround ? snd::kLandGround : snd::kLandRight, o.tick);
        // Competitive: if the right one comes down last, the left one is on the raised end. He is thrown once more
        // and lands on the ground, where the original leaves him for the ending.
        if (kind_ == Kind::Versus && o.who == kRight) launch(kLeft, o.tick, f.due, kShort, false);
        return;
    }

    Tally& t = tally_[o.who];
    if (o.judge == Judge::Perfect) ++t.perfect;
    else if (o.judge == Judge::Good) ++t.good;
    else if (o.judge == Judge::Near) ++t.nearly;
    else ++t.missed;
    sound((o.who == kRight ? snd::kLandRight : snd::kLandLeft) + (good ? 0 : o.judge == Judge::Near ? 1 : 2), o.tick);
    if (good && f.high) sound(l.place == kInner ? snd::kPiecesWhite : snd::kPiecesBlack, o.tick);

    // High mode: switching it on (or on again) starts the height afresh; each good landing adds to it.
    int zone = -1;
    for (size_t i = 0; i < chart_.high.size(); ++i)
        if (chart_.high[i].tick <= f.due) zone = static_cast<int>(i);
    const bool high = zone >= 0 && chart_.high[zone].high;
    if (zone != zone_) {
        zone_ = zone;
        factor_ = high ? chart_.heightBig : chart_.heightPlain;
    }
    if (high && good) factor_ += chart_.heightStep;

    const int other = 1 - o.who;
    double length;
    if (kind_ == Kind::Versus) length = good && o.button == Button::A ? kShort : kLong;   // where he lands sends the other
    else length = place_[other] == kInner ? kShort : kLong;                              // the original: your own place
    launch(other, o.tick, f.due, length, !good);
}

// at: when he is thrown; from: the beat that landing belonged to, which the flight is counted from.
void Rally::launch(int who, double at, double from, double length, bool tumble) {
    Flight f;
    f.who = who;
    f.from = place_[who];
    f.launch = at;
    f.length = length;
    f.due = from + length;
    f.tumble = tumble;
    const bool high = zone_ >= 0 && chart_.high[zone_].high;
    f.high = high && f.from == kOuter && length == kLong;
    f.factor = f.high ? factor_ : 1;
    if (kind_ == Kind::Versus) {
        f.last = f.due > chart_.lastDue();
        if (f.last) f.to = who == kLeft ? kGround : kOuter;
    } else {
        const size_t i = flights_.size();   // the chart's landings come in the order of our flights
        f.to = i < chart_.landings.size() ? chart_.landings[i].to : kOuter;
        f.last = i + 1 >= chart_.landings.size();
    }
    flights_.push_back(f);

    const int left = who == kLeft ? snd::kJumpLeft : 0;
    sound((length == kShort ? snd::kJumpShort : f.high ? snd::kJumpHigh : snd::kJumpLong) + left, at);
    const Landed& thrower = landed_.back();
    const bool voiced = thrower.who == kLeft || thrower.judge == Judge::Perfect || thrower.judge == Judge::Good;
    if (voiced) {
        const int voice = (length == kShort ? snd::kVoiceShort : snd::kVoiceLong) + (thrower.who == kLeft ? snd::kVoiceLeft : 0);
        sound(voice, at);
        sound(voice + snd::kSecond, f.due - length / 2);   // half way, on the beat however late the throw was
    }
    if (f.high && who == kRight) sound(snd::kAnnounce, from + kBeat);

    if (!f.last && !remote_[who] && std::abs(stray_[who] - f.due) <= chart_.window[3]) {   // he pressed before we knew
        const double tick = stray_[who];
        stray_[who] = -1e9;
        strayUntil_[who] = strayBefore_[who];
        press(who, strayButton_[who], tick);
    }
}

double Rally::accuracy() const {
    const int judged = tally_[0].judged() + tally_[1].judged();
    return judged ? (tally_[0].points() + tally_[1].points()) / judged : 0.0;
}

int Rally::winner() const { return misses(0) < misses(1) ? 0 : misses(1) < misses(0) ? 1 : -1; }

Robot::Robot(int who, unsigned seed, Level level, double ahead) : who_(who), ahead_(ahead), random_(seed), level_(level) {
    share_ = level == Level::Easy ? 0.20 + 0.05 * chance() : level == Level::Medium ? 0.08 + 0.04 * chance()
             : level == Level::Hard ? 0.04 + 0.03 * chance() : 0;
    owed_ = chance();
    if (level == Level::Master) missFrom_ = (8 + 176 * chance()) * kBeat;
}

void Robot::update(Rally& match, double tick) {
    const Flight* f = match.current();
    if (!f || f->who != who_ || f->last || f->due == decided_ || tick < f->due - ahead_) return;
    decided_ = f->due;
    owed_ += share_;
    // A share of the landings, at irregular places.
    if (owed_ >= 1 && chance() < 0.7) { owed_ -= 1; return; }
    if (f->due >= missFrom_) { missFrom_ = 1e18; return; }
    if (left_-- <= 0) {
        button_ = button_ == Button::A ? Button::B : Button::A;
        left_ = static_cast<int>(random_() % 4);
    }
    match.press(who_, button_, f->due);
}

}  // namespace seesaw
