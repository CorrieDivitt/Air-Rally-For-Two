// SPDX-License-Identifier: GPL-3.0-or-later
#include "devices.h"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "app.h"

namespace {
struct Hash {
    uint32_t h = 2166136261u;
    void add(uint8_t c) { h = (h ^ c) * 16777619u; }
    void add(const char* s) { for (; s && *s; ++s) add(static_cast<uint8_t>(*s)); }
    int value() const { return static_cast<int>(h & 0x7fffffff); }
};

std::string plain(const char* s, const char* otherwise) {   // one field of a line
    std::string out = s && *s ? s : otherwise;
    for (char& c : out) if (static_cast<unsigned char>(c) < 32) c = ' ';
    return out;
}
}  // namespace

int gamepadId(SDL_Gamepad* g) {
    Hash h;
    h.add(SDL_GetGamepadSerial(g));
    const SDL_GUID guid = SDL_GetGamepadGUIDForID(SDL_GetGamepadID(g));
    for (uint8_t c : guid.data) h.add(c);
    return h.value();
}

int microphoneId(SDL_AudioDeviceID d) {
    Hash h;
    h.add(SDL_GetAudioDeviceName(d));
    return h.value() ? h.value() : 1;
}

SDL_AudioDeviceID findMicrophone(int id) {
    SDL_AudioDeviceID found = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    if (!id) return found;
    int n = 0;
    if (SDL_AudioDeviceID* all = SDL_GetAudioRecordingDevices(&n)) {
        for (int i = n - 1; i >= 0; --i) if (microphoneId(all[i]) == id) found = all[i];
        SDL_free(all);
    }
    return found;
}

int listDevices() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    // The same parts of SDL as in the game: they decide which driver a gamepad gets, and with it its number.
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) { std::printf("ERROR\t%s\n", SDL_GetError()); return 1; }
    std::vector<SDL_Gamepad*> pads;
    std::map<std::pair<SDL_JoystickID, int>, bool> pulled;
    const auto nth = [&](size_t i) { int n = 0; for (size_t k = 0; k < i; ++k) n += gamepadId(pads[k]) == gamepadId(pads[i]); return n; };
    const auto pressed = [&](SDL_JoystickID which, int b) {
        for (size_t i = 0; i < pads.size(); ++i) if (SDL_GetGamepadID(pads[i]) == which) std::printf("BUTTON\t%d\t%d\t%d\n", gamepadId(pads[i]), nth(i), b);
    };
    const auto list = [&] {
        std::printf("LIST\n");
        int n = 0;
        if (SDL_AudioDeviceID* all = SDL_GetAudioRecordingDevices(&n)) {
            for (int i = 0; i < n; ++i) std::printf("MIC\t%d\t%s\n", microphoneId(all[i]), plain(SDL_GetAudioDeviceName(all[i]), "Microphone").c_str());
            SDL_free(all);
        }
        for (size_t i = 0; i < pads.size(); ++i) {
            const SDL_GamepadType type = SDL_GetGamepadType(pads[i]);
            std::printf("PAD\t%d\t%d\t%s\t", gamepadId(pads[i]), nth(i), plain(SDL_GetGamepadName(pads[i]), "Gamepad").c_str());
            for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b) std::printf("%d=%s;", b, Game::buttonName(b, type).c_str());
            for (int b : {Game::kLeftTrigger, Game::kRightTrigger}) std::printf("%d=%s;", b, Game::buttonName(b, type).c_str());
            std::printf("\n");
        }
        std::printf("END\n");
    };
    bool changed = true;
    Uint64 sign = 0;
    for (;;) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 100)) do {
            switch (e.type) {
            case SDL_EVENT_GAMEPAD_ADDED:
                if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) pads.push_back(g);
                changed = true;
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                for (size_t i = 0; i < pads.size(); ++i)
                    if (SDL_GetGamepadID(pads[i]) == e.gdevice.which) { SDL_CloseGamepad(pads[i]); pads.erase(pads.begin() + i); break; }
                changed = true;
                break;
            case SDL_EVENT_AUDIO_DEVICE_ADDED:
            case SDL_EVENT_AUDIO_DEVICE_REMOVED: changed = true; break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN: pressed(e.gbutton.which, e.gbutton.button); break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
                    bool& down = pulled[{e.gaxis.which, e.gaxis.axis}];   // as Game::triggerButton
                    if (e.gaxis.value < 6000) down = false;
                    else if (!down && e.gaxis.value >= 12000) { down = true; pressed(e.gaxis.which, e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER ? Game::kRightTrigger : Game::kLeftTrigger); }
                }
                break;
            case SDL_EVENT_QUIT: SDL_Quit(); return 0;
            default: break;
            }
        } while (SDL_PollEvent(&e));
        if (changed) { list(); changed = false; }
        if (const Uint64 now = SDL_GetTicks(); now >= sign) { std::printf("HERE\n"); sign = now + 1000; }   // fails once the launcher is gone
        if (std::fflush(stdout) || std::ferror(stdout)) break;
    }
    SDL_Quit();
    return 0;
}
