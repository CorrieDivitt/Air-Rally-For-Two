// SPDX-License-Identifier: GPL-3.0-or-later
// Rules tests on a made-up song. With a folder argument, also plays the imported song with simulated players.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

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

int main(int argc, char** argv) {
    const Song s = madeUp();
    edges(s);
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
