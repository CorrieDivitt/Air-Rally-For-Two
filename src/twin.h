// SPDX-License-Identifier: GPL-3.0-or-later
// Two shuttles at once, red and blue. Its own rules, apart from Match; same timing windows, A fast (1 beat), B slow (2).
// Every shuttle that is in play has one player and one beat. Two for the same player on the same beat are one press, which
// sends them off one fast and one slow, so that they arrive a beat apart again.
#pragma once
#include "game.h"

class Twin {
public:
    static constexpr double kBeat = 48, kServeDelay = 4 * kBeat, kTossTicks = 24, kLookahead = 30;
    static constexpr int kJoinAfter = 8;        // good hits in a row before the second shuttle joins (or comes back)

    struct Ball {
        bool alive = false, serve = false, tossed = false;
        int target = 0;       // who must hit it
        double due = 0;       // on which beat
    };

    // speed: how fast the song is played; the rules count in ticks and only the slow shot's call needs to know.
    Twin(const Song& song, int firstServer, double speed = 1);

    // Over a network. Each PC judges its own player and tells the other which shuttles that was; so every shuttle has one judge at
    // a time. What depends on both players, the serves and when the second shuttle joins, is decided by the host alone.
    void setNetwork(int remote, bool host, Hide hide) { remote_ = remote; host_ = host; hide_ = hide; }
    bool apply(const Outcome& o);            // from the other PC. false: it does not fit our copy of the match
    std::vector<Outcome> takeOutcomes() { return std::exchange(outcomes_, {}); }

    void press(int who, Button button, double tick);
    void update(double tick);

    const Ball& ball(int i) const { return balls_[i]; }     // 0 red, 1 blue
    bool doubled(int who) const;                             // both are coming to this player on one beat
    int misses(int who) const { return tally_[who].missed + tally_[who].nearly; }
    const Tally& tally(int who) const { return tally_[who]; }
    int winner() const { return misses(0) == misses(1) ? -1 : misses(0) < misses(1) ? 0 : 1; }
    int run() const { return run_; }                         // good hits since the last miss, by both
    int totalHits() const { return hits_; }
    bool finished() const { return finished_; }
    int row(double tick) const;

    std::vector<Event> takeEvents() { return std::exchange(events_, {}); }
    std::vector<SoundRequest> takeSounds() { return std::exchange(sounds_, {}); }
    double grace = 3;

private:
    Judge judge(int who, double due, double tick) const;
    int comingTo(int who, double due) const;                  // which shuttles, as in Outcome
    void resolve(const Outcome& o);
    void hit(const Outcome& o);
    void fail(const Outcome& o);
    void whiff(int who, double tick);
    void guess();
    double serveDelay() const { return kServeDelay + (remote_ < 0 ? 0 : kBeat); }   // a beat more, for the news to get there before the count
    void serve(int ball, int who, double due);
    void place(int ball, int who, double due);
    void join(double from);
    void sound(int id, double tick, double volume = 1) { sounds_.push_back({id, tick, volume}); }

    const Song& song_;
    int remote_ = -1;
    bool host_ = false;
    Hide hide_ = Hide::Off;
    double guessed_[2] = {-1e9, -1e9};       // for each shuttle: the hit that has been heard before its news came
    std::vector<Outcome> outcomes_;
    double speed_, lastHit_, now_ = -1e9;
    bool finished_ = false;
    Ball balls_[2];
    Tally tally_[2];
    int run_ = 0, hits_ = 0;
    double strayUntil_[2] = {-1e9, -1e9};
    std::vector<Event> events_;
    std::vector<SoundRequest> sounds_;
    size_t nextAmbience_ = 0;
};

// The computer, with the skill levels of the other modes. It decides once for each beat it has to hit on.
class TwinCpu {
public:
    TwinCpu(int who, unsigned seed, Level level, double ahead = 6);   // ahead: how long before the beat it acts, in ticks
    void update(Twin& twin, double tick, double songEnd);

private:
    double chance() { return random_() / 4294967296.0; }
    int between(int low, int high) { return low + static_cast<int>(random_() % static_cast<unsigned>(high - low + 1)); }

    int who_;
    Level level_;
    std::mt19937 random_;
    double ahead_, share_ = 0, missAt_ = -1, decided_ = -1e9;
    int shots_ = 0, missed_ = 0, left_ = 0;
    Button button_ = Button::B;
};
