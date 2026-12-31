// SPDX-License-Identifier: GPL-3.0-or-later
// The menus, and the drawing they and the rest share.
#include "app.h"

const char* const Game::kLevels[5] = {"EASY", "MEDIUM", "HARD", "MASTER", "NEVER MISSES"};
const Game::ModeText Game::kModes[kOnlineModes] = {
    {"COMPETITIVE", "Send a FAST or SLOW shot. Fewest misses in one song wins.", Mode::Versus, false},
    {"CHALLENGE", "Endless match. Play until you run out of lives.", Mode::Versus, true},
    {"CO-OP TRAINING", "Play the song together. Both players' next shots are shown: hit with A or B.", Mode::CoopTraining, false},
    {"CO-OP EASY", "Only Forthington's next shots are shown: yellow is fast, blue is slow.", Mode::CoopEasy, false},
    {"CO-OP MEMORY", "Nothing is shown. Listen, and hit on the beat with A or B.", Mode::CoopMemory, false},
    {"COPYCAT", "Take turns flying BOTH planes: play the whole rally from memory, then add a shot.", Mode::Copycat, true},
    {"TWO SHUTTLES", "Red and blue at once: blue joins after 8 good hits. Fewest misses in the song wins.", Mode::Versus, false, true}};

int Game::modeIndex(const Link::Setup& s) {
    for (int i = 0; i < kOnlineModes; ++i)
        if (kModes[i].mode == s.mode && kModes[i].twin == s.twin && (s.mode != Mode::Versus || kModes[i].limited == (s.missLimit > 0))) return i;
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
    const bool aside = settingsPage(p) || settingsPage(page_);   // a visit to the settings leaves the page before it as it was
    page_ = p;
    if (!aside) {
        if (p == EnterCode || p == ModePage) choice_[p] = 0;
        typedNotice_.clear();
        typed_.clear();
    }
    notice_.clear();
    if (window_) p == EnterCode ? SDL_StartTextInput(window_) : SDL_StopTextInput(window_);
}

void Game::openSettings() {
    if (state_ == Playing || (menuOpen() && settingsPage(page_)) || (link_ && !room_)) return;
    if (state_ == Results) back();   // to the lobby, or the page of the mode
    if (state_ == Lobby) {
        over_ = true;
        link_->notReady();           // a match must not begin meanwhile
        closeWriting();
        choice_[Settings] = 0;
        page_ = Settings;
        notice_.clear();
        return;
    }
    settingsFrom_ = page_;
    choice_[Settings] = 0;
    openPage(Settings);
}

void Game::closeSettings() {
    if (over_) {
        over_ = false;
        notice_.clear();
        if (typing() && window_) SDL_StartTextInput(window_);
        return;
    }
    openPage(settingsFrom_);
    notice_ = std::exchange(lostNotice_, "");
}

void Game::playHere() {
    const ModeText& t = kModes[pick_];
    Play p;
    p.mode = t.mode;
    p.twin = t.twin;
    p.cpu = solo_;
    p.me = p.cpu ? side_ : -1;
    p.missLimit = t.limited ? limit_ : 0;
    p.rising = rising_ && !t.twin;
    p.punishing = punishing_ && !t.twin;
    p.easyCourse = easy();
    begin(p);
}

void Game::addModes(std::vector<Item>& v) {
    const bool solo = page_ == Single;
    for (int i : {2, 3, 4, 0, 1, 5, 6}) {   // co-op first
        const ModeText& t = kModes[i];
        const char* help = solo && t.mode == Mode::CoopEasy ? "Only your own next shots are shown: yellow is fast, blue is slow." : t.help;
        const char* heading = i == 2 ? (solo ? "CO-OP WITH THE COMPUTER" : "CO-OP") : i ? "" : solo ? "AGAINST THE COMPUTER" : "AGAINST EACH OTHER";
        v.push_back({t.name + (duel(t.mode) ? 0 : 6), "", help, [this, i, solo](int) { pick_ = i; solo_ = solo; openPage(ModePage); }, heading});   // under its heading, without "CO-OP "
    }
}

void Game::addMetronome(std::vector<Item>& v) {
    v.push_back({"METRONOME", metronome_ ? "ON" : "OFF", "Ticks on every beat. Only you hear it.", [this](int) { metronome_ = !metronome_; save(); }});
}

void Game::addOptions(std::vector<Item>& v, const ModeText& t, bool net) {
    if (t.limited)
        v.push_back({"ENDS AFTER", text("%d %s", limit_, limit_ == 1 ? "MISS" : "MISSES"), "How often a player may miss before it is over, from 1 to 15.",
                     [this](int d) { limit_ = std::clamp(limit_ + d, 1, 15); save(); }});
    if (!t.twin) v.push_back({"PUNISHING MODE", punishing_ ? "ON" : "OFF", "One press per shuttle, no second chances.", [this](int) { punishing_ = !punishing_; save(); }});
    if (net && t.mode == Mode::Versus && !t.twin) v.push_back({"SABOTAGE", sabotage_ ? "ON" : "OFF", "Five Perfect hits make trouble for the other player.", [this](int) { sabotage_ = !sabotage_; save(); }});
    if (t.twin && !net) v.push_back({"SPEED", text("%d%%", trialSpeed_), "How fast the song goes in this mode: 50% to 100%.", [this](int d) { trialSpeed_ = 50 + ((trialSpeed_ - 50) / 10 + d + 6) % 6 * 10; }});
    if (!t.twin && t.mode != Mode::Copycat) v.push_back({"SPEED", rising_ ? "BPM INCREASES" : "NORMAL", "BPM INCREASES: starts at half speed and gets 10% faster every 16 beats.", [this](int) { rising_ = !rising_; save(); }});
    v.push_back({"COURSE", easyCourse_ ? "EASY" : "NORMAL", "EASY keeps the view clear: no cloud banks or snow in front of the planes later in the song.", [this](int) { easyCourse_ = !easyCourse_; save(); }});
}

void Game::addSide(std::vector<Item>& v) {
    v.push_back({"PLAY AS", side_ ? "FORTHINGTON" : "BAXTER", side_ ? "The cat on the right, who hits first in co-op." : "The dog on the left, who returns the shots in co-op.",
                 [this](int) { side_ = 1 - side_; save(); }});
}

void Game::addTestCpu(std::vector<Item>& v) {   // TEST-CPU
    v.push_back({"COMPUTER PLAYS THIS SIDE", testCpu_ ? kLevels[level_] : "OFF", "With two PCs: set this on the other one and join from there. The computer plays that side.",
                 [this](int d) {
                     const int n = ((testCpu_ ? level_ + 1 : 0) + d + 6) % 6;
                     testCpu_ = n > 0;
                     if (n) { level_ = n - 1; save(); }
                 }});
}

std::vector<Game::Item> Game::menuItems() {
    std::vector<Item> v;
    const auto go = [this](Page p) { return [this, p](int) { openPage(p); }; };
    switch (page_) {
    case Main:
        v = {{"SINGLE PLAYER", "", "Play with or against the computer.", go(Single)},
             {"COUCH PLAY", "", "Two players at this PC.", go(Couch)},
             {"LAN PLAY", "", "With another PC on your network.", go(Lan)},
             {"ONLINE PLAY", "", "With a friend over the internet, using a code.", go(Online)},
             {"SETTINGS", "", "Calibration, screen, voices and controls. F1 opens them from any menu.", [this](int) { openSettings(); }},
             {"QUIT", "", "", [this](int) { quit_ = true; }}};
        return v;
    case Single:
    case Couch:
        addModes(v);
        break;
    case ModePage: {
        const ModeText& t = kModes[pick_];
        v.push_back({"START", "", solo_ && t.mode == Mode::CoopEasy ? "Only your own next shots are shown: yellow is fast, blue is slow." : t.help, [this](int) { playHere(); }});
        if (solo_) addSide(v);
        if (solo_ && duel(t.mode)) {   // in co-op it never misses
            static const char* helps[] = {"If you lose you need practice.", "A small challenge.", "Difficult to beat.", "Almost impossible to beat.",
                                          "The computer hits every shot. In Competitive, a draw is the best you can get."};
            v.push_back({"CPU SKILL", kLevels[level_], helps[level_], [this](int d) { level_ = (level_ + d + 5) % 5; save(); }});
        }
        addOptions(v, t, false);
        if (!t.twin) addMetronome(v);
        v.push_back({"BACK", "", "", go(solo_ ? Single : Couch)});
        return v;
    }
    case Lan:
        v.push_back({"HOST A GAME", "", "The other PC finds you by itself. You choose the mode together, once it is there.", [this](int) { openLan(true); }});
        v.push_back({"JOIN A GAME", "", "Finds the game that is waiting on your network.", [this](int) { openLan(false); }});
        break;
    case Online:
        v.push_back({"HOST A GAME", "", "You get a code to send to a friend. You choose the mode together, once they are there.", [this](int) { openOnline(true, onlineSetup()); }});
        v.push_back({"JOIN WITH A CODE", "", "Your friend hosts and sends you a code.", go(EnterCode)});
        break;
    case EnterCode:
        if (pretend_) v.push_back({"JOIN THE SIMULATED PLAYER", "", "", [this](int) { openOnline(false, {}, Code{*parsePlace("127.0.0.1:47811"), 99}); }});   // TEST-CPU
        if (!lastCode_.empty()) v.push_back({"USE PREVIOUS CODE (" + lastCode_ + ")", "", "", [this](int) { typed_.clear(); typeCode(lastCode_); }});
        v.push_back({"CONNECT", "", "", [this](int) { useTyped(); }});
        v.push_back({"PASTE THE CODE", "", "", [this](int) { pasteCode(); }});
        v.push_back({"BACK", "", "", go(Online)});
        return v;
    case Settings:
        v = {{"CALIBRATION", "", text("For a TV or Bluetooth, or if hits feel off. Now: sound %d ms, picture %d ms.", offsetMs_, pictureMs_), go(Calibrate)},
             {"CONTROLS", "", "Keyboard or gamepad for each player, and which button is which shot.", go(Controls)},
             {"YOUR OWN VOICES", "", "Record your own shout, call and scream.", go(Voices)},
             {"FULL SCREEN", (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) ? "ON" : "OFF", "Also with F11.", [this](int) { fullscreen(); }}};
        v.push_back({"HIDE DELAY", hideText(), "LAN and Online. 1 never guesses. 2 plays your rival's swing on the beat, 3 also their racket.", [this](int d) { changeHide(d); }});
#ifndef FOR_FRIENDS
        v.push_back({"TEST TOOLS", "", "Only in this version, never in one for other players.", go(TestTools)});
#endif
        v.push_back({"BACK", "", "", [this](int) { closeSettings(); }});
        return v;
    case Controls:
        for (int who = 0; who < 2; ++who)
            v.push_back({who ? "PLAYER 2 (FORTHINGTON)" : "PLAYER 1 (BAXTER)", deviceText(who), "AUTO shares out what is connected. Alone or over a network, you can use everything.",
                         [this, who](int d) { changeDevice(who, d); }});
        for (int who = 0; who < 2; ++who)
            v.push_back({who ? "PLAYER 2: SET THE BUTTONS" : "PLAYER 1: SET THE BUTTONS", "", "Choose the key and the gamepad button for each shot.", [this, who](int) { buttonsOf_ = who; choice_[Buttons] = 0; openPage(Buttons); }});
        v.push_back({"BACK", "", "", go(Settings)});
        return v;
    case Buttons:
        for (int n = 0; n < 8; ++n) v.push_back({"", "", n < 4 ? "Press ENTER, then the key you want." : "Press ENTER, then the gamepad button you want. The triggers work too.", [this, n](int) { askButton(n); }});
        v.push_back({"DEFAULT CONTROLS", "", "This player's keys and buttons as in a new copy of the game.", [this](int) { normalButtons(buttonsOf_); save(); notice_ = "AS IN A NEW COPY."; }});
        v.push_back({"BACK", "", "", go(Controls)});
        return v;
#ifndef FOR_FRIENDS
    case TestTools:   // TEST-CPU
        v.push_back({"SIMULATED PLAYER", pretend_ ? "ON" : "OFF", "ON: HOST or JOIN in LAN and Online meets a computer player after a few seconds.", [this](int) { pretend_ = !pretend_; pretendDone_ = false; if (!pretend_) endPretend(); }});
        v.push_back({"PRETEND DELAY", text("%d ms", netDelay_), "LAN: holds up everything between the PCs, from the next connection on.",
                     [this](int d) { netDelay_ = std::clamp(netDelay_ + 10 * d, 0, 300); }});
        addTestCpu(v);
        v.push_back({"BACK", "", "", go(Settings)});
        return v;
#endif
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
    case Voices: {
        static const char* helps[] = {"The voice on this plane's fast shots, in Competitive, Challenge and Copycat.",
                                      "This plane's \"bum bum bum\" call, in Competitive, Challenge and Copycat.", "A scream when this plane misses, on top of the miss sound."};
        for (int k = 0; k < kClips; ++k) {
            v.push_back({"RECORD", "", helps[k % kClipKinds], [this, k](int) { startRecording(k); }});
            v.push_back({"PLAY", "", helps[k % kClipKinds], [this, k](int) { playClip(k); }});
            v.push_back({"DELETE", "", helps[k % kClipKinds], [this, k](int) { deleteClip(k); }});
        }
        v.push_back({"USE MY VOICES", useVoices_ ? "ON" : "OFF", "OFF: both planes sound as in the original. The clips are in the folder \"voices\" beside the game.", [this](int) { useVoices_ = !useVoices_; save(); shareVoices(); }});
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
        static const char* titles[kPages] = {"", "SINGLE PLAYER", "COUCH PLAY", "LAN PLAY", "ONLINE PLAY", "SETTINGS", "JOIN WITH A CODE", "YOUR OWN VOICES", "", "CALIBRATION", "CONTROLS", "SET THE BUTTONS", "TEST TOOLS"};
        box(0, -228, 832, 456, {10, 24, 48, 185});
        label(0, -192, 4, page_ == ModePage ? kModes[pick_].name : titles[page_], kYellow);
        if (over_) label(0, -164, 1.1f, unread_ ? "NEW MESSAGE IN THE LOBBY" : link_ && link_->connected() ? "The other player is here. The match waits for you." : "Your lobby stays open. Waiting for the other player.", kGreen);
        if (page_ == ModePage && solo_) fitted(0, -160, 1.1f, 810, hitText(), kGrey);
        else if (page_ == ModePage) {
            for (int who = 0; who < 2; ++who) fitted(0, -164.0f + 16 * who, 1.1f, 810, std::string(who ? "Forthington: " : "Baxter: ") + handText(who), kGrey);
        }
        if (page_ == Voices) return voicesMenu(items, chosen);
        if (page_ == Buttons) return buttonsMenu(items, chosen);
        if (page_ == EnterCode) {
            label(0, -130, 1.5f, "Type the 12 letters and digits your friend sent you.", kWhite);
            codeBox(-70);
            label(0, -25, 1.3f, typedNotice_, kRed);
        }
        float y = page_ == EnterCode ? 20.0f : page_ == Single || page_ == Couch ? -148.0f : -110.0f;
        bool options = false;
        for (size_t i = 0; i < items.size(); ++i) {
            const Item& item = items[i];
            const bool on = static_cast<int>(i) == chosen, setting = !item.value.empty(), last = i + 1 == items.size();
            if ((i && setting != options) || last) y += 9;   // a gap around the options, and before BACK
            options = setting;
            if (!item.heading.empty()) {
                if (i) y += 14;
                label(0, y, 1.4f, item.heading, kYellow);
                y += 25;
            }
            const float h = setting || last ? 21.0f : 25.0f;
            if (on) box(0, y - h / 2, last ? 200.0f : 640.0f, h, bar);
            if (setting) {
                label(-305, y, 1.4f, item.label, on ? dark : kWhite, -1, !on);
                const float from = -305 + 1.4f * 8 * letters(item.label) + 14, room = 2 * std::min(312.0f - 150, 150 - from);   // centred on 150
                fitted(150, y, 1.4f, room, on ? "< " + item.value + " >" : item.value, on ? dark : kYellow, 0, !on);
                if (page_ == Controls) { y += 17; fitted(-305, y, 1.0f, 610, "Now: " + handText(static_cast<int>(i)), kGrey, -1); y += 5; }
            } else {
                label(0, y, last ? 1.5f : 1.9f, item.label, on ? dark : kWhite, 0, !on);
            }
            y += h + 1;
        }
    }
    if (page_ == EnterCode) { label(0, 193, 1.0f, "ENTER: select     CTRL+V: paste     ESC: back     F1 or RB: SETTINGS", kGrey); return; }
    const std::string& help = items[chosen].help;
    fitted(0, page_ == Main ? 201.0f : 172.0f, 1.1f, 810, notice_.empty() ? help : notice_, notice_.empty() ? kWhite : page_ == Calibrate ? kGreen : kRed);
    if (page_ == Main) label(0, 218, 1.0f, "ARROWS or gamepad: choose     ENTER or A: select     F1 or RB: SETTINGS", kGrey);
    else {
        const bool values = std::any_of(items.begin(), items.end(), [](const Item& i) { return !i.value.empty(); });
        label(0, 206, 1.1f, std::string("ENTER: select     ") + (values ? "LEFT / RIGHT: change     " : "") + "ESC: back" + (settingsPage(page_) ? "" : "     F1 or RB: SETTINGS"), kGrey);
    }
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
