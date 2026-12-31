// SPDX-License-Identifier: GPL-3.0-or-later
// Rules tests on a made-up song. With a folder argument, also plays the imported song with simulated players.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

#include "../src/calibrate.h"
#include "song.h"

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

struct Press { int who; Button b; double t; };

static void play(Match& m, std::vector<Press> list, double until, std::vector<SoundRequest>* sounds = nullptr) {
    std::stable_sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.t < b.t; });
    size_t n = 0;
    for (double t = -300; t < until && !m.finished(); t += 2.4) {
        while (n < list.size() && list[n].t <= t) { m.press(list[n].who, list[n].b, list[n].t); ++n; }
        m.update(t);
        auto s = m.takeSounds();
        if (sounds) sounds->insert(sounds->end(), s.begin(), s.end());
    }
}

static std::vector<Press> perfect(const Song& s, double shift = 0) {
    std::vector<Press> out;
    for (const Exchange& e : s.exchanges) {
        // Either button must do for any shot, so mix them.
        out.push_back({1, out.size() % 3 ? Button::A : Button::B, e.hit + shift});
        out.push_back({0, out.size() % 5 ? Button::B : Button::A, e.answer + shift});
    }
    return out;
}

static void edges(const Song& s) {
    const double due = s.exchanges[0].hit;
    struct { double at; Judge want; } cases[] = {
        {-10, Judge::Near}, {-8.5, Judge::Near}, {-8, Judge::Good}, {-4.5, Judge::Perfect}, {0, Judge::Perfect},
        {2.5, Judge::Perfect}, {3, Judge::Good}, {6, Judge::Good}, {6.5, Judge::Near}, {9, Judge::Near}};
    for (auto& c : cases) {
        Match m(s, Mode::CoopEasy);
        m.update(due - 20);
        m.takeEvents();
        m.press(1, Button::A, due + c.at);
        bool found = false;
        for (auto& e : m.takeEvents()) if (e.type == Event::Judged) { found = true; CHECK(e.judge == c.want); }
        CHECK(found);
    }
    for (double at : {-10.5, 9.5}) {
        Match m(s, Mode::CoopEasy);
        m.update(due - 20);
        m.press(1, Button::A, due + at);
        CHECK(m.tally(1).judged() == 0);
    }
}

// Punishing mode on two PCs: everything reaches the other one some ticks later (a pretend delay). Player 2 serves, player 1
// presses once, `press` ticks from that hit, then tries to answer on the beat. Both PCs must come to what one PC would.
static void lateNews(const Song& s) {
    for (double delay : {0.0, 8.0, 20.0, 30.0, 44.0})
        for (double press : {-6.0, 3.0, 12.0, 25.0, 42.0}) {
            Match a(s, Mode::Versus, 1, 5), b(s, Mode::Versus, 1, 5), one(s, Mode::Versus, 1, 5);
            a.setPunishing(true); b.setPunishing(true); one.setPunishing(true);
            a.setRemote(1); b.setRemote(0);
            struct News { double at; Match* to; Outcome o; };
            std::vector<News> way;
            int early[3] = {};
            const double serve = s.exchanges.front().hit, answer = serve + Match::kBeat;
            for (double x = -200; x < answer + 80; x += 1) {
                if (x == serve) { b.press(1, Button::A, x); one.press(1, Button::A, x); }
                if (x == serve + press) { a.press(0, Button::A, x); one.press(0, Button::A, x); }
                if (x == answer) { a.press(0, Button::A, x); one.press(0, Button::A, x); }
                for (const Outcome& o : a.takeOutcomes()) way.push_back({x + delay, &b, o});
                for (const Outcome& o : b.takeOutcomes()) way.push_back({x + delay, &a, o});
                for (size_t i = 0; i < way.size(); ++i)
                    if (way[i].at <= x) { CHECK(way[i].to->apply(way[i].o)); way.erase(way.begin() + i--); }
                a.update(x); b.update(x); one.update(x);
                Match* all[3] = {&a, &b, &one};
                for (int i = 0; i < 3; ++i) {
                    for (const Event& e : all[i]->takeEvents()) early[i] += e.type == Event::Early && e.who == 0;
                    all[i]->takeSounds();
                }
            }
            const bool punished = press > 0 && press < 40;   // pressed while it was on its way; 42 is in time, and never TOO EARLY on either PC
            const bool fine = early[0] == int(punished) && early[1] == int(punished) && early[2] == int(punished) && a.misses(0) == b.misses(0) && a.misses(0) == one.misses(0) && one.misses(0) == int(punished);
            CHECK(fine);
            if (!fine) std::printf("  delay %.0f, pressed %.0f: TOO EARLY shown on the presser's PC %d, the rival's %d, one PC %d; misses %d, %d, %d\n",
                                   delay, press, early[0], early[1], early[2], a.misses(0), b.misses(0), one.misses(0));
        }
}

// Copycat: who adds, the order, what loses the point, the loop, and where the computer forgets.
static void copycat(const Song& s) {
    constexpr double kBeat = Match::kBeat;
    constexpr Button A = Button::A, B = Button::B;
    {
        Match m(s, Mode::Copycat, 0);
        CHECK(m.missLimit() == Match::kCopyLimit && duel(m.mode()));
        double t = -300;
        std::vector<Event> events;
        std::vector<SoundRequest> sounds;
        const auto run = [&](double until) {
            while (t < until) {
                m.update(t += 1);
                for (const Event& e : m.takeEvents()) events.push_back(e);
                for (const SoundRequest& r : m.takeSounds()) sounds.push_back(r);
            }
        };
        const auto next = [&](Button b, double off = 0) {   // whoever has the turn hits; the plane
            while (!m.expected(0) && !m.expected(1)) run(t + 1);
            const int who = m.expected(0) ? 0 : 1;
            const double due = m.due(who);
            run(due + off);
            m.press(m.turn(), b, due + off);
            run(t + 1);
            return who;
        };
        const double first = s.exchanges[0].hit;
        const auto after = [&](double tick) { return std::round((tick + Match::kHandOver) / (4 * kBeat)) * 4 * kBeat; };   // on a bar line
        CHECK(m.speed() == 1 && m.turn() == 0 && m.server() == 0 && m.adding() && m.listLength() == 0);
        run(first);
        m.press(1, A, first);                                                                     // not their turn: nothing at all
        CHECK(m.plane() == 0 && m.takeEvents().empty() && m.takeOutcomes().empty());
        CHECK(next(A) == 0 && m.listLength() == 1 && !m.adding() && m.listStep() == 0 && m.listShot() == Shot::Fast);
        CHECK(m.turn() == 1 && m.server() == 0 && m.due(0) == after(first + kBeat) && std::fmod(m.due(0), 4 * kBeat) == 0);              // caught, a count; from the same plane
        run(m.due(0) - 1);
        CHECK(std::count_if(events.begin(), events.end(), [&](auto& e) { return e.type == Event::Catch && e.who == 1 && e.tick == first + kBeat; }) == 1);
        const double second = m.due(0);
        CHECK(next(A) == 0 && m.adding() && m.turn() == 1 && m.due(1) == second + kBeat);         // player 2, the left plane, then
        CHECK(next(B) == 1 && m.listLength() == 2 && m.listStep() == 0 && m.turn() == 0);         // the right one, and a slow shot added
        CHECK(m.tally(0).perfect == 1 && m.tally(1).perfect == 2);                                // counted for the player
        CHECK(m.due(0) == after(second + 3 * kBeat));
        CHECK(next(A) == 0 && m.listShot() == Shot::Slow && !m.adding());                         // player 1 plays all of it
        CHECK(next(B) == 1 && m.adding() && m.plane() == 0 && m.turn() == 0);
        CHECK(next(A) == 0 && m.listLength() == 3 && m.turn() == 1);
        CHECK(next(A) == 0 && m.listShot() == Shot::Slow && m.plane() == 1);
        CHECK(m.misses(0) == 0 && m.misses(1) == 0 && m.bestList() == 3 && m.totalHits() == 7);
        events.clear();
        const double wrongDue = m.due(1);
        CHECK(next(A, 1) == 1);                                                    // on time, but it was SLOW
        CHECK(m.misses(1) == 1 && m.listLength() == 3 && m.listStep() == 0 && m.retrying() && m.bestList() == 3 && m.rally() == 0 && m.totalHits() == 7);
        CHECK(m.turn() == 1 && !m.expected(1) && m.serving(0) && m.due(0) == Match::onBar(wrongDue + Match::kRetry) && std::fmod(m.due(0), 4 * kBeat) == 0);   // the same player again, the same list from its start
        const auto wrong = std::find_if(events.begin(), events.end(), [](auto& e) { return e.type == Event::Wrong; });
        CHECK(wrong != events.end() && wrong->by == 1 && wrong->shot == Shot::Slow);
        CHECK(std::count_if(events.begin(), events.end(), [](auto& e) { return e.type == Event::Pop; }) == 1);
        CHECK(std::count_if(events.begin(), events.end(), [](auto& e) { return e.type == Event::Hit || e.type == Event::Drop; }) == 0);
        CHECK(next(A) == 0 && next(B) == 1 && next(A) == 0 && m.adding() && m.retrying() && m.plane() == 1);
        run(m.due(1) + 30);                                                        // a miss on the shot to add: nothing is added
        CHECK(m.misses(1) == 2 && m.listLength() == 3 && m.listStep() == 0 && m.serving(0) && m.turn() == 1);
        CHECK(next(A) == 0 && next(B) == 1 && next(A) == 0 && next(B) == 1);       // the third try: right, and one added
        CHECK(m.listLength() == 4 && m.turn() == 0 && !m.retrying() && m.serving(0));
        CHECK(next(A) == 0 && next(B, -9) == 1);                                   // too early is a miss, whatever the button
        CHECK(m.misses(0) == 1 && m.misses(1) == 2 && m.listLength() == 4 && m.turn() == 0 && m.serving(0));   // player 1's, though the right plane's
        CHECK(next(A) == 0 && next(B) == 1 && next(A) == 0 && next(B) == 1 && next(A) == 0);
        CHECK(m.listLength() == 5 && m.turn() == 1 && next(B) == 0);               // the third miss ends it
        CHECK(m.misses(1) == 3);
        run(t + 4 * kBeat);
        CHECK(m.finished() && m.winner() == 0);
    }
    for (bool rising : {false, true}) {   // nobody forgets: round and round the song, the list only grows
        Match m(s, Mode::Copycat, 1, 1, rising);
        Cpu one(0, 1, 0.0, 9), two(1, 2, 0.0, 9);
        one.setLevel(Level::Perfect); two.setLevel(Level::Perfect);
        int counted = 0;
        bool right = true;
        for (double x = -200; x < 5 * Song::kLoop; x += 1) {
            one.update(m, x); two.update(m, x); m.update(x); m.takeEvents();
            for (const SoundRequest& r : m.takeSounds())   // "1" on a bar line, of the song's own bars in every lap; then 2, 3, 4. The first turn is where the song has it
                for (int i = 0; i < 4; ++i)
                    if (r.tick > s.exchanges[0].hit && r.sound == s.rules[m.row(r.tick)].count[i]) { ++counted; right = right && std::fmod(Song::looped(r.tick + kBeat / 2), 4 * kBeat) == i * kBeat; }
        }
        if (!right || counted <= 80) std::printf("count: %d sounds, on the bar %d\n", counted, right);
        CHECK(right && counted > 80);   // the end may cut a count short
        CHECK(!m.tempo().rising && m.speed() == 1);
        CHECK(!m.finished() && m.misses(0) == 0 && m.misses(1) == 0 && m.bestList() > 20);
    }
    static const int low[] = {4, 7, 11, 18}, high[] = {6, 10, 15, 24};
    for (int level = 0; level < 4; ++level) {
        int least = 1000, most = 0;   // the first time
        for (unsigned seed = 0; seed < 30; ++seed) {
            Match m(s, Mode::Copycat, seed % 2, 10);
            const int me = seed / 2 % 2;
            Cpu cpu(me, seed, 0.0), other(1 - me, seed + 1000, 0.0);
            cpu.setLevel(static_cast<Level>(level));
            other.setLevel(Level::Perfect);
            size_t length = 0, before = 0;
            for (double x = -200; x < 1e6 && !m.finished(); x += 1) {
                cpu.update(m, x); other.update(m, x); m.update(x); m.takeSounds();
                for (const Event& e : m.takeEvents())
                    if (e.type == Event::Wrong) {
                        CHECK(e.by == me);
                        CHECK(length > before);                    // never twice at the same list: the next try goes well
                        if (!before) least = std::min(least, static_cast<int>(length)), most = std::max(most, static_cast<int>(length));
                        before = length;
                    }
                length = m.listLength();
            }
            CHECK(m.finished() && m.misses(me) == 10 && m.misses(1 - me) == 0);
        }
        std::printf("copycat, computer level %d: first forgot at a list of %d to %d\n", level, least, most);
        CHECK(least >= low[level] && most <= high[level] + 1 && most > least);   // a player meets only every second length
    }
    for (bool punishing : {false, true}) {   // punishing works as in competitive
        Match m(s, Mode::Copycat, 1);
        m.setPunishing(punishing);
        for (double x = -200; x < s.exchanges[0].hit; x += 1) m.update(x);
        m.press(1, Button::A, s.exchanges[0].hit);
const double due = m.due(1);                               // player 1's turn, from the right plane
        for (double x = s.exchanges[0].hit; x < due; x += 1) m.update(x);
        m.press(0, Button::A, due);
        m.press(0, Button::A, due + 0.5 * kBeat);                  // on its way to the left one
        CHECK(m.expected(0) && m.lost(0) == punishing);
    }
}

// Sabotage: hits one exchange at a time, so late or early by what the test says. none: let it drop.
static void sabotage(const Song& s) {
    constexpr double kBeat = Match::kBeat, none = 1000;
    for (bool rising : {false, true}) {
        Match m(s, Mode::Versus, 1, 1000, rising);   // a challenge, so the song does not end
        m.setSabotage(true);
        std::vector<Outcome> all;
        double t = -300;
        const auto next = [&](double one, double two) {   // until the expected player has hit or missed; their number
            while (!m.expected(0) && !m.expected(1)) m.update(t += 1);
            const int who = m.expected(0) ? 0 : 1;
            const double due = m.due(who), off = who ? two : one;
            if (off == none) {
                while (m.expected(who) && m.due(who) == due) m.update(t += 1);
            } else {
                t = std::max(t, due + off);
                m.press(who, Button::A, due + off);
            }
            for (const Outcome& o : m.takeOutcomes()) all.push_back(o);
            return std::pair(who, due);
        };
        next(0, 0);   // player 2 serves
        CHECK(m.meter(1) == 0 && m.meter(0) == 0);
        for (int i = 1; i < Match::kMeterFull; ++i) { next(0, 5); CHECK(m.meter(0) == i); next(0, 5); CHECK(m.meter(1) == 0 && m.meter(0) == i); }   // Good: nothing
        CHECK(m.attacks().empty());
        const double due = next(0, 5).second;   // the fifth Perfect
        CHECK(m.meter(0) == 0 && m.attacks().size() == 1);
        const Attack first = m.attacks()[0];
        CHECK(first.victim == 1 && first.start == due + 4 * kBeat && first.end == first.start + 16 * kBeat);
        CHECK(m.warningOn(1, first.start - 1) && !m.attackOn(1, first.start - 1) && !m.warningOn(0, first.start - 1) && m.attackOn(1, first.start) && !m.attackOn(1, first.end));
        CHECK(m.strength(1, first.kind, first.start) == 0 && m.strength(1, first.kind, first.start + kBeat) == 1 && m.strength(1, first.kind, first.end - kBeat / 2) == 0.5f);
        for (int i = 0; i < 40; ++i) { next(0, 5); next(0, 5); }
        CHECK(m.attacks().size() >= 4);
        for (size_t i = 1; i < m.attacks().size(); ++i)   // one after another, never the same twice running
            CHECK(m.attacks()[i].victim == 1 && m.attacks()[i].start == m.attacks()[i - 1].end && m.attacks()[i].kind != m.attacks()[i - 1].kind);
        while (next(0, 0).first != 0) {}
        next(0, 0); next(0, 0);
        CHECK(m.meter(0) > 0 && m.meter(1) > 0);
        next(0, 8);                             // player 2: too late
        CHECK(m.meter(1) == 0 && m.meter(0) > 0);
        const int was = m.meter(1);
        next(0, 0);                             // and their own serve after it does not count
        CHECK(m.meter(1) == was);
        next(none, 0);                          // player 1 lets one go
        CHECK(m.meter(0) == 0);

        Match other(s, Mode::Versus, 1, 1000, rising);   // told only what happened, as the other PC is
        other.setSabotage(true);
        other.setRemote(0);
        other.setRemote(1);
        for (const Outcome& o : all) CHECK(other.apply(o));
        CHECK(other.attacks() == m.attacks() && other.meter(0) == m.meter(0) && other.meter(1) == m.meter(1));
    }
    bool seen[4] = {};
    {
        Match m(s, Mode::Versus, 1, 1000);
        m.setSabotage(true);
        Cpu one(0, 1, 0.0), two(1, 2, 0.0);
        for (double x = -200; x < 30000; x += 1) { one.update(m, x); two.update(m, x); m.update(x); }
        CHECK(m.attacks().size() > 10);
        for (const Attack& a : m.attacks()) seen[static_cast<int>(a.kind)] = true;
    }
    CHECK(seen[0] && seen[1] && seen[2] && seen[3]);
    // Off, or on with nobody troubled into missing: the same match, press for press and sound for sound.
    std::vector<double> heard[2];
    for (int on = 0; on < 2; ++on) {
        Match m(s, Mode::Versus);
        m.setSabotage(on != 0);
        Cpu one(0, 1, 0.0), two(1, 2, 0.0);
        one.setLevel(Level::Perfect); two.setLevel(Level::Perfect);
        for (double x = -200; x < 1e6 && !m.finished(); x += 1) {
            one.update(m, x); two.update(m, x); m.update(x);
            for (auto& r : m.takeSounds()) { heard[on].push_back(r.sound); heard[on].push_back(r.tick); }
            for (auto& o : m.takeOutcomes()) { heard[on].push_back(o.tick); heard[on].push_back(static_cast<int>(o.judge)); }
        }
        CHECK(m.finished() && m.attacks().empty() == !on && !m.attackOn(0, m.attacks().empty() ? 0 : m.attacks().back().start) && !m.attackOn(1, m.attacks().empty() ? 0 : m.attacks().back().start));
    }
    CHECK(heard[0] == heard[1]);
    Match coop(s, Mode::CoopEasy);
    coop.setSabotage(true);
    CHECK(!coop.sabotage());
    Match copy(s, Mode::Copycat);
    copy.setSabotage(true);
    CHECK(!copy.sabotage());
    // The computer needs more hits. How much of a song a person spends sabotaged, for one who never misses.
    for (Level level : {Level::Easy, Level::Medium, Level::Hard, Level::Master, Level::Perfect}) {
        double beats = 0;
        size_t count = 0;
        for (unsigned seed = 0; seed < 40; ++seed) {
            Match m(s, Mode::Versus, 1, 1000);
            m.setSabotage(true);
            const int full = Match::kCpuMeterFull[static_cast<int>(level)];
            m.setMeterFull(0, full);
            Cpu cpu(0, seed, 0.0), person(1, seed + 100, 0.0);
            cpu.setLevel(level);
            person.setLevel(Level::Perfect);
            for (double x = -200; x < 292 * 48; x += 4) {
                cpu.update(m, x); person.update(m, x); m.update(x); m.takeSounds(); m.takeEvents();
                CHECK(m.meter(0) < full && m.meter(1) < Match::kMeterFull);
                if (m.attackOn(1, x)) beats += 4 / 48.0;
            }
            for (const Attack& a : m.attacks()) count += a.victim == 1;
        }
        std::printf("against computer level %d: %.1f sabotages in 292 beats, %.0f%% of the time\n", static_cast<int>(level), count / 40.0, beats / 40 / 292 * 100);
        CHECK(beats / 40 / 292 > 0.03 && beats / 40 / 292 < 0.4);
    }
    // A sabotaged computer misses about twice as often; one that never misses still does not.
    for (Level level : {Level::Easy, Level::Medium, Level::Hard, Level::Master}) {
        int missed[2] = {};
        for (unsigned seed = 0; seed < 40; ++seed)
            for (int on = 0; on < 2; ++on) {
                Match m(s, Mode::Versus, 1, 1000);
                m.setSabotage(on != 0);
                Cpu weak(0, seed, 0.0), sure(1, seed + 100, 0.0);
                weak.setLevel(level);
                sure.setLevel(Level::Perfect);
                for (double x = -200; x < 20000; x += 4) { weak.update(m, x); sure.update(m, x); m.update(x); m.takeSounds(); m.takeEvents(); }
                missed[on] += m.misses(0);
                CHECK(m.misses(1) == 0);
            }
        std::printf("computer level %d: %d misses, %d with sabotage on\n", static_cast<int>(level), missed[0], missed[1]);
        CHECK(missed[1] > missed[0] * 1.4 && missed[1] < missed[0] * 2.3);
    }
}

// Calibration: presses along a beat, with mistakes, and what is measured.
static void calibration() {
    unsigned seed = 1;
    const auto noise = [&] { return seed = seed * 1664525u + 1013904223u, (seed >> 8) % 2001 / 1000.0 - 1; };   // -1 to 1
    const auto play = [&](double late, double uneven, int leaveOut, int& ms, int wild = 0) {
        Taps t;
        t.secondsPerTick = 0.00687;
        for (int k = 0; k < Taps::kBeats; ++k) {
            const double at = Taps::beat(k) + (late + uneven * noise()) / 1000 / t.secondsPerTick;
            if (k >= Taps::kCountIn && k < Taps::kCountIn + leaveOut) continue;
            if (k >= Taps::kBeats - wild) { t.press(at + 0.17 / t.secondsPerTick); continue; }
            t.press(at);
            t.press(at + 0.05 / t.secondsPerTick);   // a bounce: only the first counts
        }
        return t.result(ms);
    };
    for (int late = Taps::kLeast; late <= Taps::kMost; late += 5) {
        int ms = 1000;
        CHECK(play(late, 0, 0, ms) == Taps::Fine && ms == late);
        CHECK(play(late, 0, 6, ms) == Taps::Fine && ms == late);       // ten are enough
        CHECK(play(late, 0, 0, ms, 4) == Taps::Fine && ms == late);    // four that went wrong are left out
        CHECK(play(late, 0, 7, ms) == Taps::TooFew);
        if (late > Taps::kLeast + 20 && late < Taps::kMost - 20) CHECK(play(late, 30, 0, ms) == Taps::Fine && std::abs(ms - late) <= 20);   // a person
    }
    int ms = 0;
    CHECK(play(380, 0, 0, ms) == Taps::TooFar && play(-140, 0, 0, ms) == Taps::TooFar && play(100, 160, 0, ms) == Taps::Uneven);
    Taps t;
    CHECK(t.result(ms) == Taps::TooFew);
}

int main(int argc, char** argv) {
    const Song s = madeUp();
    edges(s);
    lateNews(s);
    copycat(s);
    calibration();
    sabotage(s);
    for (Mode mode : {Mode::CoopTraining, Mode::CoopEasy, Mode::CoopMemory}) {
        Match m(s, mode);
        std::vector<SoundRequest> sounds;
        play(m, perfect(s), s.endTick + 500, &sounds);
        CHECK(m.finished());
        CHECK(std::abs(m.accuracy() - 100) < 1e-9);
        CHECK(std::count_if(sounds.begin(), sounds.end(), [](auto& r) { return r.sound == 31; }) == 10);  // the calls play by themselves
    }
    {   // nobody plays
        Match m(s, Mode::CoopEasy);
        play(m, {}, s.endTick + 500);
        CHECK(m.finished() && m.accuracy() == 0);
        CHECK(m.tally(1).missed == 40 && m.tally(0).voided == 40 && m.tally(0).missed == 0);
    }
    {   // everything 5 ticks late: good, not perfect
        Match m(s, Mode::CoopEasy);
        play(m, perfect(s, 5), s.endTick + 500);
        CHECK(m.tally(0).good == 40 && m.tally(1).good == 40 && std::abs(m.accuracy() - 95) < 1e-9);
    }
    {   // player 2 misses one: it costs the pair, not player 1
        Match m(s, Mode::CoopMemory);
        auto list = perfect(s);
        list.erase(std::remove_if(list.begin(), list.end(), [&](auto& p) { return p.who == 1 && p.t == s.exchanges[2].hit; }), list.end());
        play(m, list, s.endTick + 500);
        CHECK(m.tally(1).missed == 1 && m.tally(0).voided == 1 && m.tally(0).perfect == 39);
        CHECK(std::abs(m.accuracy() - 97.5) < 1e-9 && std::abs(m.tally(0).percent() - 100) < 1e-9);
    }
    {   // player 1 misses once: only one toss more than the opening one, player 2 unaffected
        Match m(s, Mode::CoopEasy);
        auto list = perfect(s);
        list.erase(std::remove_if(list.begin(), list.end(), [&](auto& p) { return p.who == 0 && p.t == s.exchanges[5].answer; }), list.end());
        std::stable_sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.t < b.t; });
        size_t n = 0; int tosses = 0;
        for (double t = -300; !m.finished(); t += 2.4) {
            while (n < list.size() && list[n].t <= t) { m.press(list[n].who, list[n].b, list[n].t); ++n; }
            m.update(t);
            for (auto& e : m.takeEvents()) if (e.type == Event::Toss) ++tosses;
        }
        CHECK(tosses == 2 && m.tally(0).missed == 1 && m.tally(1).perfect == 40);
    }
    {   // a stray press narrows the next window
        Match m(s, Mode::CoopEasy);
        const double due = s.exchanges[0].hit;
        m.press(1, Button::A, due - 30);
        m.press(1, Button::A, due + 3);
        CHECK(m.tally(1).nearly == 1);
    }
    {   // an early hit is heard 70% of the earliness later
        Match m(s, Mode::CoopMemory);
        const double due = s.exchanges[0].hit;
        m.press(1, Button::A, due - 5);
        bool ok = false;
        for (auto& r : m.takeSounds()) if (r.sound == 20) ok = std::abs(r.tick - (due - 1.5)) < 1e-9;
        CHECK(ok);
    }
    {   // versus: misses never end it early, one miss per shuttle
        Match m(s, Mode::Versus, 0);
        play(m, {}, 1e5);
        CHECK(m.finished() && m.misses(0) > 3 && m.misses(1) == 0 && m.winner() == 1 && m.now() >= s.endTick);
    }
    {   // versus: the shot chosen sets the answer's beat
        Match m(s, Mode::Versus, 0);
        const double d = s.exchanges[0].hit;
        m.update(d - 10);
        m.press(0, Button::B, d);
        int calls = 0;
        for (auto& r : m.takeSounds()) if (r.sound == 310 && r.tick == d) ++calls;
        CHECK(calls == 1);   // the call without its pickup, started by the press
        m.press(1, Button::A, d + 48);   // too soon: a stray press, not a miss
        CHECK(m.misses(1) == 0 && m.tally(1).judged() == 0);
        m.update(d + 97);
        m.press(1, Button::A, d + 97);
        CHECK(m.tally(1).judged() == 1 && m.misses(1) == 0);
        m.press(0, Button::A, d + 144);
        CHECK(m.tally(0).perfect == 2);
    }
    for (Hide hide : {Hide::Off, Hide::Calls, Hide::Swing, Hide::Hit}) {   // the rival is on another PC and the news is 10 ticks late
        const double d = s.exchanges[0].hit;
        const auto at = [](const std::vector<SoundRequest>& v, int id, double from, double to) {
            return std::count_if(v.begin(), v.end(), [&](auto& r) { return r.sound == id && r.tick >= from && r.tick <= to; });
        };
        const auto run = [&](std::vector<Outcome> news, double until) {
            Match m(s, Mode::Versus, 0);
            m.setRemote(0);
            m.setHide(hide);
            std::vector<SoundRequest> all;
            size_t n = 0;
            for (double t = d - 200; t < until; t += 1) {
                if (n < news.size() && t >= news[n].tick + 10) CHECK(m.apply(news[n++]));
                m.update(t);
                for (auto& r : m.takeSounds()) all.push_back({r.sound, std::max(r.tick, t), r.volume});   // nothing starts in the past
            }
            return all;
        };
        const auto slow = run({{0, Button::B, Judge::Perfect, d, d}}, d + 60);
        CHECK(at(slow, 310, d, d + 60) == (hide == Hide::Off));
        CHECK(at(slow, 311, d + 9, d + 12) == (hide != Hide::Off) && at(slow, 312, d + 46, d + 46) == (hide != Hide::Off));
        CHECK(at(slow, 10, d, d) == (hide == Hide::Hit) && at(slow, 11, d, d + 12) == 1);   // guessed fast, was slow: the right sound follows
        const auto fast = run({{0, Button::A, Judge::Perfect, d, d}}, d + 40);
        CHECK(at(fast, 10, d - 9, d + 40) == 1 && at(fast, 10, d, d) == (hide == Hide::Hit) && at(fast, 11, d - 9, d + 40) == 0);
        const auto miss = run({{0, Button::A, Judge::Miss, d + 12, d}}, d + 40);   // below Hit, a miss never sounds like a hit
        CHECK(at(miss, 10, d - 9, d + 40) + at(miss, 11, d - 9, d + 40) == (hide == Hide::Hit));
        for (int row = 0; row < static_cast<int>(s.rules.size()); ++row) {   // the voice and the call never play on a miss, at any level
            const Rule& r = s.rules[row];
            for (int id : {r.voice, r.change, r.change * 10, r.change * 10 + 1, r.change * 10 + 2}) CHECK(at(miss, id, d - 9, d + 40) == 0);
        }
    }
    for (int limit : {1, 3}) {   // challenge: no end of the song, only the misses count
        Match m(s, Mode::Versus, 1, limit);
        double t = -200, missed = -1;
        const auto run = [&](double until, bool one, bool two) {
            for (; t < until && !m.finished(); t += 1)  {
                for (int who = 0; who < 2; ++who)
                    if (m.expected(who) && t >= m.due(who) && (who ? two : one)) m.press(who, Button::A, m.due(who));
                m.update(t);
                for (auto& e : m.takeEvents()) if (e.type == Event::Drop) missed = e.tick;
            }
        };
        run(100000, true, true);   // seven laps
        CHECK(!m.finished() && m.misses(0) == 0 && m.misses(1) == 0 && m.tally(0).perfect > 1000);
        run(1e6, true, false);     // now player 2 stops hitting
        CHECK(m.finished() && m.misses(1) == limit && m.misses(0) == 0 && m.winner() == 0 && t - missed < 3 * 48);
        CHECK(!m.expected(0) && !m.expected(1));
    }
    CHECK(Song::looped(14015) == 14015 && Song::looped(14016) == 960 && Song::looped(14016 + 2 * 13056 + 5) == 965);
    {   // the speeding-up challenge
        const Tempo t = s.tempo(true), flat = s.tempo(false);
        CHECK(t.speed(-400) == 0.5 && t.speed(36 * 48 - 1) == 0.5 && t.speed(36 * 48) == 0.6 && t.speed(180 * 48 - 1) == 1.4 && t.speed(180 * 48) == 1.5 && t.speed(1e6) == 1.5);
        for (double x = -400; x < 30000; x += 7.3) CHECK(std::abs(t.tick(t.seconds(x)) - x) < 1e-6 && std::abs(flat.tick(flat.seconds(x)) - x) < 1e-6);
        for (double x = 100; x < 20000; x += 1) CHECK(std::abs((t.seconds(x + 1) - t.seconds(x)) * t.speed(x + 0.5) - s.secondsPerTick) < 1e-9);
        for (Mode mode : {Mode::CoopTraining, Mode::CoopEasy, Mode::CoopMemory, Mode::Versus}) {   // every mode can speed up, and still ends
            Match all(s, mode, 1, 0, true);
            Cpu one(0, 1, 0.0, 9), two(1, 2, 0.0, 9);
            std::vector<SoundRequest> heard;
            double x = -200;
            for (; x < 1e6 && !all.finished(); x += 1) {
                one.update(all, x); two.update(all, x); all.update(x);
                for (auto& r : all.takeSounds()) heard.push_back(r);
            }
            CHECK(all.finished() && x < s.endTick + 200 && all.misses(0) + all.misses(1) == 0 && all.tally(0).perfect > 30);
            if (mode == Mode::Versus) continue;
            const auto calls = [&](int id) { return std::count_if(heard.begin(), heard.end(), [&](auto& r) { return r.sound == id; }); };
            CHECK(calls(31) == 0 && calls(315) == 10 && calls(311) == 10 && calls(313) == 10 && calls(314) == 10);
        }
        Match m(s, Mode::Versus, 1, 1, true);
        std::vector<SoundRequest> all;
        double slowDue = -1, reached = 0;
        for (double x = -200; x < 1e6 && !m.finished(); x += 1) {
            for (int who = 0; who < 2; ++who) {
                if (!m.expected(who) || x < m.due(who)) continue;
                const double due = m.due(who);
                if (due > 300 * 48) continue;                                    // then both stop
                const bool slow = slowDue < 0 && due > 200 * 48;
                if (slow) slowDue = due;
                m.press(who, slow ? Button::B : Button::A, due + (due > 180 * 48 && !slow ? 8 : 0));   // late by more than the normal window of 6
            }
            m.update(x);
            for (auto& r : m.takeSounds()) all.push_back(r);
            if (!m.finished()) reached = x;
        }
        CHECK(m.misses(0) + m.misses(1) == 1 && reached > 300 * 48);   // up to 9 late is in time at 150%
        const auto once = [&](int id, double at) { return std::count_if(all.begin(), all.end(), [&](auto& r) { return r.sound == id && std::abs(r.tick - at) < 1e-6; }) == 1; };
        CHECK(once(311, slowDue) && once(313, slowDue + 45) && once(314, slowDue + 93));
    }
    for (unsigned seed = 0; seed < 20; ++seed) {   // Master in a challenge: one miss on each lap
        Match m(s, Mode::Versus, seed % 2, 50);
        Cpu cpu(0, seed, 0.0), person(1, seed + 1000, 0.05);
        cpu.setLevel(Level::Master);
        double x = -200;
        for (int lap = 0; lap < 5; ++lap) {
            for (; x < Song::kLoopEnd + Song::kLoop * lap; x += 2) { cpu.update(m, x); person.update(m, x); m.update(x); m.takeSounds(); m.takeEvents(); }
            CHECK(m.misses(0) == lap + 1);
        }
    }
    for (bool punishing : {false, true}) {   // punishing: the first press too early is the only one
        Match m(s, Mode::Versus, 0);
        m.setPunishing(punishing);
        for (double x = -200; x < m.due(0) - 30; x += 1) m.update(x);
        m.press(0, Button::A, m.due(0) - 30);        // during the count-in, before the toss: free
        CHECK(!m.lost(0));
        m.press(0, Button::B, m.due(0));
        CHECK(m.expected(1) && m.misses(0) == 0);
        const double due = m.due(1);
        m.press(0, Button::A, due - 90);             // the one who has just hit: free
        CHECK(!m.lost(0) && !m.lost(1));
        m.press(1, Button::A, due - 60);
        CHECK(m.lost(1) == punishing && m.misses(1) == 0);
        m.press(1, Button::A, due - 40);
        m.press(1, Button::A, due);
        for (double x = due; x < due + 20; x += 1) m.update(x);
        CHECK(m.misses(1) == (punishing ? 1 : 0) && m.tally(1).perfect == (punishing ? 0 : 1));
        const auto events = m.takeEvents();
        CHECK(std::count_if(events.begin(), events.end(), [](auto& e) { return e.type == Event::Early; }) == (punishing ? 1 : 0));
        if (punishing) {                             // the next one is a new chance: the serve after the miss
            CHECK(m.serving(1) && !m.lost(1));
            const double serve = m.due(1);
            m.press(1, Button::A, serve - 20);       // the toss is in the air
            CHECK(m.lost(1));
        }
    }
    {   // the same in co-op
        Match m(s, Mode::CoopMemory);
        m.setPunishing(true);
        const Exchange &a = s.exchanges[0], &b = s.exchanges[1];
        for (double x = -200; x < a.hit; x += 1) m.update(x);
        m.press(1, Button::A, a.hit);
        m.press(1, Button::A, a.hit + 15);           // nothing is coming to player 2 yet: free
        CHECK(!m.lost(1));
        m.press(0, Button::A, a.answer - 20);        // too early
        CHECK(m.lost(0));
        m.press(0, Button::A, a.answer);
        for (double x = a.answer; x < b.hit - 12; x += 1) m.update(x);
        CHECK(m.tally(0).missed == 1 && !m.lost(1));
    }
    {   // the rally counter
        Match m(s, Mode::Versus, 0, 5);
        const auto hit = [&](int who) { m.press(who, Button::A, m.due(who)); };
        hit(0); hit(1); hit(0);
        CHECK(m.rally() == 3 && m.totalHits() == 3);
        m.press(1, Button::A, m.due(1) - 40);        // a stray press breaks nothing
        CHECK(m.rally() == 3);
        m.update(m.due(1) + 30);                     // missed
        CHECK(m.rally() == 0 && m.bestRally() == 3 && m.totalHits() == 3 && m.misses(1) == 1);
        hit(1); hit(0);
        CHECK(m.rally() == 2 && m.bestRally() == 3 && m.totalHits() == 5);
    }
    {   // training shows each player their own next shot
        Match m(s, Mode::CoopTraining);
        CHECK(m.nextForPlayer1() == 0 && m.nextForPlayer2() == 0);
        m.press(1, Button::A, s.exchanges[0].hit);
        CHECK(m.nextForPlayer1() == 0 && m.nextForPlayer2() == 1);
        m.press(0, Button::B, s.exchanges[0].answer);
        CHECK(m.nextForPlayer1() == 1 && m.nextForPlayer2() == 1);
        m.update(s.exchanges[1].hit + 40);   // player 2 misses: player 1 has nothing to return
        CHECK(m.nextForPlayer1() == 2 && m.nextForPlayer2() == 2);
    }
    {   // co-op has no challenge
        CHECK(Match(s, Mode::CoopEasy, 1, 5).missLimit() == 0);
    }
    {   // versus: a clean game to the end of the song is a draw
        Match m(s, Mode::Versus, 1);
        std::vector<Press> list;
        int who = 1;
        for (double t = s.exchanges[0].hit; t <= s.endTick - 96; t += 48, who = 1 - who) list.push_back({who, Button::A, t});
        play(m, list, 1e5);
        CHECK(m.finished() && m.winner() == -1 && m.misses(0) == 0 && m.now() >= s.endTick);
    }
    if (argc > 1) {
        const std::string dir = argv[1];
        const Song real = Song::load(Json::load(dir + "/chart.json"), Json::load(dir + "/scene.json"));
        CHECK(real.exchanges.size() == 120);
        CHECK(std::count_if(real.exchanges.begin(), real.exchanges.end(), [](auto& e) { return e.shot == Shot::Slow; }) == 24);
        CHECK(std::count_if(real.exchanges.begin(), real.exchanges.end(), [](auto& e) { return e.hasCall && e.hit - e.call.tick == 120; }) == 24);
        for (Mode mode : {Mode::CoopTraining, Mode::CoopEasy, Mode::CoopMemory}) {
            Match m(real, mode);
            std::vector<SoundRequest> sounds;
            play(m, perfect(real), 1e6, &sounds);
            CHECK(m.finished() && std::abs(m.accuracy() - 100) < 1e-9 && m.tally(0).perfect == 120 && m.tally(1).perfect == 120);
            std::printf("imported song, simulated perfect play: %.1f%%, %d + %d hits, %zu sounds\n",
                        m.accuracy(), m.tally(1).perfect, m.tally(0).perfect, sounds.size());
        }
        for (unsigned seed = 1; seed <= 200; ++seed) {   // the computer opponent against a flawless player 2
            Match m(real, Mode::Versus, seed % 2);
            Cpu cpu(0, seed), other(1, seed + 1000, 0.0);
            int run = 0, shortest = 99, changes = 0, slow = 0, hits = 0;
            Shot last = Shot::Fast;
            for (double t = -300; t < 1e6 && !m.finished(); t += 2.4) {
                cpu.update(m, t); other.update(m, t); m.update(t);
                for (auto& e : m.takeEvents()) {
                    if (e.type != Event::Hit || e.who != 0) continue;
                    ++hits; slow += e.shot == Shot::Slow;
                    if (hits > 1 && e.shot != last) { shortest = std::min(shortest, run); run = 0; ++changes; }
                    ++run; last = e.shot;
                }
            }
            CHECK(m.finished() && m.misses(1) == 0 && m.tally(0).perfect == hits);
            CHECK(m.misses(0) >= 1 && m.misses(0) * 4 < hits);
            CHECK(changes >= 5 && shortest >= 3);
            if (seed <= 5) std::printf("computer opponent %u: %d hits (%d slow), %d misses, %d changes of shot\n", seed, hits, slow, m.misses(0), changes);
        }
        // Every difficulty misses its share in every song, whatever the mode, the side and the skill of the person.
        for (Mode mode : {Mode::CoopTraining, Mode::Versus})
            for (int level = 0; level < 5; ++level) {
                static const double low[] = {0.20, 0.08, 0.04, 0, 0}, high[] = {0.25, 0.12, 0.07, 0, 0};
                double least = 1, most = 0;
                int outside = 0, games = 0;
                for (unsigned seed = 0; seed < 100; ++seed) {
                    Match m(real, mode, seed / 2 % 2);
                    const int me = seed % 2;
                    Cpu cpu(me, seed, 0.0), person(1 - me, seed + 1000, seed % 3 * 0.1);
                    cpu.setLevel(static_cast<Level>(level));
                    for (double x = -200; x < 20000 && !m.finished(); x += 2) { cpu.update(m, x); person.update(m, x); m.update(x); m.takeSounds(); m.takeEvents(); }
                    const auto& t = m.tally(me);
                    const double share = static_cast<double>(t.missed) / (t.perfect + t.good + t.nearly + t.missed);
                    ++games;
                    if (level == 3 ? t.missed != 1 : share < low[level] || share > high[level]) ++outside;
                    least = std::min(least, share); most = std::max(most, share);
                }
                std::printf("computer, level %d, %s: misses %.1f to %.1f%% of its shots, %d of %d games outside\n", level, mode == Mode::Versus ? "versus" : "co-op", least * 100, most * 100, outside, games);
                CHECK(outside == 0);
            }
        Match none(real, Mode::CoopEasy);
        play(none, {}, 1e6);
        CHECK(none.accuracy() == 0);
        Match late(real, Mode::CoopEasy);
        play(late, perfect(real, 5), 1e6);
        std::printf("same, every press 5 ticks (34 ms) late: %.1f%%\n", late.accuracy());
        CHECK(std::abs(late.accuracy() - 95) < 1e-9);
    }
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
