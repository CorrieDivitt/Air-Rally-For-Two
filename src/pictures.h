// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

// DATA holds scene.json, chart.json and sprites; OUT gets title, sky, baxter, forthington and shuttle as PNG. Throws if it cannot.
int drawPictures(const std::string& data, const std::string& out);
