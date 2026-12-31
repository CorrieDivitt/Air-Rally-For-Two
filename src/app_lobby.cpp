// SPDX-License-Identifier: GPL-3.0-or-later
// The lobbies: waiting for the other player, choosing the match, text and voice chat.
#include "app.h"

// Over the internet, until the other player is there.
void Game::onlineLobby() {
    panel(-390, -200, 780, 400, 225);
    const Uint64 now = SDL_GetTicksNS();
    const double waited = (now - roleSince_) / 1e9;
    const std::string copy = now - copiedAt_ < 1500000000ull && copiedAt_ ? "COPIED!" : "CTRL+C or gamepad X: COPY THE CODE";
    if (link_->host()) {
        label(0, -170, 2.6f, code_.empty() ? "ASKING YOUR ROUTER..." : "YOUR CODE", kYellow);
        if (code_.empty()) {
            label(0, -100, 1.3f, waited > 9 ? "No answer from the internet. Is this PC online?" : "This takes a few seconds.", waited > 9 ? kRed : kWhite);
        } else {
            box(0, -145, 500, 54, {10, 24, 48, 255});
            label(0, -118, 4, code_, kWhite);
            label(0, -76, 1.2f, copy, kGrey);
            label(0, -48, 1.3f, "Send it to your friend. They choose ONLINE PLAY, then JOIN WITH A CODE.", kWhite);
            label(0, -26, 1.2f, routerOpen_ ? "Your router lets them in, until you leave. Waiting for them..." : "Your router did not open the way, so they may have to send a code back.", routerOpen_ ? kGreen : kYellow);
            if (link_->strictRouter() && !routerOpen_) label(0, -8, 1.1f, "This router makes direct play difficult. If it fails, let your friend host.", kRed);
            label(0, 26, 1.3f, "Did they get a code too? Type it, or paste it (CTRL+V, gamepad Y):", kWhite);
            codeBox(62);
            label(0, 98, 1.2f, typedNotice_, typed_.size() == 12 && typedNotice_.starts_with("THANK") ? kGreen : kRed);
        }
    } else {
        label(0, -170, 2.6f, waited > 5 ? "NOT THROUGH YET..." : "CONNECTING...", kYellow);
        if (waited > 5 && !code_.empty()) {
            label(0, -110, 1.3f, "Send this code back to the host, who types it in on their screen.", kWhite);
            box(0, -80, 500, 54, {10, 24, 48, 255});
            label(0, -53, 4, code_, kWhite);
            label(0, -8, 1.2f, copy, kGrey);
            label(0, 30, 1.2f, "Stay on this screen: it connects by itself. Is your friend hosting right now?", kWhite);
            if (link_->strictRouter()) label(0, 60, 1.1f, "This router makes direct play difficult. If it fails, host the game yourself.", kRed);
        } else if (waited > 9) {
            label(0, -60, 1.3f, "No answer from the internet. Is this PC online?", kRed);
        }
    }
    label(0, 135, 1.1f, "A code contains your internet address in disguise. Only give it to people you know.", kGrey);
    label(0, 175, 1.2f, "ESC: LEAVE", kGrey);
}

Link::Setup Game::onlineSetup() const {
    const ModeText& t = kModes[onlineMode_];
    return {t.mode, easy(), t.limited ? limit_ : 0, rising_, side_, punishing_, sabotage_};
}

std::vector<Game::Item> Game::lobbyItems() {
    std::vector<Item> v, own;
    const Link::Setup& g = link_->setup();
    const std::string ready = link_->ready() ? "WAITING FOR THE OTHER PLAYER..." : link_->peerReady() ? "START! (THE OTHER PLAYER IS READY)" : "READY!";
    v.push_back({ready, "", "The match starts when both players are ready.", [this](int) { if (computerHere()) return; if (link_->host()) link_->setSetup(onlineSetup()); link_->setReady(); }});   // ready for what is on the screen now
    if (link_->host()) {
        v.push_back({"MODE", kModes[onlineMode_].name, kModes[onlineMode_].help, [this](int d) { onlineMode_ = (onlineMode_ + d + kOnlineModes) % kOnlineModes; save(); }});
        addSide(v);
        addOptions(own);
        v.insert(v.end(), own.begin() + 1, own.end() - (kModes[onlineMode_].limited ? 0 : 1));   // the metronome is each player's own; the number of misses is only for the challenge
        if (kModes[onlineMode_].mode != Mode::Versus) std::erase_if(v, [](const Item& i) { return i.label == "SABOTAGE"; });
        if (kModes[onlineMode_].mode == Mode::Copycat) std::erase_if(v, [](const Item& i) { return i.label == "SPEED"; });
    } else {
        addOptions(own);
        v.push_back({"MODE", kModes[modeIndex(g.mode, g.missLimit)].name, "", nullptr});
        v.push_back({"PLAY AS", link_->side() ? "FORTHINGTON" : "BAXTER", "", nullptr});
        v.push_back({"PUNISHING MODE", g.punishing ? "ON" : "OFF", "", nullptr});
        if (g.mode == Mode::Versus) v.push_back({"SABOTAGE", g.sabotage ? "ON" : "OFF", "", nullptr});
        if (g.mode != Mode::Copycat) v.push_back({"SPEED", g.rising ? "50% TO 150%" : "NORMAL", "", nullptr});
        v.push_back({"COURSE", g.easy ? "EASY" : "NORMAL", "", nullptr});
        if (g.missLimit) v.push_back({"CHALLENGE ENDS AFTER", text("%d %s", g.missLimit, g.missLimit == 1 ? "MISS" : "MISSES"), "", nullptr});
    }
    v.push_back(own.front());
    v.push_back({"HIDE DELAY", hideText(), "Competitive. 1 never guesses. 2 plays your rival's swing on the beat, 3 also their racket.", [this](int d) { changeHide(d); }});
    addVoice(v);
    v.push_back({"WRITE A MESSAGE", "", "Or press T. Enter sends it, Esc goes back to the options.", [this](int) { openWriting(); }});
    v.push_back({"LEAVE", "", "Ends the connection.", [this](int) { back(); }});
    lobbyChoice_ = std::clamp(lobbyChoice_, 0, static_cast<int>(v.size()) - 1);
    while (!v[lobbyChoice_].act) lobbyChoice_ = (lobbyChoice_ + 1) % static_cast<int>(v.size());
    return v;
}

// ---- voice: while connected online. Off until this player turns it on.
void Game::voice() {
    const Uint64 now = SDL_GetTicksNS();
    if (!link_ || !link_->synced() || link_->ended() || !(online_ || options_.tone)) {
        if (talk_.speakerOpen()) talk_.close();
        micFailed_ = false;
        return;
    }
    if (!talk_.speakerOpen() && now > speakerTry_) {   // in the lobby, long before a match
        speakerTry_ = now + 5000000000ull;
        talk_.openSpeaker();
    }
    const bool match = state_ == Playing, lobbyOn = voiceMode_ != 0 || (state_ == Results && matchVoice_);
    const bool want = (!computerHere() || pretendDevices()) && (match ? matchVoice_ : lobbyOn);
    if (!want) {
        if (talk_.micOpen()) talk_.closeMic();
        micFailed_ = false;
    } else if (!talk_.micOpen() && !micFailed_) {
        micFailed_ = realMicForbidden() || !talk_.openMic();
    }
    const bool held = heldToTalk();
    const Talk::Send how = micMuted_ ? Talk::Send::No : match || voiceMode_ == 2 || (state_ == Results && matchVoice_) ? Talk::Send::Speaking : held ? Talk::Send::Always : Talk::Send::No;
    for (const VoiceFrame& f : talk_.listen(how)) { link_->sendVoice(f); ++voiceSent_; }
    if (options_.tone && match && now >= nextTone_) {   // tests: as much to send as somebody who never stops talking
        nextTone_ = std::max(nextTone_ + 20000000, now);
        VoiceSamples x;
        for (int i = 0; i < kVoiceSamples; ++i) x[i] = static_cast<Sint16>(SDL_rand(8000) - 4000);
        link_->sendVoice(toneMaker_.encode(x));
        ++voiceSent_;
    }
    talk_.setVolume(options_.mute && !pretendDevices() ? 0.0f : volume_ / 100.0f);
    for (const VoiceFrame& f : link_->takeVoice()) {
        ++voiceGot_;
        theirVoiceAt_ = now;
        if (testCpu_) { echo_.push_back({now + 1000000000, f}); continue; }   // TEST-CPU: the computer repeats what it hears
        if (!friendMuted_ && (!match || matchVoice_ || options_.tone)) talk_.hear(f);
    }
    while (!echo_.empty() && echo_.front().first <= now) {   // TEST-CPU
        VoiceFrame f = echo_.front().second;
        echo_.pop_front();
        link_->sendVoice(f);
    }
}

bool Game::heldToTalk() const {
    if (writing_ || voiceMode_ != 1 || state_ == Playing) return false;
    if (options_.hold) return true;
    if (SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_V]) return true;
    return std::any_of(pads_.begin(), pads_.end(), [](SDL_Gamepad* g) { return SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER); });
}

void Game::voiceSigns(float left, float right, float y) {
    const Uint64 now = SDL_GetTicksNS();
    const bool talking = theirVoiceAt_ && now < theirVoiceAt_ + 250000000;
    const bool match = state_ == Playing;
    if (match ? matchVoice_ : voiceMode_ != 0 || (state_ == Results && matchVoice_)) {
        if (micFailed_) label(left, y, 1.0f, "NO MICROPHONE FOUND", kRed, -1);
        else if (micMuted_) label(left, y, 1.0f, "MIC: MUTED (F2)", kGrey, -1);
        else if (talk_.sending()) label(left, y, 1.0f, "MIC: SENDING", kGreen, -1);
        else label(left, y, 1.0f, !match && voiceMode_ == 1 ? "MIC: HOLD V" : "MIC: ON (F2)", kYellow, -1);
    }
    if (friendMuted_) label(right, y, 1.0f, "FRIEND: MUTED (F3)", kGrey, 1);
    else if (talking && (!match || matchVoice_)) label(right, y, 1.0f, "FRIEND: TALKING", kGreen, 1);
}

void Game::addVoice(std::vector<Item>& v) {
    static const char* names[] = {"OFF", "HOLD V TO TALK", "OPEN MICROPHONE"};
    const std::string name = talk_.micName();
    const std::string mic = micFailed_ ? "No microphone was found. Windows' sound settings choose which one is used." : name.empty() ? "Your friend hears you only after you turn this on." : cleanText("Uses " + name, 90);
    v.push_back({"MY VOICE", names[voiceMode_], mic, [this](int d) { voiceMode_ = (voiceMode_ + d + 3) % 3; micFailed_ = false; save(); }});
    v.push_back({"VOICE IN MATCHES", matchVoice_ ? "ON" : "OFF", "ON: you hear each other during a match too, if your friend also turns it on.", [this](int) { matchVoice_ = !matchVoice_; micFailed_ = false; save(); }});
    v.push_back({"FRIEND'S VOICE", friendMuted_ ? "MUTED" : text("%d%%", volume_), "Left and right: how loud. F3, or Back on a gamepad, mutes your friend at any time.", [this](int d) {
                     if (friendMuted_) { friendMuted_ = false; return; }
                     volume_ = std::clamp(volume_ + 10 * d, 0, 200);
                     save();
                 }});
    v.push_back({"FRIEND'S SOUND BITES", hearVoices_ ? "ON" : "OFF", "ON: their shots have the voices they recorded. OFF: yours.", [this](int) { hearVoices_ = !hearVoices_; save(); }});
}

bool Game::voiceKeys(SDL_Scancode k) {
    if (!link_ || !link_->synced()) return false;
    if (k == SDL_SCANCODE_F2 && online_) micMuted_ = !micMuted_;
    else if (k == SDL_SCANCODE_F3) friendMuted_ = !friendMuted_;
    else return false;
    return true;
}

void Game::openWriting() {
    writing_ = true;
    writingSince_ = SDL_GetTicksNS();
    if (window_) SDL_StartTextInput(window_);
}

void Game::closeWriting() {
    writing_ = false;
    if (window_) SDL_StopTextInput(window_);
}

void Game::sayText(const std::string& s) {
    link_->say(s);
    chat_.push_back({true, s});
}

void Game::sendDraft() {
    const size_t first = draft_.find_first_not_of(' ');
    if (first == std::string::npos) return closeWriting();
    sayText(draft_.substr(first));
    draft_.clear();
}

void Game::readTexts() {
    for (const std::string& s : link_->takeTexts()) {
        chat_.push_back({false, cleanText(s, kLongestDraft)});
        if (state_ != Lobby) ++unread_;
        if (testCpu_) sayText(cleanText("The computer read: " + s, kLongestDraft));   // TEST-CPU
    }
    if (chat_.size() > 100) chat_.erase(chat_.begin(), chat_.end() - 100);
}

// The newest lines that fit, the newest at the bottom.
void Game::chatBox() {
    constexpr size_t kWide = 42;
    constexpr int kLines = 17;
    box(212, -118, 392, 270, {10, 24, 48, 235});
    label(24, -105, 1.3f, "CHAT", kYellow, -1);
    label(400, -105, 1.0f, writing_ ? "ENTER: send   ESC: done" : "T: write", kGrey, 1);
    struct Line { std::string text; SDL_Color color; };
    std::vector<Line> lines;
    for (const Said& m : chat_) {
        std::string rest = (m.mine ? "YOU: " : "FRIEND: ") + m.text;
        while (!rest.empty()) {
            size_t end = 0, space = 0;   // bytes
            for (size_t n = 0; end < rest.size() && n < kWide; ++n) {
                if (rest[end] == ' ') space = end;
                do ++end; while (end < rest.size() && (rest[end] & 0xC0) == 0x80);
            }
            if (end < rest.size() && rest[end] != ' ' && space > 8) end = space;
            lines.push_back({rest.substr(0, end), m.mine ? kBlue : kWhite});
            rest.erase(0, end);
            if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
        }
    }
    const int from = std::max(0, static_cast<int>(lines.size()) - kLines);
    for (int i = from; i < static_cast<int>(lines.size()); ++i) label(24, -86 + 12.5f * (i - from), 1.1f, lines[i].text, lines[i].color, -1);
    if (lines.empty()) label(212, 10, 1.1f, "No messages yet.", kGrey);
    box(212, 128, 384, 20, writing_ ? SDL_Color{40, 70, 110, 255} : SDL_Color{20, 38, 66, 255});
    std::string shown = draft_;
    while (letters(shown) > kWide - 1) do shown.erase(0, 1); while (!shown.empty() && (shown[0] & 0xC0) == 0x80);
    if (writing_ && SDL_GetTicksNS() / 400000000 % 2) shown += '_';
    label(24, 138, 1.1f, shown.empty() && !writing_ ? "Press T to write" : shown, writing_ ? kWhite : kGrey, -1);
}

void Game::toLobby(const std::string& why) {   // from a match or its result, still connected
    sound_.stop();
    cpu_.clear();
    state_ = Lobby;
    lobbyNotice_ = why;
    lobbyChoice_ = 0;
    readyAt_ = SDL_GetTicksNS() + 1000000000ull;
    idle();
}

void Game::matchLobby() {
    const auto items = lobbyItems();
    const SDL_Color bar{255, 224, 70, 235}, dark{10, 24, 48, 255};
    box(0, -228, 832, 456, {10, 24, 48, 185});
    label(0, -192, 4, "LOBBY", kYellow);
    const double ping = link_->roundTripMs();
    label(0, -158, 1.3f, text("You are %s, on the %s.", kNames[link_->side()], link_->side() ? "right" : "left"), kWhite);
    label(0, -140, 1.1f, text(ping > 60 ? "There and back: %.0f ms. That is far: the other player's hits may come late." : "There and back: %.0f ms", ping), ping > 60 ? kYellow : kGrey);
    float y = -106;
    for (size_t i = 0; i < items.size(); ++i) {
        const Item& item = items[i];
        const bool on = static_cast<int>(i) == lobbyChoice_ && !writing_, setting = !item.value.empty(), last = i + 1 == items.size();
        if (i == 1 || (item.label == "METRONOME" && item.act) || item.label == "MY VOICE" || item.label == "WRITE A MESSAGE") y += 5;   // what is each player's own stands apart
        const float h = i ? 15.0f : 24.0f;
        if (on && !writing_) box(-200, y - h / 2, 412, h, bar);
        if (setting) {
            label(-400, y, 1.2f, item.label, on ? dark : item.act ? kWhite : kGrey, -1, !on);
            label(0, y, 1.2f, on ? "< " + item.value + " >" : item.value, on ? dark : kYellow, 1, !on);
        } else {
            label(-200, y, 1.3f, item.label, on ? dark : kWhite, 0, !on);
        }
        y += h + 1;
    }
    chatBox();
    voiceSigns(20, 404, 160);
    unread_ = 0;
    const std::string who = computerHere() ? "THE COMPUTER PLAYS ON THIS PC." : link_->host() ? "" : "The host chooses the mode and the options.";
    const std::string& help = items[lobbyChoice_].help;
    label(0, 176, 1.1f, !lobbyNotice_.empty() ? lobbyNotice_ : lobbyChoice_ || who.empty() ? help : who, lobbyNotice_.empty() ? kWhite : kYellow);
    label(0, 193, 1.0f, "A = Z, Space or ,     B = X or .     On a gamepad: A = bottom, B = right or left", kGrey);
    label(0, 212, 1.0f, "ENTER: select     LEFT / RIGHT: change     ESC: leave     In a match, ESC or Start: back here", kGrey);
}

void Game::lobby() {
    if (online_ && !link_->connected()) return onlineLobby();
    if (inOnlineLobby()) return matchLobby();
    panel(-330, -120, 660, 230, 215);
    const bool found = link_->connected(), set = found && link_->synced();
    label(0, -80, 2.6f, set ? "CONNECTED!" : found ? "SETTING THE CLOCKS..." : link_->host() || options_.lanAny ? "WAITING FOR A PLAYER..." : "LOOKING FOR A GAME...", kYellow);
    if (!found) label(0, -30, 1.3f, options_.lanAny ? "On the other PC: LAN PLAY, then JOIN or HOST" : link_->host() ? "On the other PC: LAN PLAY, then JOIN A GAME" : "On the other PC: LAN PLAY, then HOST", kWhite);
    if (set) {
        const Link::Setup& g = link_->setup();
        const char* mode = kModes[modeIndex(g.mode, g.missLimit)].name;
        label(0, -48, 1.5f, g.missLimit ? text("%s, OUT AFTER %d", mode, g.missLimit) : mode, kWhite);
        label(0, -27, 1.1f, text("SPEED: %s     COURSE: %s     PUNISHING: %s%s", g.rising && g.mode != Mode::Copycat ? "50% TO 150%" : "NORMAL", g.easy ? "EASY" : "NORMAL", g.punishing ? "ON" : "OFF",
                                 g.mode != Mode::Versus ? "" : g.sabotage ? "     SABOTAGE: ON" : "     SABOTAGE: OFF"), kGrey);
        label(0, -7, 1.3f, text("You are %s, on the %s", kNames[link_->side()], link_->side() ? "right" : "left"), kWhite);
        const bool far = online_ && link_->roundTripMs() > 60;
        label(0, 12, far ? 1.1f : 1.0f, text(far ? "There and back: %.0f ms. That is far: your rival's hits may come late" : "There and back: %.1f ms", link_->roundTripMs()), far ? kYellow : kGrey);
        label(0, 35, 1.6f, link_->ready() ? "WAITING FOR THE OTHER PLAYER..." : "PRESS ENTER WHEN YOU ARE READY", link_->ready() ? kGrey : kWhite);
    }
    if (set && link_->delayMs()) label(0, 62, 1.1f, text("PRETEND DELAY: %d ms EACH WAY  (in SETTINGS)", link_->delayMs()), kYellow);
    if (set) label(0, 78, 1.1f, "HIDE DELAY: " + hideText() + "  (UP / DOWN)", kGrey);
    label(0, 96, 1.2f, computerHere() ? "THE COMPUTER PLAYS ON THIS PC.  ESC: LEAVE" : "ESC: LEAVE", kGrey);
}
