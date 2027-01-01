# Air Rally for two

Play Air Rally with a friend on the couch, over LAN or online, or alone against the computer if you have no friends! The program is our own code and contains nothing from any game. The pictures,
music, sounds and song timing are read from **your own** disc of Rhythm Heaven Fever (USA), on your own PC, into the
folder `build/`. Nothing from the disc is part of this repository, and nothing in `build/` may be shared.

This is an unofficial hobby project. It is not made, endorsed or supported by Nintendo.

## Download and play

Needs a Windows 10 or 11 PC (64 bit) and **your own disc image of Rhythm Heaven Fever, USA version** (ISO, RVZ or WBFS). The game does
not come with one, and please do not ask for one here.

1. Download the `Air-Rally` zip file from the [newest release](https://github.com/CorrieDivitt/Air-Rally-2P/releases/latest) and choose "Extract All".
2. Start `Start Air Rally` in the folder. The program has no paid signature, so Windows may warn that it does not know it.
3. Drop your disc image onto the window and press Install. That is needed once and takes about a minute. Then press Play.

To play together, both players need the same version. Something wrong? Help, "Report a bug" in the launcher.

**Experimental in this version:** Online Play, and the modes Two Shuttles and Copycat. They work in our tests, but expect rough edges, and
they may still change.

## Build it yourself

Needs Windows, Python 3.8 or newer, and Visual Studio with C++ and CMake.

```powershell
python tools\import_disc.py "D:\path\to\your disc image.iso"
powershell -ExecutionPolicy Bypass -File tools\build_game.ps1
powershell -ExecutionPolicy Bypass -File tools\play.ps1
```

The disc reader (nodtool) is downloaded and checked on first use, or pass `--nodtool` with one you have. The build
downloads SDL 3.4.10, or pass `-SdlSource` with a folder that holds its sources.

## Pack a release

```powershell
python packaging\pack.py --nodtool "path\to\nodtool-windows-x86_64.exe"     # Pillow draws the icon
```

This makes `build\release\Air Rally.zip` (about 100 MB) from the built game: unzip, start `Start Air Rally.cmd`, choose the disc image. Python, nodtool and ffmpeg are
inside, and nothing from a disc is: every file that goes in is named in the script. Every player needs their own disc image. Pass on only
the zip, never a folder that has been played from, because that one holds `import`. This version (`src/setup.*`, `FOR_FRIENDS`) has no
test options in its menus and plays with the normal one.

## Menus

- **Single Player** and **Couch Play** list the modes. Choosing one opens its own page, with START and only the options that do
  something in that mode.
- **Single Player:** with or against the computer, as Baxter (left) or Forthington (right). In co-op the computer never misses. CPU SKILL,
  for the other modes: Easy misses 20 to 25% of its shots, Medium 8 to 12%, Hard 4 to 7%, Master one shot in the song (in a
  challenge, one each lap), and Never Misses hits everything.
- **Couch Play:** two people at this PC. "Controls" in Settings gives each player the keyboard or one of the connected gamepads; "Auto" shares them out.
- **LAN Play:** one PC hosts, the other joins, and both are in the same lobby as in Online Play. Each needs its own import of the
  same disc edition. Nothing to type in; `--net-peer <address>` helps if the two do not find each other. UDP port 47810.
- **Online Play (experimental):** straight from PC to PC, without a server of ours. The host gets a code of 12 letters and digits, the friend types it in.
  While hosting, the game asks the home router (UPnP) to let the other player in through UDP port 47810, and closes it again afterwards.
  If the router does not do that, the friend gets a code to send back, and with both codes the two routers let each other in. That fails
  only if one router is "strict" and the other has no open port: then let the other one host, or forward UDP port 47810 by hand.
  A code contains the PC's internet address in disguise, not secret: give it only to people you know. To learn that address the game
  asks a public STUN server (Cloudflare's or Google's).
  `network-log.txt` next to the program says when and why connections ended, without addresses.
  Once connected, both are in a lobby: the host chooses the mode and the options, and the match starts when both are ready. ESC in a match
  goes back to the lobby. The lobby has a text chat (T). A host keeps the same code as long as their internet address stays the same, and
  the join screen offers the code used last (`last-code.txt` next to the program).
  Voice chat is off until a player turns on MY MIC (hold V, or an open microphone that sends while somebody speaks) or VOICE IN MATCHES,
  which both need. F2 mutes the own microphone, F3 the friend. The microphone is closed whenever voice is off.
  What the two PCs send each other is encrypted (ECDH P-256 and AES-256-GCM, both from Windows), so nobody on the way can read along. It
  does not prove who the other player is: anyone who has the code can join. Messages are not saved.
- **Test tools** (in Settings, never in the version for other players): SIMULATED PLAYER starts a second, unseen copy of the game on this
  PC, so that HOST and JOIN in LAN and Online lead to a lobby and a match alone; PRETEND DELAY holds up everything between the PCs on a
  LAN; COMPUTER PLAYS THIS SIDE is for testing alone with two PCs.
- **Your own voices** (in Settings): for Baxter and for Forthington, record a shout for the fast shots, your own "bum bum bum" for the slow shots (both in
  Competitive, Challenge and Copycat) and a scream for the misses, which is added to the miss sound. RECORD counts you in; for the slow
  shot it first plays the beat, so speak the three syllables with the dots. About 0.7, 1.2 and 2 seconds at most; silence at the
  start is cut off and the loudness evened out. The microphone is open only while you record (or for voice chat). The clips are
  kept in `voices` beside the game. A missing clip means the original sound; USE MY VOICES off brings back all of them. They
  play for both planes, whoever flies them, also the computer. Over LAN and online each player's shots have that player's recordings
  for the plane, and all of them are sent,
  encrypted, to the other PC while you wait for the match, stay in its memory only and are gone with the connection. With HEAR THE
  OTHER PLAYER'S VOICES off (in the lobby: FRIEND'S SOUND BITES) you hear your own recordings on their shots instead; F3 (Back on a
  gamepad) brings back the original sounds for theirs. `fast.wav`, `slow.wav` and `miss.wav` are Baxter's, also from older versions;
  Forthington's begin with `forthington_`. Both PCs need this version.
- **Settings** open from any menu and from a lobby with F1 or the right shoulder button (RB). A lobby stays connected behind them,
  and no match begins until you say READY again. They hold calibration, your own voices, full screen, the controls and
  "hide delay" (LAN and online: plays your rival's racket on the beat before the news of their shot is in; their voice always waits).
- **Controls:** which device each player has, and up to two keys and two gamepad buttons (triggers too) for each shot. A key or button that is
  already in use is swapped. A chosen gamepad is recognised again after it was unplugged; until then that player has what "Auto" gives.

## Modes

- **Co-op Training:** A or B hits any shot; the song decides whether it is fast or slow. Both players' next shots are shown.
- **Co-op Easy:** only Forthington's next shots are shown; in Single Player, your own. Yellow is fast, blue is slow.
- **Co-op Memory:** nothing is shown.
- **Competitive:** A hits fast, B hits slow. Answer on the beat. A fast shot gives your rival 1 beat, a slow one 2. The song
  always plays to the end; whoever missed less wins. Too early or too late counts as a miss. Whoever misses serves next.
- **Challenge:** competitive, but the song goes round and round. Whoever reaches the number of misses set (1 to 15) is out.
  A counter shows the current rally (hits in a row by both players) and all hits together; the result shows the best rally.
- **Copycat (experimental):** take turns flying both planes. In your turn you play the whole rally so far from memory, each plane's shots in order, and
  then add one of your own. The shuttle is caught, there is a pause of about 16 beats that ends with "1 2 3 4", and your rival plays the same rally from the same plane and adds
  one. Presses of whoever has not got the turn do nothing. A frame around the screen shows whose turn it is: green for you, grey for
  the other one; in Couch Play red for player 1, blue for player 2. Each shot is named as it is played (FAST or SLOW); the list as a
  whole is never shown. A wrong button on a repeat counts as a miss there and then (the game says which was right), like a shuttle missed.
  The first shot of a turn is always on a bar line, so the count starts on one too. After a pause of about 8 beats the same player tries the same list again from its start; the list is never lost. Whoever reaches the number of
  misses set under ENDS AFTER is out (3 in a new copy). The song goes round and round at its normal speed.
  Against the computer, it adds shots at random and first forgets by level: Easy at a list of about 4 to 6, Medium 7 to 10, Hard 11 to 15,
  Master 18 to 24, Never Misses never. It gets the next try right, and forgets again when the list has grown a little. It does not miss timing in this mode. There is no sabotage here.

### Two Shuttles (experimental)

Over a network it goes at normal speed: each PC judges its own player, the host alone decides the serves and when the second shuttle joins.

A red and a blue shuttle, with Competitive's shots and timing windows.
Red starts alone; after 8 good hits in a row blue joins so that the two cross. A press answers the shuttle that is due. When both are
due on one beat (DOUBLE!) one press returns both, one fast and one slow: A makes red the fast one, B blue. A miss removes that shuttle;
it comes back after 8 more good hits, and if none is left the player who missed serves. Fewest misses in one song wins. The speed is one
of its own, 50% (the start) to 100%. There is no sabotage, punishing, copycat or own voices here. With the mode not chosen, nothing changes.
The import makes the music for the slower speeds; one from before that has it lower in pitch. Rules: `src/twin.*`, tests: `test_twin.exe build\import`.

Options for every mode (over LAN the host's count, but each PC has its own metronome):

- **Metronome:** a tick on every beat, higher on the first of the bar. It is our own sound.
- **Punishing mode:** one press for each shuttle. Press too early while it is coming to you, and you miss it. Presses while
  nothing is coming to you are free. Over LAN or online a press can come before the news that your rival has hit; when the news
  arrives, it is judged by the two times, as on one PC, and both PCs show the same.
- **Sabotage** (Competitive and Challenge between two PCs, off by default): five Perfect hits fill your meter (the dots under your misses). A good hit
  leaves it, a miss empties it, serves do not count. A full meter sends trouble to your rival: it starts 4 beats later, with a warning,
  and lasts 16 beats; a second one waits its turn. CLOUDS hides much of the view, NIGHT makes it very dark, SILENCE takes the music
  away (rackets, counts and calls remain) and UPSIDE DOWN flips the picture.
  Timing and judging are never touched. A sabotaged computer misses about twice as often,
  and its own meter needs 4 to 16 hits, depending on the level, because all of its hits are Perfect.
- **Speed:** BPM INCREASES starts at half speed and gets 10% faster every 16 beats. The time to hit is never shorter than the
  original's. The importer stretches the music and the spoken numbers with ffmpeg if there is one with Rubber Band;
  otherwise the pitch of the music changes too and the numbers stay as they are.
- **Course:** Normal is the original scenery. Easy keeps the cloud banks and the snow of the later song out of the way.

| | Keys, left set | Keys, right set | Gamepad |
| --- | --- | --- | --- |
| A | Z or Space | , or number pad 1 | bottom or left button |
| B | X | . or number pad 2 | right or top button |

With one person at a PC, every control is theirs. Esc, or Start on a gamepad, returns to the menu; F11 is full screen.

## Scoring (co-op)

Each note is worth 100 (middle half of the good window), 95 (rest of it), 80 (just outside: the shuttle pops away) or 0.
The shared percentage is the average over all 240 notes. If player 2 misses, player 1 has
nothing to return: that note counts 0 for the pair but not in player 1's own percentage. The windows are the disc's own.

## A trial copy beside the game

`tools\play_trial.ps1` starts `build\trial\air-rally.exe`, which has its own settings and network log; `-Copy next` or `-Copy voices` starts
the one in that folder instead (any folder of `build` with a copy of the game). To build one without
replacing `build\game` (after `tools\build_game.ps1` has been run once):

```powershell
cmake --build build\cmake --config Release --target air-rally
New-Item -ItemType Directory -Force build\trial | Out-Null
Copy-Item build\cmake\Release\air-rally.exe build\trial -Force
powershell -ExecutionPolicy Bypass -File tools\play_trial.ps1
```

## Sound and picture delay

The music is the clock. If you hear or see things late (a TV, Bluetooth headphones), use CALIBRATION in the settings. AUTO CALIBRATION has
two tests: press on the clicks of a metronome after a count of four, then press when the line of each dot meets the line of a ring, without sound. Each uses
16 presses, leaves out the ones that went wrong, and asks again if they were too uneven. The sound offset moves the moment a press
counts; the difference between the two moves the picture against the music. Pressing ahead of the picture is a habit and not a delay, so it gives 0. Both can also be changed by hand, 5 ms at a time, from -100 to 300.
It moves the moment a press is judged; it never makes the windows wider.

## The launcher

`launcher\` is a window made with Windows PowerShell and WPF, which every Windows 10 and 11 has: Install, Play, Settings, Controls, Help.
As soon as a disc image is chosen, `packaging\look.py` checks it, unpacks it and lets the game draw its pictures (`--pictures`, from
`src\pictures.cpp`) into `data\art`; until then the launcher shows its own drawings. Install then runs `packaging\setup.py`.
`launcher.ps1 -Snapshot out.png -Tab install -State found` draws a page into a file without showing the window. No game art is in it.
Its Controls page and list of microphones ask the game what is connected (`--devices`, `src\devices.cpp`), so both use the same names and numbers.

## Tests

```powershell
python -m unittest discover -s tests
build\cmake\Release\test_game.exe build\import
python tests\online_test.py
python tests\voice_test.py
python tests\scene_test.py
python tests\controls_test.py
python tests\twin_test.py
powershell -NoProfile -STA -ExecutionPolicy Bypass -File launcher\selftest.ps1 -Release "build\release\Air Rally" -Disc "D:\path\to\your disc image.iso"
```

`online_test.py` and `voice_test.py` play in real time with fixed limits, so on a busy PC they can fail without a fault. `AIR_RALLY_EXE` names another build to test.

`python tools\sound_test.py` writes a listening test of the sounds to `build\soundtest`. Formats and known guesses:
[docs/import-format.md](docs/import-format.md). Licence: GPL-3.0-or-later.

## See-Saw (a second stage, its own program)

```powershell
python tools\import_seesaw.py "D:\path\to\your disc image.iso"
cmake -S . -B build\cmake_seesaw -A x64
cmake --build build\cmake_seesaw --config Release --target see-saw
New-Item -ItemType Directory -Force build\seesaw | Out-Null
Copy-Item build\cmake_seesaw\Release\see-saw.exe build\seesaw -Force
powershell -ExecutionPolicy Bypass -File tools\play_seesaw.ps1
```

(`-DSDL_SOURCE=<folder>` on the first `cmake` line uses SDL sources you have.) The import goes to `build\import_seesaw`;
Air Rally's `build\import` is not touched.

Two characters on a seesaw. When one lands, the other is thrown. Press on the beat of your own landing.
Press once: a press that counts for nothing leaves very small windows for the next beat, as in the original.

- **Co-op Easy / Memory:** the original's two landing lists, 60 each; one shared percentage. Easy shows your next
  landings in a lane: O means you will land on the outer end (your next flight takes 2 beats), I on the inner (1 beat).
- **Competitive (our own rule):** where you land sets your partner's flight. A = land inner, they fly 1 beat;
  B = land outer, 2 beats. Left / right (arrows, d-pad, stick) do the same: towards your own end is outer.
  Too early or too late counts as a miss; after a miss the other one flies 2 beats. Fewest misses wins.
  A press on the wrong beat of a long flight keeps the windows tiny until that landing, so pressing on every beat does not help.
- Against the computer (five levels), two on one PC, or LAN (UDP port 47812; both need the same import).

| | Keys, left player | Keys, right player | Gamepad |
| --- | --- | --- | --- |
| A | Z or Space | , or number pad 1 | bottom button |
| B | X | . or number pad 2 | right or left button |

Alone at a PC, every control is yours. Esc / Start: pause. F11: full screen. Settings are in `settings.txt` and the log
in `network-log.txt`, both beside the program.

Not simulated in the sounds: the wobble (mod_*) of the two miss sounds.
Tests: `build\cmake_seesaw\Release\test_seesaw.exe build\import_seesaw` (target `test_seesaw`).
