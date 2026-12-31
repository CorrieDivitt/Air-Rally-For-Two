// SPDX-License-Identifier: GPL-3.0-or-later
// Calibration: from the presses along a steady beat to how late somebody hears (or sees) the game. No sound, no picture.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

struct Taps {
    static constexpr int kCountIn = 4, kTaps = 16, kBeats = kCountIn + kTaps;
    static constexpr double kEvery = 96;          // ticks: every second beat of the song, 0.66 seconds
    static constexpr int kLeast = -100, kMost = 300, kStep = 5;   // milliseconds, of an offset
    static constexpr double kEarly = 0.18;        // seconds: earlier than this before a beat, a press belongs to the beat before
    static constexpr int kEnough = 10;            // presses that must agree
    enum Result { Fine, TooFew, Uneven, TooFar };

    double secondsPerTick = 1;
    double late[kTaps] = {};                      // seconds after the beat
    bool has[kTaps] = {};

    static double beat(int k) { return k * kEvery; }
    double end() const { return beat(kBeats) - kEarly / secondsPerTick; }   // from here on nothing counts any more
    int count() const { return static_cast<int>(std::count(has, has + kTaps, true)); }

    void press(double tick) {                     // the first press for each beat counts
        const int k = static_cast<int>(std::floor((tick + kEarly / secondsPerTick) / kEvery)) - kCountIn;
        if (k < 0 || k >= kTaps || has[k]) return;
        has[k] = true;
        late[k] = (tick - beat(k + kCountIn)) * secondsPerTick;
    }

    // The mean without the presses that went wrong, in steps of 5 ms.
    Result result(int& ms) const {
        std::vector<double> v;
        for (int k = 0; k < kTaps; ++k) if (has[k]) v.push_back(late[k]);
        if (static_cast<int>(v.size()) < kEnough) return TooFew;
        std::sort(v.begin(), v.end());
        const double middle = (v[(v.size() - 1) / 2] + v[v.size() / 2]) / 2;
        std::erase_if(v, [&](double x) { return std::abs(x - middle) > 0.1; });
        if (static_cast<int>(v.size()) < kEnough) return Uneven;
        double sum = 0, square = 0;
        for (double x : v) sum += x;
        const double mean = sum / v.size();
        for (double x : v) square += (x - mean) * (x - mean);
        if (std::sqrt(square / v.size()) > 0.05) return Uneven;
        ms = static_cast<int>(std::lround(mean * 1000 / kStep)) * kStep;
        return ms < kLeast || ms > kMost ? TooFar : Fine;
    }
};
