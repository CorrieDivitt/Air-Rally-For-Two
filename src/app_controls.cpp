// SPDX-License-Identifier: GPL-3.0-or-later
// Who plays with what at one PC, and which key or button is which shot.
#include "app.h"
#include "devices.h"

namespace {
bool playStation(SDL_GamepadType t) { return t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5; }
bool nintendo(SDL_GamepadType t) { return t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR; }

std::string capitals(std::string s) {
    for (char& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return s;
}
}  // namespace

std::string Game::keyName(int scancode) {
    if (!scancode) return "-";
    if (scancode == SDL_SCANCODE_COMMA) return "COMMA";
    if (scancode == SDL_SCANCODE_PERIOD) return "PERIOD";
    const SDL_Scancode s = static_cast<SDL_Scancode>(scancode);
    std::string name = SDL_GetKeyName(SDL_GetKeyFromScancode(s, SDL_KMOD_NONE, false));   // as printed on this keyboard
    if (name.empty()) name = SDL_GetScancodeName(s);
    return name.empty() ? text("KEY %d", scancode) : capitals(cleanText(name, 14));
}

// As printed on that kind of gamepad.
std::string Game::buttonName(int b, SDL_GamepadType type) {
    if (b < 0) return "-";
    const bool ps = playStation(type), n = nintendo(type);
    if (b == kLeftTrigger) return ps ? "L2" : n ? "ZL" : "LT";
    if (b == kRightTrigger) return ps ? "R2" : n ? "ZR" : "RT";
    switch (b) {
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return ps ? "L1" : n ? "L" : "LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return ps ? "R1" : n ? "R" : "RB";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return ps ? "L3" : "LEFT STICK";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return ps ? "R3" : "RIGHT STICK";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-PAD UP";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-PAD DOWN";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-PAD LEFT";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-PAD RIGHT";
    default: break;
    }
    switch (SDL_GetGamepadButtonLabelForType(type, static_cast<SDL_GamepadButton>(b))) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "CROSS";
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "CIRCLE";
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "SQUARE";
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "TRIANGLE";
    default: return text("BUTTON %d", b);
    }
}

void Game::normalButtons(int who) {
    static const int keys[2][2][2] = {{{SDL_SCANCODE_Z, SDL_SCANCODE_SPACE}, {SDL_SCANCODE_X, 0}},
                                      {{SDL_SCANCODE_COMMA, SDL_SCANCODE_KP_1}, {SDL_SCANCODE_PERIOD, SDL_SCANCODE_KP_2}}};
    static const int pads[2][2] = {{SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST}, {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_NORTH}};
    for (int b = 0; b < 2; ++b)
        for (int slot = 0; slot < 2; ++slot) {
            for (int& other : keyOf_[1 - who][b]) for (const auto& mine : keys[who]) if (other && (other == mine[0] || other == mine[1])) other = 0;   // a key belongs to one player
            padOf_[who][b][slot] = pads[b][slot];
        }
    for (int b = 0; b < 2; ++b) for (int slot = 0; slot < 2; ++slot) keyOf_[who][b][slot] = keys[who][b][slot];
    for (int b = 0; b < 2; ++b)      // the other player must not be left without a key
        if (!keyOf_[1 - who][b][0]) {
            std::swap(keyOf_[1 - who][b][0], keyOf_[1 - who][b][1]);
            if (!keyOf_[1 - who][b][0]) keyOf_[1 - who][b][0] = keys[1 - who][b][0];
        }
}

// ---- which gamepad is which. Two of the same kind without a serial number are told apart by the order they were connected in.
int Game::padId(size_t i) const { return gamepadId(pads_[i]); }

int Game::padNth(size_t i) const {
    int n = 0;
    for (size_t k = 0; k < i; ++k) n += padId(k) == padId(i);
    return n;
}

std::string Game::padName(size_t i) const {
    const char* name = SDL_GetGamepadName(pads_[i]);
    const std::string s = capitals(cleanText(name && *name ? name : "GAMEPAD", 30));
    int same = 0, before = 0;
    for (size_t k = 0; k < pads_.size(); ++k) {
        const char* other = SDL_GetGamepadName(pads_[k]);
        const bool alike = std::string(other ? other : "") == (name ? name : "");
        same += alike;
        before += alike && k < i;
    }
    return same > 1 ? s + text(" %d", before + 1) : s;
}

// The chosen gamepad, if it is connected; else -1.
int Game::devicePad(int who) const {
    if (device_[who].kind == Device::Pad)
        for (size_t i = 0; i < pads_.size(); ++i)
            if (padId(i) == device_[who].id && padNth(i) == device_[who].nth) return static_cast<int>(i);
    return -1;
}

// A choice counts first; AUTO gets what is left. A player whose gamepad is gone plays as with AUTO.
bool Game::automatic(int who) const { return device_[who].kind == Device::Auto || (device_[who].kind == Device::Pad && devicePad(who) < 0); }

int Game::ownerOfKeys(int set) const {
    return automatic(set) || device_[set].kind == Device::Keyboard ? set : automatic(1 - set) ? 1 - set : -1;
}

int Game::ownerOfPad(size_t index) const {
    const auto taken = [&](size_t pad) { return devicePad(0) == static_cast<int>(pad) ? 0 : devicePad(1) == static_cast<int>(pad) ? 1 : -1; };
    if (taken(index) >= 0) return taken(index);
    size_t free = 0;
    for (size_t i = 0; i < index; ++i) free += taken(i) < 0;
    for (int who = 0; who < 2; ++who) if (automatic(who) && free-- == 0) return who;
    return -1;
}

std::string Game::deviceText(int who) const {
    const int pad = devicePad(who);
    return device_[who].kind == Device::Auto ? "AUTO" : device_[who].kind == Device::Keyboard ? "KEYBOARD" : pad < 0 ? "GAMEPAD NOT CONNECTED" : padName(pad);
}

void Game::changeDevice(int who, int d) {
    std::vector<Device> all{{Device::Auto}, {Device::Keyboard}};
    for (size_t i = 0; i < pads_.size(); ++i)
        if (devicePad(1 - who) != static_cast<int>(i)) all.push_back({Device::Pad, padId(i), padNth(i)});
    const int n = static_cast<int>(all.size());
    const int at = static_cast<int>(std::find(all.begin(), all.end(), device_[who]) - all.begin());
    device_[who] = all[at == n ? (d > 0 ? 0 : n - 1) : (at + d + n) % n];
    save();
}

SDL_GamepadType Game::padType(int who) const {   // for the names of the buttons
    for (size_t i = 0; i < pads_.size(); ++i) if (ownerOfPad(i) == who) return SDL_GetGamepadType(pads_[i]);
    return pads_.empty() ? SDL_GAMEPAD_TYPE_XBOXONE : SDL_GetGamepadType(pads_[0]);
}

std::string Game::padText(int who, int b) const {
    const SDL_GamepadType t = padType(who);
    return buttonName(padOf_[who][b][0], t) + (padOf_[who][b][1] >= 0 ? ", " + buttonName(padOf_[who][b][1], t) : "");
}

// What this player has in hand at this moment.
std::string Game::handText(int who) const {
    std::string s;
    const auto add = [&](const std::string& x) { s += (s.empty() ? "" : "   or   ") + x; };
    for (int set = 0; set < 2; ++set) if (ownerOfKeys(set) == who) add("keys A = " + keyName(keyOf_[set][0][0]) + "  B = " + keyName(keyOf_[set][1][0]));
    for (size_t i = 0; i < pads_.size(); ++i) if (ownerOfPad(i) == who) add(padName(i));
    return s.empty() ? "nothing" : s;
}

// For one person at this PC, whose controls all of them are.
std::string Game::hitText() const {
    std::string s = "A = " + keyName(keyOf_[0][0][0]) + " or " + keyName(keyOf_[1][0][0]) + "     B = " + keyName(keyOf_[0][1][0]) + " or " + keyName(keyOf_[1][1][0]);
    if (!pads_.empty()) {
        const int who = std::max(0, ownerOfPad(0));
        s += "     Gamepad: A = " + padText(who, 0) + "   B = " + padText(who, 1);
    }
    return s;
}

// Is this press a shot, whose, and which? who: -1 when that control belongs to nobody.
bool Game::hitOf(const SDL_Event& e, int& who, Button& button) const {
    if (e.type == SDL_EVENT_KEY_DOWN) {
        for (int set = 0; set < 2; ++set)
            for (int b = 0; b < 2; ++b)
                for (const int key : keyOf_[set][b])
                    if (key && key == static_cast<int>(e.key.scancode)) { who = ownerOfKeys(set); button = b ? Button::B : Button::A; return true; }
    } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        who = -1;
        for (size_t i = 0; i < pads_.size(); ++i) if (SDL_GetGamepadID(pads_[i]) == e.gbutton.which) who = ownerOfPad(i);
        for (int b = 0; b < 2; ++b)
            for (const int x : padOf_[std::max(0, who)][b])
                if (x >= 0 && x == e.gbutton.button) { button = b ? Button::B : Button::A; return true; }
    }
    return false;
}

// The triggers are axes: pulled far enough they count as a button.
bool Game::triggerButton(const SDL_Event& e, SDL_Event& as) {
    if (e.type != SDL_EVENT_GAMEPAD_AXIS_MOTION || (e.gaxis.axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER && e.gaxis.axis != SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) return false;
    const int side = e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    bool& down = triggers_[{e.gaxis.which, side}];
    if (e.gaxis.value < 6000) down = false;
    if (down || e.gaxis.value < 12000) return false;
    down = true;
    as = {};
    as.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    as.gbutton.timestamp = e.gaxis.timestamp;
    as.gbutton.which = e.gaxis.which;
    as.gbutton.button = static_cast<Uint8>(side ? kRightTrigger : kLeftTrigger);
    as.gbutton.down = true;
    return true;
}

// ---- the page for one player's buttons: cells 0 to 7 are A main, A second, B main, B second of the keyboard, then of the gamepad
int& Game::cell(int n) { return (n < 4 ? keyOf_ : padOf_)[buttonsOf_][n / 2 % 2][n % 2]; }

void Game::askButton(int n) {
    notice_.clear();
    if (n >= 4 && pads_.empty()) { notice_ = "CONNECT A GAMEPAD FIRST."; return; }
    asking_ = n;
}

void Game::clearButton() {   // DELETE: only the second one, so that every shot keeps a button
    const int n = choice_[Buttons];
    if (n >= 8) return;
    if (n % 2 == 0) { notice_ = "THE FIRST ONE CANNOT BE EMPTY. PRESS ENTER TO CHANGE IT."; return; }
    cell(n) = n < 4 ? 0 : -1;
    save();
}

// While the page waits for a key or button.
void Game::takeButton(const SDL_Event& e) {
    const bool key = e.type == SDL_EVENT_KEY_DOWN, pad = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    if ((!key && !pad) || (key && e.key.repeat)) return;
    const int s = key ? static_cast<int>(e.key.scancode) : e.gbutton.button, none = asking_ < 4 ? 0 : -1;
    if (key ? s == SDL_SCANCODE_ESCAPE : s == SDL_GAMEPAD_BUTTON_START || s == SDL_GAMEPAD_BUTTON_BACK) { asking_ = -1; notice_.clear(); return; }
    if (key != (asking_ < 4)) { notice_ = key ? "PRESS A BUTTON ON THE GAMEPAD. ESC: CANCEL" : "PRESS A KEY ON THE KEYBOARD. START: CANCEL"; return; }
    if (key && (s == SDL_SCANCODE_F1 || s == SDL_SCANCODE_F2 || s == SDL_SCANCODE_F3 || s == SDL_SCANCODE_F11 || s == SDL_SCANCODE_LGUI || s == SDL_SCANCODE_RGUI)) { notice_ = "THE GAME OR WINDOWS NEEDS THAT KEY. PRESS ANOTHER."; return; }
    if (pad && s == SDL_GAMEPAD_BUTTON_GUIDE) return;
    int& mine = cell(asking_);
    // Whatever had it before gets the old one instead: nothing does two things, and no shot loses its only button.
    int* before = nullptr;
    for (int who = 0; who < 2; ++who)
        for (int b = 0; b < 2; ++b)
            for (int slot = 0; slot < 2; ++slot)
                if (key || who == buttonsOf_)   // each gamepad has its own set, the keyboard is shared
                    if (int& x = (key ? keyOf_ : padOf_)[who][b][slot]; x == s && &x != &mine) before = &x;
    notice_.clear();
    if (before && mine == none && (before - &(key ? keyOf_ : padOf_)[0][0][0]) % 2 == 0) {
        notice_ = "THAT ONE IS IN USE, AND WOULD LEAVE A SHOT WITHOUT A BUTTON.";
    } else {
        if (before) { *before = mine; notice_ = "SWAPPED: IT WAS IN USE FOR SOMETHING ELSE."; }
        mine = s;
        save();
    }
    asking_ = -1;
}

void Game::buttonsMenu(const std::vector<Item>& items, int chosen) {
    const SDL_Color bar{255, 224, 70, 235}, dark{10, 24, 48, 255};
    label(0, -160, 1.2f, text("Player %d, %s", buttonsOf_ + 1, buttonsOf_ ? "Forthington" : "Baxter"), kWhite);
    for (int part = 0; part < 2; ++part) {
        const float y = -118.0f + 112 * part;
        const SDL_GamepadType type = padType(buttonsOf_);
        label(-305, y, 1.5f, part ? "GAMEPAD" : "KEYBOARD", kYellow, -1);
        label(50, y, 1.1f, "FIRST", kGrey);
        label(220, y, 1.1f, "SECOND", kGrey);
        for (int b = 0; b < 2; ++b) {
            const float row = y + 28 + 28 * b;
            label(-305, row, 1.4f, b ? "B: SLOW SHOT" : "A: FAST SHOT", kWhite, -1);
            for (int slot = 0; slot < 2; ++slot) {
                const int n = part * 4 + b * 2 + slot, value = cell(n);
                const bool on = n == chosen;
                const float x = slot ? 220.0f : 50.0f;
                box(x, row - 12, 160, 24, on ? bar : SDL_Color{10, 24, 48, 200});
                fitted(x, row, 1.4f, 150, asking_ == n ? "PRESS IT..." : part ? buttonName(value, type) : keyName(value), on ? dark : kYellow, 0, !on);
            }
        }
    }
    for (int i = 8; i < static_cast<int>(items.size()); ++i) {
        const bool on = i == chosen;
        const float y = 100.0f + 24 * (i - 8);
        if (on) box(0, y - 12, 320, 23, bar);
        label(0, y, 1.5f, items[i].label, on ? dark : kWhite, 0, !on);
    }
    fitted(0, 172, 1.1f, 810, notice_.empty() ? items[chosen].help : notice_, notice_.empty() ? kWhite : kGreen);
    label(0, 206, 1.1f, asking_ >= 0 ? (asking_ < 4 ? "PRESS THE KEY     ESC: cancel" : "PRESS THE BUTTON     START or ESC: cancel") : "ENTER: change     DELETE: clear the second     ESC: back", kGrey);
}
