// SPDX-License-Identifier: GPL-3.0-or-later
// The game as the player sees it: window, menus, lobby, matches. One class; its parts are in main.cpp and app_*.cpp.
#pragma once
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "calibrate.h"
#include "game.h"
#include "net.h"
#include "scene.h"
#include "sound.h"
#include "talk.h"
#include "twin.h"

constexpr double kStart = -280;           // ticks: a moment before the engines are heard
constexpr double kNetStart = -400;        // earlier, so two PCs can line up their songs in the silence
const char* const kNames[2] = {"BAXTER", "FORTHINGTON"};
const SDL_Color kWhite{255, 255, 255, 255}, kYellow{255, 224, 70, 255}, kBlue{90, 180, 255, 255}, kRed{255, 90, 80, 255},
    kGreen{120, 240, 130, 255}, kGrey{190, 200, 210, 255};

struct Options {
    std::string data, disc, shots, mode, snap, record;
    std::vector<double> times;
    bool autoplay = false, mute = false;
    bool easy = false, stalls = false, sounds = false, rising = false, solo = false, metronome = false, punishing = false, sabotage = false;
    int side = 1;
    int speed = 50;                  // tests: of the two-shuttle trial, percent
    double shiftMs = 0, until = 1e9;
    int dropP1 = -1, dropP2 = -1, restarts = -1, hide = -1, cpuMisses = 12, limit = 0, level = 1, early = 0;
    bool lanHost = false, lanJoin = false, lanCpu = false, lanAny = false;
    std::vector<std::string> peers;
    int netDelay = 0;
    uint16_t port = Link::kPort, peerPort = Link::kPort;
    Internet::Test internet;
    bool quietLog = false, testCpu = false;
    int token = 0;
    bool tour = false, previous = false, tone = false, hold = false;
    int voice = -1;
    bool noLan = false, onlineHost = false;
    std::string onlineJoin, back;   // codes
    double minutes = 0;
    std::string calibrate;           // tests: a pretend player's lateness, sound,picture in ms
    int offsets[2] = {0, 0};         // tests: the two offsets, for pictures
    std::string voices;              // tests: another folder for the own voices
    bool ownOnly = false;            // tests: HEAR THE OTHER PLAYER'S VOICES off
    bool recordVoices = false;       // tests: record all three from the pretend microphone and quit
    std::string open;                // the page to start on, for the launcher
    std::string pretend;             // tests: which way to meet the simulated player
    std::string controls;            // tests: the controls menu with two pretend gamepads
    double readyAfter = 0;           // tests: the computer says "ready" this many seconds after the connection
};

struct BotPress { double tick; int who; Button button; };   // tests: a pretend player
std::vector<BotPress> botPresses(const Song& song, Mode mode, double shift, int dropP1, int dropP2, bool endless);

inline std::string text(const char* format, auto... args) {
    char b[500];
    std::snprintf(b, sizeof b, format, args...);
    return b;
}

class Game {
public:
    Game(SDL_Window* window, SDL_Renderer* renderer, const Options& o)
        : window_(window), r_(renderer), options_(o), chart_(Json::load(o.data + "/chart.json")),
          sceneData_(Json::load(o.data + "/scene.json")), song_(Song::load(chart_, sceneData_)),
          scene_(renderer, o.data, sceneData_, song_) { normalButtons(0); normalButtons(1); }
    ~Game() { endPretend(); }

    // ---- drawing helpers; positions in the picture's own units, 0,0 in the middle
    static size_t letters(const std::string& s) { return std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; }); }
    static std::string cleanText(const std::string& s, size_t most);
    void label(float x, float y, float size, const std::string& s, SDL_Color c, int align = 0, bool shadow = true);
    void fitted(float x, float y, float size, float width, const std::string& s, SDL_Color c, int align = 0, bool shadow = true) { label(x, y, std::min(size, width / (8.0f * std::max<size_t>(1, letters(s)))), s, c, align, shadow); }   // smaller where it would be too wide
    void panel(float x, float y, float w, float h, Uint8 alpha);
    void disc(float x, float y, float rx, float ry, SDL_Color c);

    // ---- a match
    // Everything that is chosen before a match on this PC.
    struct Play {
        Mode mode = Mode::CoopTraining;
        bool cpu = false;            // the other side is played by the computer
        int me = -1;                 // the only person's side (0 = Baxter, left; 1 = Forthington, right), or -1 for two people
        int missLimit = 0;           // above 0: a challenge
        bool rising = false, easyCourse = false, punishing = false, sabotage = false;
        bool twin = false;           // two shuttles
    };
    struct Burst { double tick = -1e9, ahead = 0; Shot shot = Shot::Fast; bool cancelled = false; };   // ahead: ticks it still had to go
    void begin(const Play& p, bool withSound = true);
    // Two shuttles: app_twin.cpp
    void beginTwin(const Play& p, bool withSound);
    void flushTwin();
    void stepTwin(double tick, double seconds);
    void twinScreen();
    void reportTwin() const;
    void endNetRound();

    // ---- playing with another PC
    void openOnline(bool host, const Link::Setup& setup, const std::optional<Code>& code = {});
    void findCode(Uint64 now);
    // A code was typed or pasted: the host's, on the page for it, or the one a guest sent back, while hosting.
    bool typing() const { return (state_ == Menu && page_ == EnterCode) || (state_ == Lobby && !over_ && online_ && link_ && link_->host() && !link_->connected()); }
    void typeCode(const std::string& more);
    void useTyped();
    void pasteCode();
    void copyCode();
    // TEST-CPU: "COMPUTER PLAYS HERE" (in TEST TOOLS) is for testing alone with two PCs. To take it
    // out, remove every line marked so, and testCpu_ from here.
    bool computerHere() const { return options_.lanCpu || (testCpu_ && link_); }
    void logNet(const std::string& what) const;
    const char* modeName() const;
    std::string netText() const;
    void openLink(bool host, const Link::Setup& setup = {});
    void openLan(bool host);
    void closeLink(const std::string& why);
    void beginRound(const Link::Round& round);
    void leaveIfEnded();
    void runLink(Uint64 now);
    void reportNet() const;

    double msTicks(double ms, double tick) const { return ms / 1000.0 / song_.secondsPerTick * match_->tempo().speed(tick); }
    double offsetTicks(double tick) const { return msTicks(offsetMs_, tick); }
    // The place in the song that the picture shows. With a press that counts as exactly on the beat, everything is where it belongs
    // (a dot in the middle of its ring), as far as the screen is not late; the picture offset is how late it is.
    double shown(double tick) const { return tick + msTicks(pictureMs_ - offsetMs_, tick); }

    // ---- calibration: app_calibrate.cpp. Part 0 is the sound, 1 the picture.
    struct Calibration {
        enum Step { Off, Ask, Tap, Failed, Done } step = Off;
        int part = 0, ms[2] = {0, 0}, ahead = 0;   // ahead: pressed this long before the picture, which no screen can cause
        bool both = false, measured[2] = {false, false};
        Uint64 since = 0;
        double tapped = -1e9;
        Taps taps;
        Taps::Result result = Taps::Fine;
        bool first() const { return step == Ask && !measured[0]; }   // nobody has tapped yet
    };
    bool calibrating() const { return cal_.step != Calibration::Off; }
    void startCalibration(int part, bool both);
    void calibrationStep(Calibration::Step step, int part);
    void endCalibration(bool keep);
    void calibrationKey(const SDL_Event& e);
    void runCalibration(Uint64 now);
    void calibrationScreen();
    void calibrationTest();

    void flush();

    // ---- own voices, one set for each plane. On one PC they are the planes' whoever flies them. Over a network each player's
    // shots have that player's set, or all have ours (HEAR THE OTHER PLAYER'S VOICES off). clip: see clipOf().
    static constexpr int kPreview = -3;   // for PLAY; -1 and -2 are the metronome
    static int voiceId(int who, int clip) { return -10 - who * kClips - clip; }
    bool theirSide(int who) const { return link_ && who != me_; }
    void setVoices();
    bool hearsTheirs(int who) const { return theirSide(who) && hearVoices_; }
    bool ownVoice(int who, int clip) const { return has_[who][clip] && !(hearsTheirs(who) && friendMuted_); }
    void sayOwn(int who, int clip, double tick) const;
    std::string voicesDir() const;
    std::string voiceFile(int clip) const { return voicesDir() + "/" + kClipFiles[clip]; }
    void loadVoices();
    void playClip(int clip);
    void deleteClip(int clip);
    bool recording() const { return rec_.clip >= 0; }
    bool recordingSlow() const { return rec_.clip % kClipKinds == kSlowClip; }
    // One step of the count-in: the beat of the call for SLOW SHOT, slower for the others.
    double recStep() const { return recordingSlow() ? 48 * song_.secondsPerTick : 0.6; }
    int recSteps() const { return recordingSlow() ? 7 : 3; }   // SLOW: three beats to listen, a rest, three to count
    void shareVoices() { if (link_) link_->offerClips(useVoices_ ? packClips(own_) : std::vector<uint8_t>{}); }
    void startRecording(int clip);
    void stopRecording();
    void runRecording(Uint64 now);
    void recordingBox();

    Veil veil() const;
    void sabotageSigns();
    void press(int who, Button b, double tick);
    void metronome();
    void step(double tick, double seconds);
    void burstDots(const Event& e);
    void drawBurst(const Burst& b, float x, float y);
    void cueLane(int who);
    void cueRing(float x, float y, float beat, float size = 1);   // beat: 1 on the beat, down to 0 before the next
    void cueDot(float x, float y, SDL_Color c, float size = 1);

    std::string laneOwner(int who) const { return me_ < 0 ? text("PLAYER %d", who + 1) : who == me_ ? "YOU" : link_ ? "PARTNER" : "CPU"; }
    const char* name(int who) const { return me_ < 0 ? (who ? "P2" : "P1") : who == me_ ? "YOUR" : link_ ? "RIVAL" : "CPU"; }

    void hud();
    void copycatSigns();
    SDL_Color turnColour(int who) const;
    void results();

    // ---- menus
    enum Page { Main, Single, Couch, Lan, Online, Settings, EnterCode, Voices, ModePage, Calibrate, Controls, Buttons, TestTools, kPages };
    // value: a setting, changed with left and right (act gets -1 or 1; Enter counts as right). Otherwise Enter does it (act gets 0).
    // heading: drawn above it, where a new group begins.
    struct Item { std::string label, value, help; std::function<void(int)> act; std::string heading = {}; };
    static const char* const kLevels[5];
    struct Device {                  // what a player plays with. id and nth: which gamepad, see padId()
        enum Kind { Auto, Keyboard, Pad } kind = Auto;
        int id = 0, nth = 0;
        bool operator==(const Device&) const = default;
    };
    static constexpr int kLeftTrigger = 100, kRightTrigger = 101;   // beside SDL's buttons

    void openPage(Page p);
    bool easy() const { return easyCourse_ || options_.easy; }
    void playHere();
    void addModes(std::vector<Item>& v);
    void addMetronome(std::vector<Item>& v);
    void addSide(std::vector<Item>& v);
    // Settings and the pages below it open from every menu, also over a lobby, which goes on behind them.
    static bool settingsPage(Page p) { return p == Settings || p == Voices || p == Calibrate || p == Controls || p == Buttons || p == TestTools; }
    bool menuOpen() const { return state_ == Menu || over_; }
    void openSettings();
    void closeSettings();
    void addTestCpu(std::vector<Item>& v);
    std::vector<Item> menuItems();
    void box(float x, float y, float w, float h, SDL_Color c);
    void voicesMenu(const std::vector<Item>& items, int chosen);
    void menu();

    // ---- who plays with what, at one PC: app_controls.cpp
    static std::string keyName(int scancode);
    static std::string buttonName(int b, SDL_GamepadType type);
    void normalButtons(int who);
    int padId(size_t i) const;
    int padNth(size_t i) const;
    std::string padName(size_t i) const;
    int devicePad(int who) const;
    bool automatic(int who) const;
    int ownerOfKeys(int set) const;   // set: whose keys they are when nobody has chosen anything
    int ownerOfPad(size_t index) const;
    std::string deviceText(int who) const;
    void changeDevice(int who, int d);
    SDL_GamepadType padType(int who) const;
    std::string padText(int who, int b) const;
    std::string handText(int who) const;
    std::string hitText() const;
    bool hitOf(const SDL_Event& e, int& who, Button& button) const;
    bool triggerButton(const SDL_Event& e, SDL_Event& as);
    int& cell(int n);
    void askButton(int n);
    void clearButton();
    void takeButton(const SDL_Event& e);
    void buttonsMenu(const std::vector<Item>& items, int chosen);

    // ---- TEST-CPU: a second copy of the game on this PC as the other player, to see the lobbies and play from them alone
    void runPretend(Uint64 now);
    void endPretend();

    void codeBox(float y);
    void onlineLobby();

    // ---- the online lobby: the host chooses the match there, the guest sees every choice at once
    struct ModeText { const char *name, *help; Mode mode; bool limited; bool twin = false; };   // limited: ends after a number of misses
    static constexpr int kOnlineModes = 7;
    static const ModeText kModes[kOnlineModes];                          // in the lobby's order, which the settings file keeps
    void addOptions(std::vector<Item>& v, const ModeText& t, bool net);      // those that do something in this mode
    static int modeIndex(const Link::Setup& s);
    Link::Setup onlineSetup() const;
    std::vector<Item> lobbyItems();
    bool inLobby() const { return state_ == Lobby && !over_ && room_ && link_ && link_->synced(); }

    // ---- voice: while connected online. Off until this player turns it on.
    void voice();
    static bool pretendDevices() { const char* d = SDL_GetCurrentAudioDriver(); return d && std::string(d) == "disk"; }
    bool realMicForbidden() const { return options_.quietLog && !pretendDevices(); }   // tests never listen in the room
    bool heldToTalk() const;
    void voiceSigns(float left, float right, float y);
    void addVoice(std::vector<Item>& v);
    bool voiceKeys(SDL_Scancode k);
    static constexpr size_t kLongestDraft = 120;   // letters
    void openWriting();
    void closeWriting();
    void addDraft(const std::string& more) { draft_ = cleanText(draft_ + more, kLongestDraft); }
    void sayText(const std::string& s);
    void sendDraft();
    void readTexts();
    void chatBox();
    void toLobby(const std::string& why);
    void matchLobby();
    void lobby();

    void render();

    // ---- controls
    void changeHide(int delta) { hide_ = static_cast<Hide>(std::clamp(static_cast<int>(hide_) + delta, 0, 3)); save(); }
    std::string hideText() const;
    void choose(int delta);
    void adjust(int delta);
    void accept();
    void back();
    void idle();
    void fullscreen() {
        if (!window_) return;
        fullScreen_ = !(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN);
        SDL_SetWindowFullscreen(window_, fullScreen_);
        save();
    }

    void handle(const SDL_Event& e);

    // ---- settings, kept next to the program
    std::string settingsPath() const;
    std::string codePath() const { return settingsPath().substr(0, settingsPath().size() - 12) + "last-code.txt"; }
    void saveCode() const;
    void loadCode();
    void loadSettings();
    void save() const;
    void report() const;
    int run();

    // ---- only for tests: app_tests.cpp
    void beginTest(bool withSound);
    void runBot(double tickNow, Uint64 now);
    void recordingTest();
    void lobbyTour();
    void restartTest();
    void controlsTest();
    void pretendTest();
    void snap(const char* name);
    void drawAndSnap(const char* name) { render(); snap(name); }
    void snapshot();
    int shots(SDL_Surface* target);
    void showMenuShot(SDL_Surface* target);

private:
    struct Note { Judge judge = Judge::Good; double error = 0, tick = -1e9; bool early = false, wrong = false; };
    enum State { Menu, Lobby, Playing, Results };
    struct NetStats { bool lined = false; int count = 0, refused = 0; double sum = 0, worst = 0, low = 1e9, high = -1e9, nudged = 0, stall = 0; };
    SDL_Window* window_;
    SDL_Renderer* r_;
    Options options_;
    Json chart_, sceneData_;
    Song song_;
    Scene scene_;
    Sound sound_;
    std::unique_ptr<Match> match_, idleMatch_;
    std::vector<BotPress> bot_;
    size_t nextBot_ = 0;
    std::vector<Cpu> cpu_;                // empty unless playing against the computer
    std::unique_ptr<Twin> twin_;          // set while a two-shuttle match is on screen
    std::vector<TwinCpu> twinCpu_;
    int trialSpeed_ = 50;                 // percent; not kept
    std::unique_ptr<Link> link_;
    NetStats net_;
    int me_ = -1;                         // the only player at this PC, or -1 when both are
    Play play_;
    Link::Setup hostSetup_;
    Uint64 roleSince_ = 0, lastRun_ = 0, readyAt_ = 0, reopenAt_ = 0;
    Hide hide_ = static_cast<Hide>(3);
    bool fullScreen_ = false;
    int limit_ = 3;                       // misses a challenge ends after
    bool rising_ = false, metronome_ = false, punishing_ = false, sabotage_ = false;
    size_t announced_ = 0;                // sabotages already written down
    int level_ = 1;                       // of the computer: Level
    int side_ = 0;                        // the one person's player: 0 Baxter, 1 Forthington
    Device device_[2];
    int keyOf_[2][2][2] = {}, padOf_[2][2][2] = {};   // [player][A, B][first, second]; 0 or -1: none
    int buttonsOf_ = 0, asking_ = -1;     // the page Buttons: whose, and the cell that waits for a press
    std::map<std::pair<SDL_JoystickID, int>, bool> triggers_;
    int stick_[2] = {0, 0};
    bool pretend_ = false, pretendDone_ = false;      // TEST-CPU: SIMULATED PLAYER
    SDL_Process* pretendProcess_ = nullptr;
    double nextTick_ = 0;                 // of the metronome
    double endSpeed_ = 1;
    int netDelay_ = 0, restartStep_ = 0;
    Page page_ = Main, settingsFrom_ = Main;   // where BACK in the settings goes
    bool over_ = false;                   // the settings are open over the lobby
    std::string lostNotice_;              // why the lobby behind them is gone
    int pick_ = 0;                        // the mode on ModePage: kModes
    bool solo_ = true;                    // ModePage: against or with the computer, else two people
    int tourStep_ = 0, testRecorded_ = 0;
    bool tourSaid_ = false;
    Talk talk_, recorder_;                // recorder_: only while a clip is recorded
    ClipSet own_, theirs_;                // theirs: of this connection, in memory only
    bool useVoices_ = true, hearVoices_ = true, has_[2][kClips] = {};
    size_t voiceLength_[2][kClips] = {};
    struct Recording { int clip = -1, ticked = 0; Uint64 began = 0; float level = 0; bool snapped = false; ClipSamples raw; } rec_;
    int voiceMode_ = 0, volume_ = 100;    // 0 off, 1 hold V, 2 open
    int microphone_ = 0;                  // see microphoneId(); chosen in the launcher
    bool matchVoice_ = false, micMuted_ = false, friendMuted_ = false, micFailed_ = false;
    Uint64 theirVoiceAt_ = 0, speakerTry_ = 0, nextTone_ = 0;
    int voiceSent_ = 0, voiceGot_ = 0;    // since the match or the connection began
    VoiceEncoder toneMaker_;
    std::deque<std::pair<Uint64, VoiceFrame>> echo_;   // TEST-CPU
    std::string lastCode_;                // the one typed last
    struct Said { bool mine; std::string text; };
    std::vector<Said> chat_;              // of this connection; never written to the disk
    std::string draft_;
    bool writing_ = false;
    Uint64 writingSince_ = 0;
    int unread_ = 0;
    int onlineMode_ = 0, lobbyChoice_ = 0;
    std::string lobbyNotice_;
    bool testCpu_ = false;            // TEST-CPU
    std::optional<Code> rejoin_;      // TEST-CPU
    bool room_ = false;                   // a lobby where the host chooses the match: online and LAN, not the computer partners of the tests
    bool online_ = false, asked_ = false, routerOpen_ = false;
    uint8_t token_ = 0;
    std::string code_, typed_, typedNotice_;   // our own code; the one being typed
    Uint64 copiedAt_ = 0;
    std::unique_ptr<Internet> internet_;
    std::vector<std::unique_ptr<Internet>> closing_;   // still closing a port
    std::string notice_;
    std::vector<SDL_Gamepad*> pads_;
    State state_ = Menu;
    Mode mode_ = Mode::CoopEasy;
    Note note_[2];
    double earlyDue_[2] = {-1, -1};
    int earlyCount_ = 0, shownRally_ = 0;
    double rallyTick_ = -1e9;             // when the rally counter last changed
    struct { double tick = -1e9; Shot shot = Shot::Fast; int number = 0; } copied_;   // copycat: the last shot played
    double wrongAt_ = -1e9;               // copycat: the last wrong shot, whose, and the one that was right
    int wrongWho_ = 0;
    Shot wrongShot_ = Shot::Fast;
    Burst bursts_[2];                     // the last dot of each player that broke up
    double tick_ = 0, idleTick_ = 0;
    int choice_[kPages] = {};
    int offsetMs_ = 0, pictureMs_ = 0;     // how late this player hears and sees the game, their own reaction included
    Calibration cal_;
    bool easyCourse_ = false, quit_ = false;
};
