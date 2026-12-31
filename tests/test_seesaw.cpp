// SPDX-License-Identifier: GPL-3.0-or-later
// See-Saw's rules on the imported chart: test_seesaw [build\import_seesaw]. Without a chart it says so and passes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>

#include "../src/seesaw_rules.h"

using namespace seesaw;

static int failed = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

// Plays a whole song. choose(flight) gives the error of the press and the button, or false for no press.
template <class Choose>
static void play(Rally& m, Choose choose) {
    double pressAt = 1e18, decided = -1e9;
    Button button = Button::A;
    int who = 0;
    for (double t = m.chart().firstLaunch - 48; t <= m.chart().endTick; t += 1) {
        const Flight* f = m.current();
        if (f && !f->last && f->due != decided) {
            decided = f->due;
            double error = 0;
            who = f->who;
            pressAt = choose(*f, error, button) ? f->due + error : 1e18;
        }
        if (t >= pressAt) { m.press(who, button, pressAt); pressAt = 1e18; }
        m.update(t);
    }
}

// What must hold for any match, however it was played.
static void sound_rally(const Rally& m) {
    const Chart& c = m.chart();
    CHECK(!m.current());
    CHECK(m.landed().size() == m.flights().size());
    for (size_t i = 0; i < m.flights().size(); ++i) {
        const Flight& f = m.flights()[i];
        const Landed& l = m.landed()[i];
        CHECK(f.who == static_cast<int>(i % 2));   // they take turns: the exchange never stops
        CHECK(std::fmod(f.due, kBeat) == 0);       // on the whole beat, through every tempo change
        CHECK(l.who == f.who && l.due == f.due);
        CHECK(std::abs(l.tick - f.due) <= c.window[3] + 0.001);
        if (i) CHECK(f.due == m.flights()[i - 1].due + f.length);
        if (i) CHECK(std::abs(f.launch - m.landed()[i - 1].tick) < 0.001);
        CHECK(f.length == kShort || f.length == kLong);
        // Only the flights home land by themselves: the last one, and in competitive the right one's before it.
        if (f.last) CHECK(i + 2 >= m.flights().size() && (i + 1 == m.flights().size() || (m.kind() == Kind::Versus && f.who == kRight)));
    }
    CHECK(m.flights().back().last);
    // Nobody is left in the air at the end: the left one is on the ground, the right one on the end that is down.
    CHECK(m.flights().back().who == kLeft && m.landed().back().place == kGround);
    for (size_t i = m.landed().size(); i-- > 0;)
        if (m.landed()[i].place != kGround) { CHECK(m.landed()[i].who == kRight || m.kind() != Kind::Versus); break; }
    CHECK(m.flights().back().due <= c.lastDue() + kLong + kShort);
    CHECK(m.flights().back().due < c.burstTick);
}

int main(int argc, char** argv) {
    const std::string data = argc > 1 ? argv[1] : "";
    Chart chart;
    try {
        chart = Chart::load(Json::load(data + "/chart.json"), Json::load(data + "/scene.json"));
    } catch (const std::exception& e) {
        std::printf("no See-Saw import given (%s): nothing tested\n", e.what());
        return argc > 1 ? 1 : 0;
    }

    // Chart: 120 landings to press, in turns, and the left one's flight home.
    CHECK(chart.landings.size() == 121);
    CHECK(std::count_if(chart.landings.begin(), chart.landings.end() - 1, [](const Landing& l) { return l.who == kRight; }) == 60);
    CHECK(chart.landings.back().who == kLeft && chart.landings.back().to == kGround);
    CHECK(chart.lastDue() == 192 * kBeat);

    // Tempo: there and back, and the parts add up to the music.
    double samples = 0, beats = 0;
    for (const auto& r : chart.tempo) samples += r.samples, beats += r.beats;
    CHECK(std::abs(chart.seconds(chart.musicStart + beats * kBeat) - chart.seconds(chart.musicStart) - samples / chart.rate) < 1e-9);
    CHECK(std::abs(chart.seconds(chart.musicStart) + 5.0) < 1e-9);
    for (double t = chart.musicStart - 100; t < chart.endTick + 200; t += 17) CHECK(std::abs(chart.tick(chart.seconds(t)) - t) < 1e-6);

    for (const Kind kind : {Kind::CoopEasy, Kind::CoopMemory, Kind::Versus}) {
        Rally perfect(chart, kind);
        play(perfect, [](const Flight&, double&, Button& b) { b = Button::B; return true; });
        sound_rally(perfect);
        CHECK(perfect.misses(0) == 0 && perfect.misses(1) == 0);
        CHECK(perfect.accuracy() == 100);
        Rally none(chart, kind);
        play(none, [](const Flight&, double&, Button&) { return false; });
        sound_rally(none);
        CHECK(none.accuracy() == 0);
        CHECK(none.winner() == -1 || kind == Kind::Versus);
    }

    // Co-op follows the original exactly, whatever is pressed.
    Rally co(chart, Kind::CoopEasy);
    std::mt19937 r(5);
    play(co, [&](const Flight&, double& e, Button& b) { e = static_cast<int>(r() % 25) - 12.0; b = r() % 2 ? Button::A : Button::B; return r() % 4 != 0; });
    sound_rally(co);
    CHECK(co.flights().size() == chart.landings.size());
    for (size_t i = 0; i < co.flights().size(); ++i) {
        CHECK(co.flights()[i].due == chart.landings[i].tick);
        CHECK(co.landed()[i].place == chart.landings[i].to);
        CHECK(co.flights()[i].from == chart.landings[i].from);
        CHECK(co.flights()[i].length == chart.landings[i].flight);
    }
    CHECK(co.tally(0).judged() == 60 && co.tally(1).judged() == 60);

    // Scores at the edges of the windows.
    for (const auto& [error, points] : {std::pair{3.0, 100.0}, {-4.0, 95.0}, {6.0, 95.0}, {-7.0, 80.0}, {9.0, 80.0}, {10.0, 0.0}, {-10.0, 0.0}}) {
        Rally m(chart, Kind::CoopMemory);
        play(m, [&](const Flight&, double& e, Button&) { e = error; return true; });
        CHECK(m.accuracy() == points);
    }

    // A press that counts for nothing leaves tiny windows for a beat (+/-1 good, +/-4 near), in every mode.
    for (const Kind kind : {Kind::CoopEasy, Kind::CoopMemory, Kind::Versus}) {
        const double due = chart.landings.front().tick;
        for (const auto& [error, judge] : {std::pair{-5.0, Judge::Void}, {-4.0, Judge::Near}, {-2.0, Judge::Near}, {-1.0, Judge::Perfect}, {1.0, Judge::Perfect}, {4.0, Judge::Near}, {5.0, Judge::Void}}) {
            Rally m(chart, kind);
            m.press(kLeft, Button::A, due - 20);
            m.press(kLeft, Button::A, due + error);
            CHECK(m.landed().size() == (judge == Judge::Void ? 0u : 1u));
            if (judge != Judge::Void && !m.landed().empty()) CHECK(m.landed()[0].judge == judge);
        }
        Rally later(chart, kind);   // more than a beat ago: forgotten
        later.press(kLeft, Button::A, due - 55);
        later.press(kLeft, Button::A, due - 6);
        CHECK(later.landed().size() == 1 && later.landed()[0].judge == Judge::Good);
        // Mashing: as fast as this, the first press in the tiny window is always too early. Slower hammering
        // still gets lucky now and then, but far from every time.
        for (const int every : {2, 7}) {
            Rally mashed(chart, kind);
            for (double t = chart.firstLaunch - 48; t <= chart.endTick; t += 1) {
                if (std::fmod(t + 7000, every) == 0)
                    for (int who = 0; who < 2; ++who) mashed.press(who, Button::A, t);
                mashed.update(t);
            }
            sound_rally(mashed);
            for (int who = 0; who < 2; ++who) {
                const int good = mashed.tally(who).perfect + mashed.tally(who).good;
                if (kind == Kind::Versus) std::printf("mashing every %d ticks: player %d, %d good of %d\n", every, who, good, mashed.tally(who).judged());
                CHECK(every == 2 ? good == 0 : good < 45);
            }
        }
    }
    // Both keys at once, or a finger that bounces: the first press counts and the next landing is not made harder.
    for (const double later : {0.0, 3.0, 10.0}) {
        Rally m(chart, Kind::Versus);
        m.press(kLeft, Button::A, 0);
        m.press(kLeft, Button::B, later);
        CHECK(m.landed().size() == 1 && m.landed()[0].place == kInner);
        m.press(kRight, Button::A, kShort);
        m.press(kLeft, Button::B, kShort + kShort - 6);
        CHECK(m.landed().size() == 3 && m.landed()[2].judge == Judge::Good);
    }
    // Competitive: a press on both beats of a long flight must not work, however it is timed. In co-op the original's rule stays.
    for (const Kind kind : {Kind::Versus, Kind::CoopMemory})
        for (const double early : {0.0, 6.0}) {
            Rally m(chart, kind);
            m.press(kLeft, Button::B, 0);
            m.press(kRight, Button::B, kShort - early);   // the right one flies 2 beats
            m.press(kRight, Button::B, kLong + 2);
            CHECK(m.landed().size() == 2 && m.landed()[1].judge == (kind == Kind::Versus ? Judge::Near : Judge::Perfect));
            m.update(kLong + 20);
            m.press(kLeft, Button::B, kLong + kLong);
            m.press(kRight, Button::B, 2 * kLong + kLong - 6);   // his next landing is an ordinary one again
            CHECK(kind != Kind::Versus || m.landed().back().judge == Judge::Good);
        }
    // A nervous press just after the throw costs no more than in the original.
    {
        Rally m(chart, Kind::Versus);
        m.press(kLeft, Button::B, 0);
        m.press(kRight, Button::B, 10);
        m.press(kRight, Button::B, kLong - 6);
        CHECK(m.landed().size() == 2 && m.landed()[1].judge == Judge::Good);
    }
    // Two PCs: a press made before the news of the throw arrives is not held against itself.
    {
        Rally m(chart, Kind::CoopMemory);
        m.setRemote(0);
        const Landing& second = chart.landings[1];
        m.press(second.who, Button::A, second.tick - 5);
        CHECK(m.apply({kLeft, Button::A, Judge::Perfect, chart.landings[0].tick, chart.landings[0].tick}));
        CHECK(m.landed().size() == 2 && m.landed().back().judge == Judge::Good);
    }

    // Competitive, many random games.
    int shortHigh = 0, longHigh = 0, ended[2] = {0, 0}, missedLast[2] = {0, 0};
    for (unsigned game = 0; game < 3000; ++game) {
        Rally m(chart, Kind::Versus);
        std::mt19937 rnd(game);
        const unsigned lazy = 2 + rnd() % 30;
        const int lean = static_cast<int>(rnd() % 10);
        play(m, [&](const Flight&, double& e, Button& b) {
            e = static_cast<int>(rnd() % 23) - 11.0;
            if (rnd() % 3) e = 0;
            b = static_cast<int>(rnd() % 10) < lean ? Button::A : Button::B;
            return rnd() % lazy != 0;
        });
        sound_rally(m);
        const size_t n = m.flights().size();
        const bool rightCameLast = m.flights()[n - 2].last;
        ++ended[rightCameLast];
        const Landed& lastPress = m.landed()[n - (rightCameLast ? 3 : 2)];
        if (lastPress.judge == Judge::Miss) ++missedLast[lastPress.who];
        int automatic = 0;
        for (const Flight& f : m.flights()) automatic += f.last;
        for (size_t i = 0; i + 1 < n; ++i) {
            const Landed& l = m.landed()[i];
            const Flight& next = m.flights()[i + 1];
            if (l.automatic) { CHECK(next.length == kShort && next.to == kGround && !next.tumble); continue; }
            const bool good = l.judge == Judge::Perfect || l.judge == Judge::Good;
            CHECK(next.length == (good && l.button == Button::A ? kShort : kLong));   // the choice sends the other
            if (l.judge == Judge::Miss) CHECK(l.place == kOuter);
            else CHECK(l.place == (l.button == Button::A ? kInner : kOuter));
            CHECK(next.tumble == !good);
            if (i >= 1) CHECK(next.from == m.landed()[i - 1].place);   // from where he landed last
            // High only from the outer end with a long flight, in a high part of the song.
            bool zone = false;
            for (const Zone& z : chart.high) if (z.tick <= l.due) zone = z.high;
            CHECK(next.high == (zone && next.from == kOuter && next.length == kLong));
            if (zone) ++(next.length == kShort ? shortHigh : longHigh);
        }
        const int presses = m.tally(0).judged() + m.tally(1).judged();
        CHECK(presses == static_cast<int>(n) - automatic);
        CHECK(m.winner() == (m.misses(0) < m.misses(1) ? 0 : m.misses(1) < m.misses(0) ? 1 : -1));
    }
    CHECK(shortHigh && longHigh && ended[0] && ended[1]);   // the ending works whoever is due
    CHECK(missedLast[0] && missedLast[1]);                  // and after a miss on the last press

    // Two PCs: each judges its own player; news arrives late, sometimes much later (a lost packet).
    for (unsigned game = 0; game < 200; ++game) {
        const Kind kind = game % 3 == 0 ? Kind::CoopEasy : game % 3 == 1 ? Kind::Versus : Kind::CoopMemory;
        Rally pc[2] = {Rally(chart, kind), Rally(chart, kind)};
        pc[0].setRemote(1);
        pc[1].setRemote(0);
        std::mt19937 rnd(game);
        std::deque<std::pair<double, Outcome>> wire[2];   // to pc[i]
        double pressAt[2] = {1e18, 1e18}, decided[2] = {-1e9, -1e9};
        Button button[2] = {Button::A, Button::A};
        for (double s = chart.seconds(chart.firstLaunch) - 1; s < chart.seconds(chart.endTick) + 1; s += 0.004) {
            const double t = chart.tick(s);
            for (int me = 0; me < 2; ++me) {
                Rally& m = pc[me];
                while (!wire[me].empty() && wire[me].front().first <= s) {
                    CHECK(m.apply(wire[me].front().second));
                    wire[me].pop_front();
                }
                const Flight* f = m.current();
                if (f && f->who == me && !f->last && f->due != decided[me]) {
                    decided[me] = f->due;
                    const double error = rnd() % 3 ? 0 : static_cast<int>(rnd() % 19) - 9.0;
                    button[me] = rnd() % 2 ? Button::A : Button::B;
                    pressAt[me] = rnd() % 12 ? f->due + error : 1e18;
                }
                if (t >= pressAt[me]) { m.press(me, button[me], pressAt[me]); pressAt[me] = 1e18; }
                m.update(t);
                for (const Outcome& o : m.takeOutcomes()) {
                    double arrive = s + 0.040 + (rnd() % 10 ? 0.0 : 0.060);
                    if (!wire[1 - me].empty()) arrive = std::max(arrive, wire[1 - me].back().first);   // Link keeps the order
                    wire[1 - me].push_back({arrive, o});
                }
            }
        }
        sound_rally(pc[0]);
        CHECK(pc[0].landed().size() == pc[1].landed().size());
        for (size_t i = 0; i < std::min(pc[0].landed().size(), pc[1].landed().size()); ++i) {
            CHECK(pc[0].landed()[i].judge == pc[1].landed()[i].judge);
            CHECK(pc[0].landed()[i].place == pc[1].landed()[i].place);
            CHECK(pc[0].flights()[i].due == pc[1].flights()[i].due);
            CHECK(pc[0].flights()[i].factor == pc[1].flights()[i].factor);
        }
        for (int who = 0; who < 2; ++who) CHECK(pc[0].misses(who) == pc[1].misses(who));
        CHECK(pc[0].accuracy() == pc[1].accuracy());
    }

    // The computer: never misses when told so, and as often as its level says.
    const std::pair<Level, std::pair<int, int>> levels[] = {{Level::Easy, {9, 17}}, {Level::Medium, {3, 10}}, {Level::Hard, {1, 6}}, {Level::Master, {0, 1}}, {Level::Perfect, {0, 0}}};
    for (const auto& [level, range] : levels) {
        double sum[2] = {0, 0};
        for (unsigned game = 0; game < 100; ++game) {
            Rally m(chart, Kind::CoopEasy);
            Robot a(0, game * 2 + 1, level), b(1, game * 2 + 2, level);
            for (double t = chart.firstLaunch - 48; t <= chart.endTick; t += 1) { a.update(m, t); b.update(m, t); m.update(t); }
            sum[0] += m.misses(0);
            sum[1] += m.misses(1);
        }
        std::printf("computer level %d: %.1f and %.1f misses of 60 on average\n", static_cast<int>(level), sum[0] / 100, sum[1] / 100);
        for (const double s : sum) CHECK(s / 100 >= range.first && s / 100 <= range.second);
    }

    std::printf(failed ? "%d checks failed\n" : "all See-Saw rule checks passed\n", failed);
    return failed != 0;
}
