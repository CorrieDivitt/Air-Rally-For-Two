// SPDX-License-Identifier: GPL-3.0-or-later
// Numbers by which the settings file names a gamepad or a microphone, and the list of them for the launcher.
#pragma once
#include <SDL3/SDL.h>

int gamepadId(SDL_Gamepad* g);           // two of the same kind without a serial number have the same
int microphoneId(SDL_AudioDeviceID d);   // never 0, which stands for the one chosen in Windows
SDL_AudioDeviceID findMicrophone(int id);   // Windows' choice if it is not there

// Prints what is connected and every button pressed, until nobody reads it any more. Opens no microphone and shows no window.
int listDevices();
