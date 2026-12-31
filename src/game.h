// SPDX-License-Identifier: GPL-3.0-or-later
// The rules: who must hit when, how presses are judged, scoring. No drawing, no sound device, no clock:
// everything is told the song position in ticks (48 to a beat), so it can be tested on its own.
#pragma once
#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "json.h"

enum class Shot { Fast, Slow };
enum class Button { A, B };
enum class Judge { Perfect, Good, Near, Miss, Void };
enum class Mode { CoopTraining, CoopEasy, CoopMemory, Versus };   // co-op: the rules are the same, only what is shown differs

// How fast the song goes. Everything is counted in ticks, so only this knows about seconds. With the speeding-up option it
// starts at half speed and gains 10% every 16 beats, up to one and a half (airrally/tempo.py stretches the music to match).
struct Tempo {
    static constexpr double kFrom = 36 * 48, kEvery = 16 * 48, kTop = kFrom + 9 * kEvery;   // first change; last change
    double secondsPerTick = 0;       // at normal speed
    bool rising = false;

    double speed(double tick) const;
    double seconds(double tick) const;   // since tick 0
    double tick(double seconds) const;
};

struct Rule {
    double distance = 0;
    int playerSound[2]{}, cpuSound[2]{};
    int voice = 0, change = 0, count[4]{};
    double window[4]{};  // barely early, early, late, barely late; ticks from the beat
};

struct Cue {
    double tick = 0;
    int sound = 0, count = 0;
    double volume = 1;
};

// One exchange of the song: player 2 hits, player 1 returns.
struct Exchange {
    double hit = 0, answer = 0;
    Shot shot = Shot::Fast;
    bool voiced = true;          // the instructor calls out on this hit
    bool catches = false;        // the last one is caught, not hit back
    std::vector<Cue> counts;     // spoken after the hit
    bool hasCall = false;
    Cue call;                    // "change" warning before the hit
};

struct Song {
    // In a challenge the song never ends: at beat 292 it goes back to beat 20, which sounds the same.
    static constexpr double kLoopStart = 20 * 48, kLoopEnd = 292 * 48, kLoop = kLoopEnd - kLoopStart;
    static double looped(double tick);   // the place in the song after any number of laps

    double secondsPerTick = 0, musicStart = 0, endTick = 0, musicVolume = 1;
    std::vector<Exchange> exchanges;
    std::vector<Cue> intro;      // count-in
    std::vector<Cue> ambience;   // engines before the song
    std::vector<std::pair<double, int>> distances;  // player 2's plane
    std::vector<Rule> rules;
    int catchSound = 0;
    double earlySoundDelay = 0.7;

    static Song load(const Json& chart, const Json& scene);
    int distanceAt(double tick) const;
    Tempo tempo(bool rising) const { return {secondsPerTick, rising}; }
};

struct Event {
    enum Type { Toss, Hit, Pop, Whiff, Judged, Talk, Catch, Drop, Ready, Early } type = Hit;
    double tick = 0;
    int who = 0;            // 0 = player 1 (left), 1 = player 2 (right)
    Shot shot = Shot::Fast;
    Judge judge = Judge::Good;
    double due = 0;         // when the receiver must answer (Hit), or the beat aimed for
    double error = 0;       // ticks early (-) or late (+)
};

struct SoundRequest {
    int sound = 0;
    double tick = 0;        // when to start; in the past means at once
    double volume = 1;
};

struct Tally {
    int perfect = 0, good = 0, nearly = 0, missed = 0, voided = 0;
    double points() const { return perfect * 100.0 + good * 95.0 + nearly * 80.0; }
    int judged() const { return perfect + good + nearly + missed; }
    double percent() const { return judged() ? points() / judged() : 0.0; }
};

// What one swing (or the lack of one) came to. In a network game each PC judges its own player and sends these.
struct Outcome {
    int who = 0;
    Button button = Button::A;
    Judge judge = Judge::Void;   // Void: nothing to hit
    double tick = 0, due = 0;
};

// How to cover up that the other player's news comes late (competitive). Each level includes the ones before it.
enum class Hide {
    Off,
    Calls,   // the rest of a slow shot's call is on the beat, however late its start was. Never wrong.
    Swing,   // the rival's swing is heard on the beat, before it is known whether it hit
    Hit      // the sound of their racket as well: wrong when they miss. The voice and the call always wait for the news.
};

class Match {
public:
    static constexpr double kBeat = 48, kStrayTicks = 48, kLookahead = 30, kTossTicks = 24;

    // missLimit: a challenge (competitive only). The song goes round and round until somebody has missed this often; 0 = one song.
    Match(const Song& song, Mode mode, int firstServer = 1, int missLimit = 0, bool rising = false);
    int missLimit() const { return missLimit_; }
    double endTick() const { return song_.endTick; }
    const Tempo& tempo() const { return tempo_; }
    double speed() const { return tempo_.speed(now_); }

    void press(int who, Button button, double tick);
    void update(double tick);      // call often; handles everything that happens without a press

    // Network play: this player is judged on the other PC, and only apply() moves them.
    void setRemote(int who) { remote_[who] = true; }
    void setHide(Hide h) { hide_ = h; }
    // One press for each shuttle: too early, while it is on its way, and it will be missed. Presses while nothing is coming are free.
    void setPunishing(bool on) { punishing_ = on; }
    bool punishing() const { return punishing_; }
    bool lost(int who) const { return pending_[who].active && lost_[who] == pending_[who].due; }
    bool apply(const Outcome& o);  // false: it does not fit our copy of the match
    std::vector<Outcome> takeOutcomes() { return std::exchange(outcomes_, {}); }

    bool finished() const { return finished_; }
    Mode mode() const { return mode_; }
    int row(double tick) const;    // distance row in use
    double accuracy() const;       // co-op: shared percentage
    const Tally& tally(int who) const { return tally_[who]; }
    int misses(int who) const { return tally_[who].missed + tally_[who].nearly; }
    int rally() const { return rally_; }          // hits in a row by both players together, serves included
    int bestRally() const { return bestRally_; }
    int totalHits() const { return hits_; }       // of both players; misses do not count
    int winner() const;            // versus: 0, 1 or -1 for a draw
    size_t nextForPlayer2() const { return next2_; }
    size_t nextForPlayer1() const { return pending_[0].active ? pending_[0].index : next2_; }   // co-op
    int server() const { return pending_[0].active && pending_[0].serve ? 0 : pending_[1].active && pending_[1].serve ? 1 : -1; }
    double serveDue() const { return pending_[pending_[0].active ? 0 : 1].due; }
    double now() const { return now_; }
    bool expected(int who) const { return pending_[who].active; }
    bool serving(int who) const { return pending_[who].serve; }
    double due(int who) const { return pending_[who].due; }

    std::vector<Event> takeEvents() { return std::exchange(events_, {}); }
    std::vector<SoundRequest> takeSounds() { return std::exchange(sounds_, {}); }

    // Ticks to wait after a window closes before calling it a miss, so a press that is still on its way
    // through the system (or shifted by the delay setting) is judged by its own time.
    double grace = 3;

private:
    struct Pending {               // the one hit a player is expected to make
        bool active = false;
        double due = 0;
        Shot shot = Shot::Fast;    // co-op: the type required (player 2) or received (player 1)
        size_t index = 0;
        bool serve = false;
    };

    Judge judge(int who, double due, double tick) const;
    // Above normal speed the beats come closer, but the time to hit stays as long as in the original.
    double wider(double tick) const { return tempo_.speed(tick) > 1 ? tempo_.speed(tick) : 1; }
    void record(int who, Judge j, double due, double tick);
    void hitSound(int who, Shot shot, double due, double tick);
    void guess(int who);
    bool coming(int who, double tick) const;   // a shuttle is in the air for this player to hit
    bool guessed(int who) const { return guess_[who] == pending_[who].due; }
    void resolve(const Outcome& o);
    void hitCoop(const Outcome& o);
    void hitVersus(const Outcome& o);
    void failCoop(int who, Judge j, double tick);
    void failVersus(int who, Judge j, double tick);
    void serveVersus(int who, double due);
    void sound(int id, double tick, double volume = 1) { sounds_.push_back({id, tick, volume}); }
    void whiff(int who, double tick);

    const Song& song_;
    Mode mode_;
    int missLimit_ = 0;
    Tempo tempo_;
    double lastHit_ = 0;           // competitive: nobody has to hit after this
    double now_ = -1e9;
    bool finished_ = false;
    Pending pending_[2];
    bool remote_[2] = {false, false};
    std::vector<Outcome> outcomes_;
    Hide hide_ = Hide::Off;
    bool punishing_ = false;
    double lost_[2] = {-1e9, -1e9};               // the beat of the shuttle whose only press was wasted
    double guess_[2] = {-1e9, -1e9};              // the beat whose sound was played ahead of the news
    Shot lastShot_[2] = {Shot::Fast, Shot::Fast};
    double strayUntil_[2] = {-1e9, -1e9};
    Tally tally_[2];
    int rally_ = 0, bestRally_ = 0, hits_ = 0;
    std::vector<Event> events_;
    std::vector<SoundRequest> sounds_;
    size_t next2_ = 0, nextIntro_ = 0, nextAmbience_ = 0, nextCall_ = 0;
    bool inPlay_ = false, tossed_ = false;
    double finishAt_ = 1e18;
};

// How often the computer misses: 20 to 25% of its shots, 8 to 12%, 4 to 7%, one in each song (or lap of an endless one), or never.
enum class Level { Easy, Medium, Hard, Master, Perfect };

// A computer player. It keeps to one kind of shot for a few hits before changing, and now
// and then lets a shuttle go by; never its own serve, and never twice in quick
// succession (unless told to miss a lot, for a test). With a level, the misses are at random places but add up to the
// right share in every song.
class Cpu {
public:

    // ahead: ticks before the beat at which it decides, so its sounds start exactly on it. Over a network it
    // must be 0: a person's hit is not known early either.
    Cpu(int who, unsigned seed, double missChance = 0.12, double ahead = 6)
        : who_(who), missChance_(missChance), ahead_(ahead), random_(seed) {}
    void setLevel(Level level);
    void update(Match& match, double tick);
    int hits() const { return hits_; }

private:
    bool misses(const Match& match, double due);
    double chance() { return random_() / 4294967296.0; }
    int between(int low, int high) { return low + static_cast<int>(random_() % static_cast<unsigned>(high - low + 1)); }

    int who_;
    double missChance_, ahead_;
    std::mt19937 random_;
    double decided_ = -1e9;
    Button button_ = Button::B;           // the first run starts by changing to fast
    int left_ = 0, sinceMiss_ = 0, hits_ = 0;
    bool levelled_ = false;
    Level level_ = Level::Medium;
    double share_ = 0;                    // of its shots that it misses in this match
    int shots_ = 0, missed_ = 0;
    double missAt_ = -1;                  // the shot number, or for Master the tick, from which on it misses the next one
};
