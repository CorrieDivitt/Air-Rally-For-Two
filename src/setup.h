// SPDX-License-Identifier: GPL-3.0-or-later
// First start of the version for other players: asks for the player's own disc and runs the importer next to the game.
#pragma once
#include <SDL3/SDL.h>
#include <string>

// FOLDER is where the game is, with a slash at the end. DISC may name an image already (tests). False: the player gave up.
bool runSetup(SDL_Window* window, SDL_Renderer* renderer, const std::string& folder, const std::string& disc);
