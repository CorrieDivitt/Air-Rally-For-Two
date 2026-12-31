// SPDX-License-Identifier: GPL-3.0-or-later
// A made-up song for the tests.
#pragma once
#include "../src/game.h"

static Song madeUp() {
    Song s;
    s.secondsPerTick = 0.005;
    s.musicStart = -96;
    for (int i = 0; i < 6; ++i) {
        Rule r;
        r.playerSound[0] = 10; r.playerSound[1] = 11; r.cpuSound[0] = 20; r.cpuSound[1] = 21;
        r.voice = 30; r.change = 31;
        for (int k = 0; k < 4; ++k) r.count[k] = 40 + k;
        r.window[0] = -10; r.window[1] = -8; r.window[2] = 6; r.window[3] = 9;
        s.rules.push_back(r);
    }
    s.distances = {{-500, 2}};
    double t = 480;
    for (int i = 0; i < 40; ++i) {
        Exchange e;
        e.shot = i % 4 == 2 ? Shot::Slow : Shot::Fast;
        e.hit = t;
        e.answer = t + (e.shot == Shot::Slow ? 96 : 48);
        if (e.shot == Shot::Slow) { e.hasCall = true; e.call = {t - 120, 31}; }
        t = e.answer + (e.answer - e.hit);
        s.exchanges.push_back(e);
    }
    s.exchanges.back().catches = true;
    s.endTick = t;
    return s;
}
