// SPDX-License-Identifier: GPL-3.0-or-later
// See-Saw's rules: who is in the air, when he has to press, what that does to the other one, and the score.
// No drawing, sound device or clock: everything is told the song position in ticks (48 to a beat, 0 = the first
// landing), so it can be tested on its own. Chart and tempo come from the player's disc (airrally/seesaw.py).
#pragma once
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "game.h"   // Button, Judge, Outcome, Tally, SoundRequest, Json: shared with Air Rally

namespace seesaw {

enum Place { kOuter = 0, kInner = 1, kGround = 2 };
enum class Kind { CoopEasy, CoopMemory, Versus };
constexpr int kLeft = 0, kRight = 1;
constexpr double kBeat = 48, kShort = 48, kLong = 96;

// Sound numbers on the disc. The left player's launch and voice are three and two after the right one's.
namespace snd {
constexpr int kAnnounce = 871, kPiecesWhite = 872, kPiecesBlack = 873;
constexpr int kJumpShort = 874, kJumpLong = 875, kJumpHigh = 876, kJumpLeft = 3;
constexpr int kLandRight = 880, kLandLeft = 883;   // good, near (+1), miss (+2)
constexpr int kLandGround = 886, kRide = 887;
constexpr int kVoiceShort = 888, kVoiceLong = 889, kVoiceLeft = 2;
constexpr int kSecond = 100;   // added: a voice's second syllable
}

struct Landing { double tick = 0; int who = 0, from = 0, to = 0; double flight = 0; };
struct Zone { double tick = 0; bool high = false; };
struct Pose { double tick = 0; int who = 0, kind = 0; };

struct Chart {
    struct Row { double beats = 0, samples = 0; };
    std::vector<Row> tempo;          // from the start of the music
    double rate = 32000, musicStart = 0, musicVolume = 1;
    double firstLaunch = 0, endTick = 0, tintTick = 0, tintTicks = 1, burstTick = 0;
    std::vector<Landing> landings;   // the original's exchange, in order
    std::vector<Zone> high;
    std::vector<Pose> poses;
    double window[4]{};              // barely early, early, late, barely late
    double heightBig = 1, heightPlain = 1, heightStep = 0;

    static Chart load(const Json& chart, const Json& scene);
    double seconds(double tick) const;   // since tick 0; negative before it
    double tick(double seconds) const;
    double bpm(double tick) const;
    double lastDue() const;              // the last landing anybody presses for
    uint32_t fingerprint() const;        // two PCs must have the same; never Air Rally's

private:
    double samplesAt(double beat) const;
};

struct Flight {
    int who = 0, from = kOuter, to = -1;   // to: -1 while the flyer has yet to choose
    double launch = 0, due = 0, length = kLong;
    bool high = false, last = false, tumble = false;   // last: it lands by itself; tumble: the thrower missed
    double factor = 1;                     // of the height, when high
};
struct Landed {
    int who = 0, place = kOuter;
    double tick = 0, due = 0;
    Judge judge = Judge::Perfect;
    bool automatic = false, high = false;
    Button button = Button::A;
};

class Rally {
public:
    static constexpr double kGrace = 3;    // ticks after the window before it is a miss: a press may be on its way
    // As in the original (and in Air Rally): for a beat after a press that counted for nothing, the windows are tiny.
    // In the competitive game a press on the wrong beat of a long flight keeps them tiny until that landing.
    static constexpr double kStrayTicks = 48, kStrayGood = 1, kStrayNear = 4;

    Rally(const Chart& chart, Kind kind);
    void press(int who, Button button, double tick);
    void update(double tick);
    void setRemote(int who) { remote_[who] = true; }   // judged on the other PC; only apply() moves him
    bool apply(const Outcome& o);          // false: it does not fit our copy of the match
    std::vector<Outcome> takeOutcomes() { return std::exchange(outcomes_, {}); }
    std::vector<SoundRequest> takeSounds() { return std::exchange(sounds_, {}); }

    Kind kind() const { return kind_; }
    const Chart& chart() const { return chart_; }
    double now() const { return now_; }
    bool finished() const { return now_ >= chart_.endTick; }
    const std::vector<Flight>& flights() const { return flights_; }
    const std::vector<Landed>& landed() const { return landed_; }   // landed()[i] belongs to flights()[i]
    const Flight* current() const { return flights_.size() > landed_.size() ? &flights_.back() : nullptr; }
    const Tally& tally(int who) const { return tally_[who]; }
    int misses(int who) const { return tally_[who].missed + tally_[who].nearly; }
    double accuracy() const;               // co-op: both players together
    int winner() const;                    // competitive: 0, 1 or -1 for a draw

private:
    void land(const Outcome& o);
    void launch(int who, double at, double from, double length, bool tumble);
    Judge judge(double error, bool stray) const;
    void sound(int id, double tick) { sounds_.push_back({id, tick, 1}); }

    const Chart chart_;
    Kind kind_;
    std::vector<Flight> flights_;
    std::vector<Landed> landed_;
    std::vector<Outcome> outcomes_;
    std::vector<SoundRequest> sounds_;
    Tally tally_[2];
    bool remote_[2] = {false, false};
    int place_[2] = {kGround, kOuter};
    int zone_ = -1;
    double factor_ = 1;
    double now_ = -1e9;
    double stray_[2] = {-1e9, -1e9};       // a press before we knew he was in the air (late news from the other PC)
    Button strayButton_[2] = {Button::A, Button::A};
    double strayUntil_[2] = {-1e9, -1e9};  // the windows are tiny until then
    double strayBefore_[2] = {-1e9, -1e9};  // the same as it was before the buffered press, which must not count against itself
};

// The computer presses exactly on the beat or not at all. In the competitive game it keeps to one choice for a
// few throws. Levels miss as often as Air Rally's: 20 to 25%, 8 to 12%, 4 to 7%, once in the song, never.
class Robot {
public:
    Robot(int who, unsigned seed, Level level, double ahead = 6);
    void update(Rally& match, double tick);

private:
    double chance() { return random_() / 4294967296.0; }
    int who_;
    double ahead_;
    std::mt19937 random_;
    Level level_;
    double share_ = 0, owed_ = 0, missFrom_ = 1e18, decided_ = -1e9;
    Button button_ = Button::B;
    int left_ = 0;
};

}  // namespace seesaw
