// SPDX-License-Identifier: GPL-3.0-or-later
// Calibration: the player presses along with a metronome, then with dots like those of co-op easy. Two offsets come of it.
#include "app.h"

void Game::startCalibration(int part, bool both) {
    notice_.clear();
    sound_.stop();   // no music: it has a beat of its own
    cal_ = {};
    cal_.both = both;
    cal_.ms[0] = offsetMs_;
    cal_.ms[1] = pictureMs_;
    calibrationStep(Calibration::Ask, part);
}

void Game::calibrationStep(Calibration::Step step, int part) {
    cal_.step = step;
    cal_.part = part;
    cal_.since = SDL_GetTicksNS();
    if (step != Calibration::Tap) return;
    cal_.taps = {};
    cal_.taps.secondsPerTick = song_.secondsPerTick;
    cal_.tapped = -1e9;
    sound_.setSpeed(1);
    sound_.start(-2 * Taps::kEvery);   // the song's clock, with its music turned off before it begins
    sound_.musicLevel(0);
    if (part) return;                  // the picture alone
    for (int k = 0; k < Taps::kBeats; ++k) sound_.play({k % 4 ? Sound::kTickLow : Sound::kTickHigh, Taps::beat(k), 1});
    for (int k = 0; k < Taps::kCountIn; ++k) sound_.play({song_.rules[2].count[k], Taps::beat(k) - 24, 1});   // each is spoken half a beat into its sound
}

void Game::endCalibration(bool keep) {
    if (keep) {
        offsetMs_ = cal_.ms[0];
        pictureMs_ = cal_.ms[1];
        save();
        notice_ = text("KEPT: SOUND %d ms, PICTURE %d ms.", offsetMs_, pictureMs_);
    } else {
        notice_ = "CANCELLED. NOTHING WAS CHANGED.";
    }
    cal_.step = Calibration::Off;
    sound_.playMenu();
}

// Every key and button while the tests are on the screen.
void Game::calibrationKey(const SDL_Event& e) {
    const bool key = e.type == SDL_EVENT_KEY_DOWN, pad = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    if ((!key && !pad) || (key && e.key.repeat)) return;
    const SDL_Scancode s = key ? e.key.scancode : SDL_SCANCODE_UNKNOWN;
    const int b = pad ? e.gbutton.button : -1;
    if (s == SDL_SCANCODE_F11) return fullscreen();
    const bool start = b == SDL_GAMEPAD_BUTTON_START;
    if (s == SDL_SCANCODE_ESCAPE || b == SDL_GAMEPAD_BUTTON_BACK || (start && cal_.step == Calibration::Tap)) return endCalibration(false);
    if (cal_.step == Calibration::Tap) {
        const bool hit = s == SDL_SCANCODE_Z || s == SDL_SCANCODE_X || s == SDL_SCANCODE_SPACE || s == SDL_SCANCODE_COMMA || s == SDL_SCANCODE_PERIOD ||
                         s == SDL_SCANCODE_KP_1 || s == SDL_SCANCODE_KP_2 || s == SDL_SCANCODE_RETURN || s == SDL_SCANCODE_KP_ENTER ||
                         b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_WEST;
        if (!hit) return;
        cal_.tapped = sound_.tickAt(key ? e.key.timestamp : e.gbutton.timestamp);
        cal_.taps.press(cal_.tapped);
        return;
    }
    if (b == SDL_GAMEPAD_BUTTON_EAST) return endCalibration(false);
    if (SDL_GetTicksNS() - cal_.since < 700000000ull && !cal_.first()) return;   // still tapping
    if (s != SDL_SCANCODE_RETURN && s != SDL_SCANCODE_KP_ENTER && s != SDL_SCANCODE_SPACE && b != SDL_GAMEPAD_BUTTON_SOUTH && !start) return;
    if (cal_.step == Calibration::Done) endCalibration(true);
    else calibrationStep(Calibration::Tap, cal_.part);
}

void Game::runCalibration(Uint64 now) {
    if (cal_.step != Calibration::Tap || sound_.tickAt(now) < cal_.taps.end()) return;
    sound_.stop();
    int ms = 0;
    cal_.result = cal_.taps.result(ms);
    if (cal_.result != Taps::Fine) return calibrationStep(Calibration::Failed, cal_.part);
    if (cal_.part) {   // a screen is never early: that is the player's habit, and must not move the picture
        cal_.ahead = std::max(0, -ms);
        ms = std::max(0, ms);
    }
    cal_.ms[cal_.part] = ms;
    cal_.measured[cal_.part] = true;
    if (cal_.both && !cal_.part) calibrationStep(Calibration::Ask, 1);
    else calibrationStep(Calibration::Done, cal_.part);
}

void Game::calibrationScreen() {
    box(0, -228, 832, 456, {10, 24, 48, 245});
    const int part = cal_.part;
    const char* title = part ? "PICTURE TEST" : "SOUND TEST";
    label(0, -192, 4, cal_.step == Calibration::Done ? "CALIBRATION" : title, kYellow);
    if (cal_.both && cal_.step != Calibration::Done) label(0, -155, 1.3f, text("TEST %d OF 2", part + 1), kGrey);
    const char* keys = "ENTER or A: start     ESC: cancel";
    switch (cal_.step) {
    case Calibration::Ask:
        if (cal_.measured[0]) label(0, -118, 1.6f, text("SOUND OFFSET: %d ms. NOW THE PICTURE.", cal_.ms[0]), kGreen);
        label(0, -70, 1.7f, part ? "Four numbered dots count you in, without any sound." : "Four clicks count you in: 1, 2, 3, 4.", kWhite);
        label(0, -40, 1.7f, part ? "Then press when a yellow dot's line meets the ring's line." : "Then press on every click that follows.", kWhite);
        label(0, 10, 1.4f, part ? "Go by your eyes." : "Go by your ears.", kYellow);
        label(0, 50, 1.2f, "Press with the key or button you play with: A or B, as in a match.", kGrey);
        break;
    case Calibration::Tap: {
        const double tick = sound_.tickAt(SDL_GetTicksNS());
        const int k = static_cast<int>(std::floor(tick / Taps::kEvery));
        if (part) {
            const float x0 = -200, y0 = -30, size = 1.7f, perTick = 1.25f * size;
            panel(x0 - 60, y0 - 56, 640, 112, 170);
            cueRing(x0, y0, static_cast<float>(1 - std::fmod(tick + 100 * Taps::kEvery, Taps::kEvery) / Taps::kEvery), size);
            for (int i = Taps::kBeats; i-- > 0;) {
                const float x = x0 + static_cast<float>(Taps::beat(i) - tick) * perTick;
                if (x > x0 + 560 || x < x0 - 40) continue;
                cueDot(x, y0, i < Taps::kCountIn ? kWhite : kYellow, size);
                if (i < Taps::kCountIn) label(x, y0 - 44, 2, text("%d", i + 1), kWhite);
            }
        } else if (tick < 0) {
            label(0, -30, 2.6f, "LISTEN...", kWhite);
        } else if (k < Taps::kCountIn) {
            label(0, -30, 9, text("%d", k + 1), kYellow);
        }
        const bool go = tick > Taps::beat(Taps::kCountIn) - Taps::kEvery / 2;
        if (go) label(0, part ? 60.0f : -30.0f, part ? 2.0f : 2.6f, part ? "PRESS WHEN THE LINES MEET" : "PRESS ON EVERY CLICK", kGreen);
        else if (part) label(0, 60, 2, "GET READY", kWhite);
        for (int i = 0; i < Taps::kTaps; ++i) disc(-150.0f + 20 * i, 110, 6, 6, cal_.taps.has[i] ? kGreen : SDL_Color{90, 105, 130, 255});   // whether, never how well
        keys = "Any key you play with: press     ESC: cancel";
        break;
    }
    case Calibration::Failed: {
        static const char* why[] = {"", "TOO FEW PRESSES", "THE PRESSES WERE TOO UNEVEN", "THAT IS MORE THAN THE GAME CAN CORRECT"};
        label(0, -70, 2.2f, why[cal_.result], kRed);
        label(0, -20, 1.5f, cal_.result == Taps::TooFar ? text("It can correct from %d to %d ms.", Taps::kLeast, Taps::kMost)
                          : cal_.result == Taps::Uneven ? "Keep to the beat like a clock, from the first press after the count to the last."
                                                        : text("%d of %d beats were pressed. At least %d are needed.", cal_.taps.count(), Taps::kTaps, Taps::kEnough), kWhite);
        keys = "ENTER or A: try again     ESC: cancel";
        break;
    }
    case Calibration::Done:
        for (int i = 0; i < 2; ++i) {
            const int before = i ? pictureMs_ : offsetMs_;
            label(-250, -80.0f + 50 * i, 2, i ? "PICTURE OFFSET" : "SOUND OFFSET", kWhite, -1);
            label(250, -80.0f + 50 * i, 2, cal_.measured[i] ? text("%d ms", cal_.ms[i]) : text("%d ms (not tested)", before), cal_.measured[i] ? kGreen : kGrey, 1);
            if (cal_.measured[i]) label(250, -60.0f + 50 * i, 1.1f, text("before: %d ms", before), kGrey, 1);
        }
        if (cal_.ahead) label(0, 20, 1.2f, text("You press %d ms before the lines meet. A screen is never early, so this is 0.", cal_.ahead), kWhite);
        label(0, 50, 1.3f, "You can change both by 5 ms at a time on the page before this.", kGrey);
        keys = "ENTER or A: keep     ESC: throw away";
        break;
    default: break;
    }
    label(0, 175, 1.5f, keys, kWhite);
}

// Tests: the whole calibration with a pretend player who presses this late, through the real key handling.
void Game::calibrationTest() {
    static double soundLate = 0, pictureLate = 0;
    static int next = -1, pictures = 0;
    if (next < 0) {
        std::sscanf(options_.calibrate.c_str(), "%lf,%lf", &soundLate, &pictureLate);
        openPage(Calibrate);
        startCalibration(0, true);
        next = 0;
    }
    const Uint64 now = SDL_GetTicksNS();
    const auto press = [&](SDL_Scancode s, Uint64 when) {
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.scancode = s;
        e.key.timestamp = when;
        handle(e);
    };
    if (cal_.step == Calibration::Tap) {
        const double tick = sound_.tickAt(now), at = Taps::beat(next) + (cal_.part ? pictureLate : soundLate) / 1000 / song_.secondsPerTick;
        if (next < Taps::kBeats && tick >= at) { press(SDL_SCANCODE_Z, now - static_cast<Uint64>((tick - at) * song_.secondsPerTick * 1e9)); ++next; }   // also on the count-in, which must not count
        if (next == (cal_.part ? 8 : 3) && pictures == cal_.part * 2 + 1) { drawAndSnap(cal_.part ? "/cal_picture.png" : "/cal_sound.png"); ++pictures; }
    } else if (cal_.step == Calibration::Off) {
        std::printf("calibration: sound %d ms, picture %d ms\n", offsetMs_, pictureMs_);
        std::fflush(stdout);
        drawAndSnap("/cal_page.png");
        quit_ = true;
    } else if (now - cal_.since > 800000000ull) {
        if (cal_.step == Calibration::Failed) { std::printf("calibration failed: %d, part %d, %d presses:", cal_.result, cal_.part, cal_.taps.count()); for (double x : cal_.taps.late) std::printf(" %.0f", x * 1000); std::printf("\n"); quit_ = true; return; }
        drawAndSnap(cal_.step == Calibration::Done ? "/cal_done.png" : cal_.part ? "/cal_ask2.png" : "/cal_ask1.png");
        if (cal_.step == Calibration::Ask) ++pictures;
        next = 0;
        press(SDL_SCANCODE_RETURN, now);
    }
}
