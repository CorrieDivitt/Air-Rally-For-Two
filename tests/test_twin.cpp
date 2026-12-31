// SPDX-License-Identifier: GPL-3.0-or-later
// Rules of the two-shuttle trial: thousands of random games. With a folder argument, also on the imported song.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <random>

#include "../src/twin.h"
#include "song.h"

static long long failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { if (++failures < 20) std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

struct Seen { long long games = 0, hits = 0, misses = 0, doubles = 0, splits = 0, both = 0, joins = 0, neighbours = 0; };

// perfect: every shuttle is hit in the good window, so nothing may ever be missed.
static void game(const Song& s, unsigned seed, bool perfect, Seen& seen) {
    std::mt19937 rng(seed);
    const auto roll = [&](int n) { return static_cast<int>(rng() % n); };
    Twin m(s, roll(2), 0.5);
    const double missShare = perfect ? 0 : (seed % 5) * 0.04, stray = perfect ? 0 : (seed % 3) * 0.002;
    const double step = 1 + roll(3);
    double plan[2] = {-1e9, -1e9}, planned[2] = {-1e9, -1e9};   // for each player: the beat, and when to press for it
    bool pressing[2] = {false, false};
    for (double t = -300; !m.finished(); t += step) {
        CHECK(t < s.endTick + 100);
        for (int who = 0; who < 2; ++who) {
            double due = 1e18;
            for (int i = 0; i < 2; ++i) if (m.ball(i).alive && m.ball(i).target == who) due = std::min(due, m.ball(i).due);
            if (due < 1e18 && due != planned[who]) {
                planned[who] = due;
                pressing[who] = !(roll(1000) < missShare * 1000);
                plan[who] = due + (perfect ? -6 + roll(12) : -13 + roll(26));   // the good window is -8 to 6
            }
            const bool now = pressing[who] && planned[who] == due && plan[who] <= t + 0.5 * step;
            if (now || roll(100000) < stray * 100000) {
                const bool wasDouble = m.doubled(who);
                const int before = m.totalHits();
                m.press(who, roll(2) ? Button::A : Button::B, now ? plan[who] : t);
                if (now) pressing[who] = false;
                if (wasDouble && m.totalHits() > before) {
                    ++seen.doubles;
                    CHECK(m.totalHits() == before + 2);
                    if (m.ball(0).alive && m.ball(1).alive) {
                        ++seen.splits;
                        CHECK(std::abs(std::abs(m.ball(0).due - m.ball(1).due) - 48) < 0.01);   // always one fast, one slow
                        CHECK(m.ball(0).target == 1 - who && m.ball(1).target == 1 - who);
                    }
                }
            }
        }
        const int alive = m.ball(0).alive + m.ball(1).alive;
        m.update(t);
        for (const Event& e : m.takeEvents()) if (e.type == Event::Toss && m.ball(1 - e.ball).alive) ++seen.joins;
        m.takeSounds();
        if (alive == 2 && !m.ball(0).alive && !m.ball(1).alive) ++seen.both;
        for (int i = 0; i < 2; ++i) {
            const Twin::Ball& b = m.ball(i);
            if (!b.alive) continue;
            CHECK(std::fmod(b.due, 48.0) == 0);          // every beat that is due is whole
            CHECK(b.due >= t - 12 - step);               // and none is left behind
            if (t > s.exchanges.front().hit) CHECK(b.due <= t + 5 * 48 + 12);
            CHECK(b.due <= s.endTick - 96);
            CHECK(b.target == 0 || b.target == 1);
        }
        if (m.ball(0).alive && m.ball(1).alive && m.ball(0).target == m.ball(1).target && std::abs(m.ball(0).due - m.ball(1).due) == 48) ++seen.neighbours;
        // While the song goes on there is always a shuttle, unless a serve would be too late.
        if (!m.ball(0).alive && !m.ball(1).alive) CHECK(t > s.endTick - 96 - 6 * 48);
    }
    if (perfect) CHECK(m.misses(0) == 0 && m.misses(1) == 0);
    CHECK(m.totalHits() == m.tally(0).perfect + m.tally(0).good + m.tally(1).perfect + m.tally(1).good);
    CHECK(!m.ball(0).alive && !m.ball(1).alive);
    ++seen.games;
    seen.hits += m.totalHits();
    seen.misses += m.misses(0) + m.misses(1);
}

static void fixed(const Song& s) {
    // The join, played with fast shots only and exactly: from then on both players hit on every beat, always the other shuttle.
    Twin m(s, 1);
    int crossing = 0, joinedAt = -1;
    for (double t = -300; t < s.endTick - 400; t += 2) {
        m.update(t);
        if (joinedAt < 0 && m.ball(1).alive) joinedAt = static_cast<int>(t);
        for (int who = 0; who < 2; ++who)
            for (int i = 0; i < 2; ++i)
                if (m.ball(i).alive && m.ball(i).target == who && std::abs(t - m.ball(i).due) < 1) m.press(who, Button::A, m.ball(i).due);
        if (joinedAt > 0 && m.ball(1).alive && !m.ball(1).serve && m.ball(0).target != m.ball(1).target) ++crossing;
        m.takeEvents();
        m.takeSounds();
    }
    CHECK(joinedAt > 0 && crossing > 100);
    CHECK(!m.doubled(0) && !m.doubled(1) && m.misses(0) + m.misses(1) == 0);
    // A near press is a miss and removes that shuttle only; the other goes on.
    const int lost = m.ball(0).due < m.ball(1).due ? 0 : 1;
    const int who = m.ball(lost).target;
    m.press(who, Button::A, m.ball(lost).due - 9);
    CHECK(!m.ball(lost).alive && m.ball(1 - lost).alive && m.misses(who) == 1 && m.run() == 0);
}

// A double: made with one slow shot out of the crossing. A and B split it either way round; missed, it takes both.
static void doubles(const Song& s) {
    for (int how = 0; how < 3; ++how) {   // A, B, no press
        Twin m(s, 1);
        bool slowSent = false;
        double t = -300;
        int who = -1;
        for (; who < 0 && t < s.endTick - 400; t += 2) {
            m.update(t);
            for (int p = 0; p < 2; ++p)
                for (int i = 0; i < 2; ++i)
                    if (m.ball(i).alive && m.ball(i).target == p && std::abs(t - m.ball(i).due) < 1) {
                        const bool slow = !slowSent && m.ball(1).alive && !m.ball(1).serve && m.ball(0).target != m.ball(1).target;
                        slowSent = slowSent || slow;
                        m.press(p, slow ? Button::B : Button::A, m.ball(i).due);
                    }
            for (int p = 0; p < 2; ++p) if (m.doubled(p)) who = p;
            m.takeEvents();
            m.takeSounds();
        }
        CHECK(who >= 0);
        if (who < 0) return;
        const double due = m.ball(0).due;
        const int before = m.totalHits();
        if (how < 2) {
            m.press(who, how ? Button::B : Button::A, due);
            CHECK(m.totalHits() == before + 2);
            CHECK(m.ball(how).due == due + 48 && m.ball(1 - how).due == due + 96);   // A: red is the fast one; B: blue
        } else {
            for (; t < due + 20; t += 2) m.update(t);
            CHECK(m.misses(who) == 2 && !m.ball(1).alive);
            CHECK(m.ball(0).alive && m.ball(0).serve && m.ball(0).target == who && m.ball(0).due == due + 4 * 48);
        }
    }
}

// Two PCs, each with its own copy, hearing from each other after a random delay and in order. In the end both must have the same match.
static void network(const Song& s, unsigned seed, Seen& seen) {
    std::mt19937 rng(seed);
    const auto roll = [&](int n) { return static_cast<int>(rng() % n); };
    const int first = roll(2), hostSide = roll(2), most = seed % 4 * 9;   // ticks one way: up to 27, or 190 ms
    Twin pc[2] = {Twin(s, first), Twin(s, first)};                       // by player
    for (int who = 0; who < 2; ++who) pc[who].setNetwork(1 - who, who == hostSide, static_cast<Hide>(seed / 4 % 4));
    struct News { double at; Outcome o; };
    std::deque<News> on[2];   // on its way to this one
    TwinCpu cpu[2] = {TwinCpu(0, seed, static_cast<Level>(seed / 16 % 5), 0), TwinCpu(1, seed + 9999, static_cast<Level>(seed / 16 % 5), 0)};
    for (double t = -300; t < s.endTick + 100; t += 1) {
        for (int who = 0; who < 2; ++who) {
            Twin& m = pc[who];
            while (!on[who].empty() && on[who].front().at <= t) {
                CHECK(m.apply(on[who].front().o));
                on[who].pop_front();
            }
            cpu[who].update(m, t, s.endTick);
            if (!roll(3000)) m.press(who, roll(2) ? Button::A : Button::B, t);   // a stray one, or an early hit
            const int alive = m.ball(0).alive + m.ball(1).alive;
            m.update(t);
            for (Outcome o : m.takeOutcomes()) {
                const double at = std::max(t + (most ? roll(most) : 0), on[1 - who].empty() ? 0 : on[1 - who].back().at);
                if (o.balls & Outcome::kServe) CHECK(who == hostSide && o.due - at > 3.5 * 48);   // in time for the whole count
                else o.who = who;
                on[1 - who].push_back({at, o});
            }
            for (const Event& e : m.takeEvents()) if (e.type == Event::Toss && m.ball(1 - e.ball).alive) ++seen.joins;
            m.takeSounds();
            if (alive == 2 && m.doubled(who)) ++seen.doubles;
        }
    }
    for (int who = 0; who < 2; ++who) {
        const Tally &a = pc[0].tally(who), &b = pc[1].tally(who);
        CHECK(a.perfect == b.perfect && a.good == b.good && a.nearly == b.nearly && a.missed == b.missed);
        CHECK(!pc[who].ball(0).alive && !pc[who].ball(1).alive && pc[who].finished());
    }
    CHECK(pc[0].totalHits() == pc[1].totalHits() && pc[0].winner() == pc[1].winner());
    CHECK(pc[0].totalHits() > 20);   // the made-up song is short
    ++seen.games;
    seen.hits += pc[0].totalHits();
    seen.misses += pc[0].misses(0) + pc[0].misses(1);
}

int main(int argc, char** argv) {
    std::vector<std::pair<const char*, Song>> songs{{"made-up song", madeUp()}};
    if (argc > 1) {
        const std::string dir = argv[1];
        songs.push_back({"imported song", Song::load(Json::load(dir + "/chart.json"), Json::load(dir + "/scene.json"))});
    }
    for (auto& [name, s] : songs) {
        fixed(s);
        doubles(s);
        for (bool perfect : {true, false}) {
            Seen seen;
            for (unsigned seed = 0; seed < 4000; ++seed) game(s, seed, perfect, seen);
            std::printf("%s, %s: %lld games, %lld hits, %lld misses, %lld doubles (%lld split in play), %lld joins, %lld double misses, neighbouring-beat states %lld\n",
                        name, perfect ? "perfect play" : "random play", seen.games, seen.hits, seen.misses, seen.doubles, seen.splits, seen.joins, seen.both, seen.neighbours);
            CHECK(seen.doubles > 0 && seen.joins > 0 && seen.neighbours > 0);
        }
        Seen net;
        for (unsigned seed = 0; seed < 2000; ++seed) network(s, seed, net);
        std::printf("%s, two PCs: %lld games, %lld hits, %lld misses, %lld joins\n", name, net.games, net.hits, net.misses, net.joins);
        CHECK(net.joins > 0 && net.doubles > 0);
        for (int level = 0; level < 5; ++level) {   // the computer against itself
            long long misses = 0, hits = 0;
            for (unsigned seed = 0; seed < 100; ++seed) {
                Twin m(s, seed % 2);
                TwinCpu a(0, seed, static_cast<Level>(level)), b(1, seed + 1000, static_cast<Level>(level));
                for (double t = -300; !m.finished(); t += 2) { a.update(m, t, s.endTick); b.update(m, t, s.endTick); m.update(t); m.takeEvents(); m.takeSounds(); }
                misses += m.misses(0) + m.misses(1);
                hits += m.totalHits();
            }
            std::printf("%s, computer level %d: %.1f%% of shots missed\n", name, level, 100.0 * misses / (misses + hits));
            if (level == 4) CHECK(misses == 0);
        }
    }
    std::printf("%lld checks, %lld failed\n", checks, failures);
    return failures != 0;
}
