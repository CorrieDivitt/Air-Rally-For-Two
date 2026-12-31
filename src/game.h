// SPDX-License-Identifier: GPL-3.0-or-later
// The rules: who must hit when, how presses are judged, scoring. No drawing, no sound device, no clock:
// everything is told the song position in ticks (48 to a beat), so it can be tested on its own.
#pragma once
#include <cmath>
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
// Co-op: the rules are the same, only what is shown differs. Copycat: competitive, but the shots must follow a growing list.
enum class Mode { CoopTraining, CoopEasy, CoopMemory, Versus, Copycat };
constexpr bool duel(Mode m) { return m == Mode::Versus || m == Mode::Copycat; }   // one against the other, A fast, B slow
// What a full meter does to the other player.
enum class Sabotage { Clouds, Night, Silence, UpsideDown };
constexpr const char* kSabotageNames[] = {"CLOUDS", "NIGHT", "SILENCE", "UPSIDE DOWN"};
struct Attack {
    int victim = 0;
    Sabotage kind = Sabotage::Clouds;
    double start = 0, end = 0;   // ticks
    bool operator==(const Attack&) const = default;
};

// How fast the song goes. Everything is counted in ticks, so only this knows about seconds. With the speeding-up option it
// starts at half speed and gains 10% every 16 beats, up to one and a half (airrally/tempo.py stretches the music to match).
struct Tempo {
    static constexpr double kFrom = 36 * 48, kEvery = 16 * 48, kTop = kFrom + 9 * kEvery;   // first change; last change
    double secondsPerTick = 0;       // at normal speed
    bool rising = false;
    double fixed = 1;               // one speed all through, when not rising (the two-shuttle trial)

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
    enum Type { Toss, Hit, Pop, Whiff, Judged, Talk, Catch, Drop, Ready, Early, Wrong } type = Hit;   // Wrong (copycat): shot is the one that was right
    double tick = 0;
    int who = 0;            // 0 = player 1 (left), 1 = player 2 (right)
    Shot shot = Shot::Fast;
    Judge judge = Judge::Good;
    double due = 0;         // when the receiver must answer (Hit), or the beat aimed for
    double error = 0;       // ticks early (-) or late (+)
    int ball = -1;          // two shuttles: which one, 0 red or 1 blue
    int by = -1;            // Judged, Wrong: the player, who in copycat flies both planes
};

// A voice that a player's own clip may stand in for. SlowRest: the later "bum"s, left out when the clip takes the whole call.
enum class Own { None, Fast, Slow, SlowRest };

struct SoundRequest {
    int sound = 0;
    double tick = 0;        // when to start; in the past means at once
    double volume = 1;
    int who = 0;            // whose voice, when own is not None: the player
    Own own = Own::None;
    int plane = 0;          // and the plane, which in copycat may be the other one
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
    // Two shuttles only. 1 red, 2 blue, 3 both. The host also says who serves: + kServe, + kRight for player 2; due is then the serve's beat.
    static constexpr int kServe = 4, kRight = 8;
    int balls = 0;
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
    static constexpr int kCopyLimit = 3;                        // copycat: lost points, if no limit is given
    static constexpr double kHandOver = 16 * kBeat;             // copycat: from the catch to the first shot of the next turn, to the nearest bar
    static constexpr double kRetry = 8 * kBeat;                 // copycat: the same from a miss to the next try
    static constexpr double kBar = 4 * kBeat;
    // The first shot of a turn is on a bar line, so the "1" of its count of four is on the one before, as in the original.
    static double onBar(double tick) { return std::floor(tick / kBar + 0.5) * kBar; }
    static constexpr int kMeterFull = 5;                        // Perfect hits that fill the sabotage meter
    static constexpr int kCpuMeterFull[] = {4, 6, 8, 14, 16};   // the computer's, by level: it is always exact, so only its misses hold it back
    static constexpr double kSabotageDelay = 4 * kBeat;         // warning, from the beat of the hit that filled it
    static constexpr double kSabotageLength = 16 * kBeat, kSabotageFade = kBeat;

    // missLimit: a challenge (competitive only). The song goes round and round until somebody has missed this often; 0 = one song.
    // Copycat is always a challenge.
    Match(const Song& song, Mode mode, int firstServer = 1, int missLimit = 0, bool rising = false);
    int missLimit() const { return missLimit_; }
    double endTick() const { return song_.endTick; }
    const Tempo& tempo() const { return tempo_; }
    double speed() const { return tempo_.speed(now_); }
    void setSpeed(double s) { tempo_.fixed = s; }   // two shuttles: this match only stands for the song there

    void press(int who, Button button, double tick);
    void update(double tick);      // call often; handles everything that happens without a press

    // Network play: this player is judged on the other PC, and only apply() moves them.
    void setRemote(int who) { remote_[who] = true; }
    void setHide(Hide h) { hide_ = h; }
    // One press for each shuttle: too early, while it is on its way, and it will be missed. Presses while nothing is coming are free.
    void setPunishing(bool on) { punishing_ = on; }
    bool punishing() const { return punishing_; }
    bool lost(int who) const { return pending_[who].active && lost_[who] == pending_[who].due; }
    // Sabotage, competitive only. It follows from the outcomes alone, so two PCs agree without telling each other.
    // It never changes judging. Not in copycat: there is nothing to spoil while the other player has the turn.
    void setSabotage(bool on) { sabotage_ = on && mode_ == Mode::Versus; }
    // Copycat. The list follows from the outcomes alone, like the meters. In a turn one player flies both planes and plays the
    // whole rally so far, from the same plane as always, then adds a shot. The shuttle is caught, and after a count the rival does
    // the same. A wrong shot or a miss counts as a miss, and the same player tries the same list again from its start: the list
    // is never lost. Pending hits and who in an Event are the plane's; presses, outcomes and misses are the player's.
    int turn() const { return turn_; }                          // the player who flies both planes
    int plane() const { return pending_[0].active ? 0 : pending_[1].active ? 1 : -1; }   // the one that must hit next
    size_t listLength() const { return list_.size(); }
    size_t listStep() const { return step_; }                   // shots of the list already repeated in this turn
    bool adding() const { return step_ == list_.size(); }       // the next hit is free and joins the list
    Shot listShot() const { return adding() ? Shot::Fast : list_[step_]; }   // the one to repeat; never to be shown before it is played
    bool retrying() const { return retrying_; }                 // the player with the turn has missed in it
    int bestList() const { return bestList_; }
    bool sabotage() const { return sabotage_; }
    int meter(int who) const { return meter_[who]; }
    int meterFull(int who) const { return full_[who]; }
    void setMeterFull(int who, int hits) { full_[who] = hits; }            // only where nobody else has a copy of the match
    const std::vector<Attack>& attacks() const { return attacks_; }        // all of this match, in the order they were earned
    const Attack* attackOn(int victim, double tick) const;                 // in force at this moment, or null
    const Attack* warningOn(int victim, double tick) const;                // about to begin, or null
    float strength(int victim, Sabotage kind, double tick) const;          // 0 to 1, fading in and out over a beat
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
    bool tooEarly(int who, double tick) const;  // before the beats that would have been good
    bool guessed(int who) const { return guess_[who] == pending_[who].due; }
    void resolve(Outcome o);
    void hitCoop(const Outcome& o);
    void hitVersus(const Outcome& o);
    void failCoop(int who, Judge j, double tick);
    void failVersus(int who, Judge j, double tick, bool wrong = false);
    void arrive(int who, double at);   // a shuttle has set off towards this player
    void serveVersus(int who, double due);
    void sound(int id, double tick, double volume = 1) { sounds_.push_back({id, tick, volume}); }
    void voice(int plane, Own own, int id, double tick) { sounds_.push_back({id, tick, 1, player(plane), own, plane}); }
    void attack(int attacker, double due);
    void whiff(int who, double tick);
    int player(int plane) const { return mode_ == Mode::Copycat ? turn_ : plane; }
    bool away(int plane) const { return remote_[player(plane)]; }   // moved by the news from the other PC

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
    bool sabotage_ = false;
    int meter_[2] = {0, 0}, full_[2] = {kMeterFull, kMeterFull}, lastKind_[2] = {-1, -1};
    std::vector<Attack> attacks_;
    double lost_[2] = {-1e9, -1e9};               // the beat of the shuttle whose only press was wasted
    double guess_[2] = {-1e9, -1e9};              // the beat whose sound was played ahead of the news
    Shot lastShot_[2] = {Shot::Fast, Shot::Fast};
    double since_[2] = {-1e9, -1e9};              // when the shuttle that is coming was hit
    std::vector<double> strays_[2];               // punishing: presses with nothing coming yet; the news of the hit may be late
    std::vector<Shot> list_;                      // copycat
    size_t step_ = 0;
    int bestList_ = 0, turn_ = 0, from_ = 0;      // from_: the plane every turn starts from
    bool retrying_ = false;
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
    bool forgets(const Match& match);                 // copycat: whether it gets this repeat wrong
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
    int forgot_ = -1, forgetAt_ = 0;      // copycat: its misses so far, and the length of list at which it makes the next
};
