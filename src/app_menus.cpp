// SPDX-License-Identifier: GPL-3.0-or-later
// The menus, and the drawing they and the rest share.
#include "app.h"

const char* const Game::kLevels[5] = {"EASY", "MEDIUM", "HARD", "MASTER", "NEVER MISSES"};
const Game::ModeText Game::kModes[kOnlineModes] = {
    {"COMPETITIVE", "A = FAST gives your rival 1 beat, B = SLOW gives 2. Fewest misses in one song wins.", Mode::Versus, false},
    {"CHALLENGE", "Competitive without an end: whoever reaches the number of misses below first is out.", Mode::Versus, true},
    {"CO-OP TRAINING", "Play the song together. Both players' next shots are shown: hit with A or B.", Mode::CoopTraining, false},
    {"CO-OP EASY", "Only Forthington's next shots are shown: yellow is fast, blue is slow.", Mode::CoopEasy, false},
    {"CO-OP MEMORY", "Nothing is shown. Listen, and hit on the beat with A or B.", Mode::CoopMemory, false},
    {"COPYCAT", "Take turns flying BOTH planes: play the whole rally from memory, then add a shot.", Mode::Copycat, true}};

int Game::modeIndex(Mode mode, int missLimit) {
    for (int i = 0; i < kOnlineModes; ++i)
        if (kModes[i].mode == mode && (mode != Mode::Versus || kModes[i].limited == (missLimit > 0))) return i;
    return 0;
}

// Only what the font can show; also for what comes from the other PC.
std::string Game::cleanText(const std::string& s, size_t most) {
    std::string out;
    const char* p = s.c_str();
    size_t left = s.size();
    while (left && most) {
        const Uint32 c = SDL_StepUTF8(&p, &left);
        if (!c) break;
        if (c < 32 || (c > 126 && c < 161 && c != 160)) continue;
        --most;
        if (c == 0x2018 || c == 0x2019) out += '\'';
        else if (c == 0x201C || c == 0x201D) out += '"';
        else if (c == 0x2013 || c == 0x2014) out += '-';
        else if (c == 160) out += ' ';
        else if (c < 127) out += static_cast<char>(c);
        else if (c >= 192 && c < 256) out += "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy"[c - 192];   // SDL's font does not draw these
        else if (c >= 190 && c < 192) out += '?';
        else if (c < 256) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
        else out += '?';
    }
    return out;
}

void Game::label(float x, float y, float size, const std::string& s, SDL_Color c, int align, bool shadow) {
    const SDL_FRect v = scene_.view();
    const float k = scene_.viewScale() * size, w = 8 * k * letters(s);
    const float px = v.x + v.w / 2 + x * scene_.viewScale() - (align == 0 ? w / 2 : align > 0 ? w : 0);
    const float py = v.y + v.h / 2 + y * scene_.viewScale() - 4 * k;
    SDL_SetRenderScale(r_, k, k);
    for (int pass = shadow ? 0 : 1; pass < 2; ++pass) {
        const float off = pass ? 0.0f : 0.7f;
        if (pass) SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
        else SDL_SetRenderDrawColor(r_, 0, 0, 0, static_cast<Uint8>(c.a * 3 / 4));
        SDL_RenderDebugText(r_, px / k + off, py / k + off, s.c_str());
    }
    SDL_SetRenderScale(r_, 1, 1);
}

void Game::panel(float x, float y, float w, float h, Uint8 alpha) {
    const SDL_FRect v = scene_.view();
    const float k = scene_.viewScale();
    const SDL_FRect box{v.x + v.w / 2 + x * k, v.y + v.h / 2 + y * k, w * k, h * k};
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r_, 10, 24, 48, alpha);
    SDL_RenderFillRect(r_, &box);
}

void Game::disc(float x, float y, float rx, float ry, SDL_Color c) {
    const SDL_FRect v = scene_.view();
    const float k = scene_.viewScale();
    SDL_Vertex p[34]{};
    int index[96];
    const SDL_FColor f{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    for (int i = 0; i < 33; ++i) {
        const float a = i * 6.2831853f / 32;
        const float in = i == 32 ? 0.0f : 1.0f;
        p[i].position = {v.x + v.w / 2 + (x + in * rx * std::cos(a)) * k, v.y + v.h / 2 + (y + in * ry * std::sin(a)) * k};
        p[i].color = f;
    }
    for (int i = 0; i < 32; ++i) { index[i * 3] = 32; index[i * 3 + 1] = i; index[i * 3 + 2] = (i + 1) % 32; }
    SDL_RenderGeometry(r_, nullptr, p, 33, index, 96);
}

void Game::openPage(Page p) {
    page_ = p;
    if (p == EnterCode) choice_[p] = 0;
    notice_.clear();
    typedNotice_.clear();
    typed_.clear();
    if (window_) p == EnterCode ? SDL_StartTextInput(window_) : SDL_StopTextInput(window_);
}

void Game::playHere(Mode mode, bool challenge) {
    Play p;
    p.mode = mode;
    p.cpu = page_ == Single;
    p.me = p.cpu ? side_ : -1;
    p.missLimit = challenge ? limit_ : 0;
    p.rising = rising_;
    p.punishing = punishing_;
    p.easyCourse = easy();
    begin(p);
}

void Game::addModes(std::vector<Item>& v) {
    const bool lan = page_ == Lan, solo = page_ == Single;
    const std::string pre = lan ? "HOST: " : "", post = solo ? ": YOU VS CPU" : "";
    for (int i : {2, 3, 4, 0, 1, 5}) {   // co-op first
        const ModeText& t = kModes[i];
        const char* help = solo && t.mode == Mode::CoopEasy ? "Only your own next shots are shown: yellow is fast, blue is slow." : t.help;
        v.push_back({pre + t.name + (duel(t.mode) ? post : ""), "", help, [this, lan, &t](int) {
            const Link::Setup setup{t.mode, easy(), t.limited ? limit_ : 0, rising_, side_, punishing_, sabotage_};
            if (lan) openLink(true, setup);
            else playHere(t.mode, t.limited);
        }});
    }
}

void Game::addOptions(std::vector<Item>& v) {
    v.push_back({"METRONOME", metronome_ ? "ON" : "OFF", "Ticks on every beat, in any mode.", [this](int) { metronome_ = !metronome_; save(); }});
    v.push_back({"PUNISHING MODE", punishing_ ? "ON" : "OFF", "One press per shuttle, no second chances.", [this](int) { punishing_ = !punishing_; save(); }});
    if (page_ == Lan || page_ == Online) v.push_back({"SABOTAGE", sabotage_ ? "ON" : "OFF", "Competitive and Challenge: five Perfect hits make trouble for the other player.", [this](int) { sabotage_ = !sabotage_; save(); }});
    v.push_back({"SPEED", rising_ ? "50% TO 150%" : "NORMAL", "50% TO 150%: starts at half speed and gets 10% faster every 16 beats. Not for Copycat.", [this](int) { rising_ = !rising_; save(); }});
    v.push_back({"COURSE", easyCourse_ ? "EASY" : "NORMAL", "EASY keeps the view clear: no cloud banks or snow in front of the planes later in the song.", [this](int) { easyCourse_ = !easyCourse_; save(); }});
    v.push_back({"CHALLENGE ENDS AFTER", text("%d %s", limit_, limit_ == 1 ? "MISS" : "MISSES"), "How often a player may miss before a challenge or a copycat is over, from 1 to 15.",
                 [this](int d) { limit_ = std::clamp(limit_ + d, 1, 15); save(); }});
}

void Game::addSide(std::vector<Item>& v) {
    v.push_back({"PLAY AS", side_ ? "FORTHINGTON" : "BAXTER", side_ ? "The cat on the right, who hits first in co-op." : "The dog on the left, who returns the shots in co-op.",
                 [this](int) { side_ = 1 - side_; save(); }});
}

void Game::addTestCpu(std::vector<Item>& v) {   // TEST-CPU
    v.push_back({"TEST: COMPUTER PLAYS HERE", testCpu_ ? kLevels[level_] : "OFF", "For testing alone. Set this on the other PC, then join from there: the computer plays that side.",
                 [this](int d) {
                     const int n = ((testCpu_ ? level_ + 1 : 0) + d + 6) % 6;
                     testCpu_ = n > 0;
                     if (n) { level_ = n - 1; save(); }
                 }});
}

std::vector<Game::Item> Game::menuItems() {
    std::vector<Item> v;
    const auto go = [this](Page p) { return [this, p](int) { openPage(p); }; };
    const auto addTrial = [this](std::vector<Item>& v) {
#ifndef FOR_FRIENDS
        v.push_back({"TWO SHUTTLES (TRIAL)", "", "Red and blue at once. No sabotage, own voices, copycat, punishing or SPEED here.",
                     [this](int) { trialFrom_ = page_; openPage(Trial); }});
#endif
    };
    switch (page_) {
    case Main:
        v = {{"SINGLE PLAYER", "", "Play with or against the computer.", go(Single)},
             {"COUCH PLAY", "", "Two players at this PC.", go(Couch)},
             {"LAN PLAY", "", "With another PC on your network.", go(Lan)},
             {"ONLINE PLAY", "", "With a friend over the internet, using a code.", go(Online)},
             {"SETTINGS", "", "Screen, sound delay and network.", go(Settings)},
             {"QUIT", "", "", [this](int) { quit_ = true; }}};
        return v;
    case Single:
        addModes(v);
        addTrial(v);
        addSide(v);
        {
            static const char* helps[] = {"If you lose you need practice. In co-op the computer never misses.", "A small challenge. In co-op the computer never misses.",
                                          "Difficult to beat. In co-op the computer never misses.",
                                          "Almost impossible to beat. In co-op the computer never misses.",
                                          "The computer hits every shot. In Competitive, a draw is the best you can get."};
            v.push_back({"CPU SKILL", kLevels[level_], helps[level_], [this](int d) { level_ = (level_ + d + 5) % 5; save(); }});
        }
        addOptions(v);
        break;
    case Couch:
        addModes(v);
        addTrial(v);
        for (int who = 0; who < 2; ++who)
            v.push_back({who ? "PLAYER 2 (FORTHINGTON)" : "PLAYER 1 (BAXTER)", controlText(who), "What this player plays with. AUTO shares out the keys and gamepads there are.",
                         [this, who](int d) { changeControl(who, d); }});
        addOptions(v);
        break;
    case Lan:
        v.push_back({"JOIN A GAME", "", "Finds the game that is waiting on your network. The host has chosen the mode and the options.", [this](int) { openLink(false); }});
        addModes(v);
        addSide(v);
        addOptions(v);
        break;
    case Online:
        v.push_back({"HOST A GAME", "", "You get a code to send to a friend. You choose the mode together, once they are there.", [this](int) { openOnline(true, onlineSetup()); }});
        v.push_back({"JOIN WITH A CODE", "", "Your friend hosts and sends you a code.", go(EnterCode)});
        break;
    case EnterCode:
        if (!lastCode_.empty()) v.push_back({"USE PREVIOUS CODE (" + lastCode_ + ")", "", "", [this](int) { typed_.clear(); typeCode(lastCode_); }});
        v.push_back({"CONNECT", "", "", [this](int) { useTyped(); }});
        v.push_back({"PASTE THE CODE", "", "", [this](int) { pasteCode(); }});
        v.push_back({"BACK", "", "", go(Online)});
        return v;
    case Settings:
        v = {{"FULL SCREEN", (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) ? "ON" : "OFF", "Also with F11.", [this](int) { fullscreen(); }},
             {"LAN: HIDE DELAY", hideText(), "Competitive. 1 never guesses. 2 plays your rival's swing on the beat, 3 also their racket.", [this](int d) { changeHide(d); }},
             {"LAN: PRETEND DELAY", text("%d ms", netDelay_), "For testing on a LAN: holds up everything between the PCs. Online Play does not use it.",
              [this](int d) { netDelay_ = std::clamp(netDelay_ + 10 * d, 0, 300); }}};
#ifndef FOR_FRIENDS
        addTestCpu(v);   // TEST-CPU
#endif
        v.insert(v.begin(), {"CALIBRATION", "", text("For a TV or Bluetooth, or if hits feel off. Now: sound %d ms, picture %d ms.", offsetMs_, pictureMs_), go(Calibrate)});
        v.push_back({"YOUR OWN VOICES", "", "Record your own shout, call and scream.", go(Voices)});
        break;
    case Calibrate: {
        const auto change = [this](int& ms, int d) { ms = std::clamp(ms + Taps::kStep * d, Taps::kLeast, Taps::kMost); save(); };
        v = {{"AUTO CALIBRATION", "", "Press along with a metronome, then with dots. Takes under a minute and sets both offsets.", [this](int) { startCalibration(0, true); }},
             {"SOUND TEST ONLY", "", "Press along with a metronome.", [this](int) { startCalibration(0, false); }},
             {"PICTURE TEST ONLY", "", "Press when each dot's line meets the ring's line, without any sound.", [this](int) { startCalibration(1, false); }},
             {"SET BOTH TO 0", "", "As in a new copy of the game.", [this](int) { offsetMs_ = pictureMs_ = 0; save(); notice_ = "BOTH ARE 0 ms NOW."; }},
             {"SOUND OFFSET", text("%d ms", offsetMs_), "How late you press to the sound. Raise it if you hit on the beat and get LATE.", [this, change](int d) { change(offsetMs_, d); }},
             {"PICTURE OFFSET", text("%d ms", pictureMs_), "How late your screen is. Raise it if the picture lags behind the music.", [this, change](int d) { change(pictureMs_, d); }}};
        v.push_back({"BACK", "", "", go(Settings)});
        return v;
    }
    case Trial: {   // TRIAL, two shuttles
        v.push_back({"START", "", "A = FAST, B = SLOW. Blue joins after 8 good hits. Fewest misses in the song wins.", [this](int) {
            Play p;
            p.twin = true;
            p.mode = Mode::Versus;
            p.cpu = trialFrom_ == Single;
            p.me = p.cpu ? side_ : -1;
            p.easyCourse = easy();
            begin(p);
        }});
        v.push_back({"TRIAL SPEED", text("%d%%", trialSpeed_), "How fast the song goes in this mode: 50% to 100%.",
                     [this](int d) { trialSpeed_ = 50 + ((trialSpeed_ - 50) / 10 + d + 6) % 6 * 10; }});
        if (trialFrom_ == Single) {
            addSide(v);
            v.push_back({"CPU SKILL", kLevels[level_], "How often the computer misses.", [this](int d) { level_ = (level_ + d + 5) % 5; save(); }});
        }
        v.push_back({"BACK", "", "", go(trialFrom_)});
        return v;
    }
    case Voices: {
        static const char* helps[] = {"The voice on this plane's fast shots, in Competitive, Challenge and Copycat.",
                                      "This plane's \"bum bum bum\" call, in Competitive, Challenge and Copycat.", "A scream when this plane misses, on top of the miss sound."};
        for (int k = 0; k < kClips; ++k) {
            v.push_back({"RECORD", "", helps[k % kClipKinds], [this, k](int) { startRecording(k); }});
            v.push_back({"PLAY", "", helps[k % kClipKinds], [this, k](int) { playClip(k); }});
            v.push_back({"DELETE", "", helps[k % kClipKinds], [this, k](int) { deleteClip(k); }});
        }
        v.push_back({"USE MY VOICES", useVoices_ ? "ON" : "OFF", "OFF: both planes sound as in the original.", [this](int) { useVoices_ = !useVoices_; save(); }});
        v.push_back({"HEAR THE OTHER PLAYER'S VOICES", hearVoices_ ? "ON" : "OFF", "LAN and Online. OFF: your own recordings on their shots too. F3 (mute friend) silences theirs.", [this](int) { hearVoices_ = !hearVoices_; save(); }});
        v.push_back({"BACK", "", "", go(Settings)});
        return v;
    }
    default: break;
    }
    v.push_back({"BACK", "", "", go(Main)});
    return v;
}

void Game::box(float x, float y, float w, float h, SDL_Color c) {   // x, y: the middle of its top edge
    const SDL_FRect v = scene_.view();
    const float k = scene_.viewScale();
    const SDL_FRect at{v.x + v.w / 2 + (x - w / 2) * k, v.y + v.h / 2 + y * k, w * k, h * k};
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(r_, &at);
}

void Game::menu() {
    if (calibrating()) return calibrationScreen();
    const auto items = menuItems();
    choice_[page_] = std::clamp(choice_[page_], 0, static_cast<int>(items.size()) - 1);
    const int chosen = choice_[page_];
    const SDL_Color bar{255, 224, 70, 235}, dark{10, 24, 48, 255};
    if (page_ == Main) {
        label(0, -165, 5, "AIR RALLY FOR TWO", kYellow);
        for (size_t i = 0; i < items.size(); ++i) {
            const bool on = static_cast<int>(i) == chosen, big = i < 4;
            const float y = big ? -90.0f + 42 * i : 88.0f + 28 * (i - 4), h = big ? 36.0f : 23.0f, w = big ? 340.0f : 200.0f;
            box(0, y - h / 2, w, h, on ? bar : SDL_Color{10, 24, 48, 190});
            label(0, y, big ? 2.4f : 1.5f, items[i].label, on ? dark : kWhite, 0, !on);
        }
        box(0, 190, 832, 38, {10, 24, 48, 190});
    } else {
        static const char* titles[kPages] = {"", "SINGLE PLAYER", "COUCH PLAY", "LAN PLAY", "ONLINE PLAY", "SETTINGS", "JOIN WITH A CODE", "YOUR OWN VOICES", "TWO SHUTTLES (TRIAL)", "CALIBRATION"};
        box(0, -228, 832, 456, {10, 24, 48, 185});
        label(0, -192, 4, titles[page_], kYellow);
        if (page_ == Voices) return voicesMenu(items, chosen);
        if (page_ == EnterCode) {
            label(0, -130, 1.5f, "Type the 12 letters and digits your friend sent you.", kWhite);
            codeBox(-70);
            label(0, -25, 1.3f, typedNotice_, kRed);
        }
        float y = page_ == EnterCode ? 20.0f : page_ == Settings || page_ == Calibrate ? -110.0f : -154.0f;
        bool options = false;
        for (size_t i = 0; i < items.size(); ++i) {
            const Item& item = items[i];
            const bool on = static_cast<int>(i) == chosen, setting = !item.value.empty(), last = i + 1 == items.size();
            if ((setting && !options && i) || last) y += 9;   // a gap before the options, and before BACK
            options = options || setting;
            const bool tight = items.size() > 15;   // with the trial's row
            const float h = setting ? (tight ? 17.0f : 18.5f) : last ? 21.0f : tight ? 19.0f : items.size() > 14 ? 20.0f : 23.0f;   // the longest page
            if (on) box(0, y - h / 2, last ? 200.0f : 640.0f, h, bar);
            if (setting) {
                label(-305, y, 1.4f, item.label, on ? dark : kWhite, -1, !on);
                label(150, y, 1.4f, on ? "< " + item.value + " >" : item.value, on ? dark : kYellow, 0, !on);
            } else {
                label(0, y, last ? 1.5f : 1.9f, item.label, on ? dark : kWhite, 0, !on);
            }
            y += h + 1;
        }
    }
    if (page_ == EnterCode) { label(0, 193, 1.0f, "ENTER: select     CTRL+V: paste     ESC: back", kGrey); return; }
    const std::string& help = items[chosen].help;
    label(0, page_ == Main ? 201.0f : 172.0f, 1.1f, notice_.empty() ? help : notice_, notice_.empty() ? kWhite : page_ == Calibrate ? kGreen : kRed);
    if (page_ == Main) label(0, 218, 1.0f, "ARROWS or gamepad: choose     ENTER or A: select", kGrey);
    else {
        label(0, 193, 1.0f, page_ == Couch ? "A / B on the keys: Z / X or , / .     On a gamepad: bottom / right or left"
                                          : "A = Z, Space or ,     B = X or .     On a gamepad: A = bottom, B = right or left", kGrey);
        label(0, 212, 1.0f, "ENTER: select     LEFT / RIGHT: change     ESC: back     In a match, ESC or Start: menu", kGrey);
    }
}

// ---- who plays with what, at one PC
// The owner of a set of keys (0: Z X, 1: , .) or of a gamepad, or -1. A choice counts first; AUTO gets what is left.
int Game::ownerOfKeys(int set) const {
    for (int who = 0; who < 2; ++who) if (control_[who] == (set ? KeysRight : KeysLeft)) return who;
    return control_[set] == Auto ? set : control_[1 - set] == Auto ? 1 - set : -1;
}

int Game::ownerOfPad(size_t index) const {
    const auto taken = [&](size_t pad) { return control_[0] == static_cast<int>(Pad1 + pad) ? 0 : control_[1] == static_cast<int>(Pad1 + pad) ? 1 : -1; };
    if (taken(index) >= 0) return taken(index);
    size_t free = 0;
    for (size_t i = 0; i < index; ++i) free += taken(i) < 0;
    for (int who = 0; who < 2; ++who) if (control_[who] == Auto && free-- == 0) return who;
    return -1;
}

std::string Game::controlText(int who) const {
    const int c = control_[who];
    if (c == KeysLeft) return "KEYS Z, X";
    if (c == KeysRight) return "KEYS COMMA, PERIOD";
    if (c >= Pad1) return text("GAMEPAD %d%s", c - Pad1 + 1, c - Pad1 < static_cast<int>(pads_.size()) ? "" : " (NOT THERE)");
    std::string s;
    const auto add = [&](const std::string& x) { s += (s.empty() ? "" : " OR ") + x; };
    if (ownerOfKeys(0) == who) add("Z, X");
    if (ownerOfKeys(1) == who) add("COMMA, PERIOD");
    for (size_t i = 0; i < pads_.size(); ++i) if (ownerOfPad(i) == who) add(text("PAD %d", static_cast<int>(i) + 1));
    return "AUTO: " + s;
}

void Game::changeControl(int who, int d) {
    const int n = Pad1 + std::clamp(static_cast<int>(pads_.size()), 2, 4);
    do control_[who] = (control_[who] + d + n) % n;
    while (control_[who] != Auto && control_[who] == control_[1 - who]);
    save();
}

void Game::codeBox(float y) {   // what has been typed so far
    std::string shown;
    for (int i = 0; i < 12; ++i) {
        if (i == 4 || i == 8) shown += '-';
        shown += i < static_cast<int>(typed_.size()) ? typed_[i] : '.';
    }
    box(0, y - 20, 420, 40, {10, 24, 48, 235});
    label(0, y, 3, shown, typed_.empty() ? kGrey : kYellow);
}
