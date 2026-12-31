# Air Rally for two (working title)

A two-player rhythm rally for one PC. The program is our own code and contains nothing from any game. The pictures,
music, sounds and song timing are read from **your own** disc of Rhythm Heaven Fever (USA), on your own PC, into the
folder `build/`. Nothing from the disc is part of this repository, and nothing in `build/` may be shared.

## Set up and play

Needs Windows, Python 3.8 or newer, and Visual Studio with C++ and CMake.

```powershell
python tools\import_disc.py "D:\path\to\your disc image.iso"
powershell -ExecutionPolicy Bypass -File tools\build_game.ps1
powershell -ExecutionPolicy Bypass -File tools\play.ps1
```

The disc reader (nodtool) is downloaded and checked on first use, or pass `--nodtool` with one you have. The build
downloads SDL 3.4.10, or pass `-SdlSource` with a folder that holds its sources.

## Give it to a friend

```powershell
python packaging\pack.py --nodtool "path\to\nodtool-windows-x86_64.exe"
```

This makes `build\friends\Air Rally.zip` (about 100 MB) from the built game: unzip, start, choose the disc image. Python, nodtool and ffmpeg are
inside, and nothing from a disc is: every file that goes in is named in the script. The friend needs their own disc image. Pass on only
the zip, never a folder that has been played from, because that one holds `import`. This version (`src/setup.*`, `FOR_FRIENDS`) has no
test options in its menus and plays with the normal one.

## Menus

- **Single Player:** all modes with the computer, as Baxter (left) or Forthington (right). CPU skill: Easy misses
  20 to 25% of its shots, Medium 8 to 12%, Hard 4 to 7%, Master one shot in the song (in a challenge, one each lap),
  and Never Misses hits everything. It applies to every mode.
- **Couch Play:** two people at this PC. Each player can be given a set of keys or a gamepad; "Auto" shares them out.
- **LAN Play:** one PC hosts and chooses the mode, the options and its character; the other joins. Each needs its own import of the
  same disc edition. Nothing to type in; `--net-peer <address>` helps if the two do not find each other. UDP port 47810.
- **Online Play:** straight from PC to PC, without a server of ours. The host gets a code of 12 letters and digits, the friend types it in.
  While hosting, the game asks the home router (UPnP) to let the other player in through UDP port 47810, and closes it again afterwards.
  If the router does not do that, the friend gets a code to send back, and with both codes the two routers let each other in. That fails
  only if one router is "strict" and the other has no open port: then let the other one host, or forward UDP port 47810 by hand.
  A code contains the PC's internet address in disguise, not secret: give it only to people you know. To learn that address the game
  asks a public STUN server (Cloudflare's or Google's).
  `network-log.txt` next to the program says when and why connections ended, without addresses.
  Once connected, both are in a lobby: the host chooses the mode and the options, and the match starts when both are ready. ESC in a match
  goes back to the lobby. The lobby has a text chat (T). A host keeps the same code as long as their internet address stays the same, and
  the join screen offers the code used last (`last-code.txt` next to the program).
  Voice chat is off until a player turns on MY VOICE (hold V, or an open microphone that sends while somebody speaks) or VOICE IN MATCHES,
  which both need. F2 mutes the own microphone, F3 the friend. The microphone is closed whenever voice is off.
  What the two PCs send each other is encrypted (ECDH P-256 and AES-256-GCM, both from Windows), so nobody on the way can read along. It
  does not prove who the other player is: anyone who has the code can join. Messages are not saved.
- **TEST: COMPUTER PLAYS HERE** (in Settings, for LAN and Online Play, for now): the computer plays this PC's side, for testing alone with two PCs.
- **Settings:** full screen, delay correction, and for LAN "hide delay" (plays your rival's racket on the beat before the news of
  their shot is in; their voice always waits) and "pretend delay" (holds everything up on purpose, for testing).

## Modes

- **Co-op Training:** A or B hits any shot; the song decides whether it is fast or slow. Both players' next shots are shown.
- **Co-op Easy:** only Forthington's next shots are shown; in Single Player, your own. Yellow is fast, blue is slow.
- **Co-op Memory:** nothing is shown.
- **Competitive:** A hits fast, B hits slow. Answer on the beat. A fast shot gives your rival 1 beat, a slow one 2. The song
  always plays to the end; whoever missed less wins. Too early or too late counts as a miss. Whoever misses serves next.
- **Challenge:** competitive, but the song goes round and round. Whoever reaches the number of misses set (1 to 15) is out.
  A counter shows the current rally (hits in a row by both players) and all hits together; the result shows the best rally.

Options for every mode (over LAN the host's count, but each PC has its own metronome):

- **Metronome:** a tick on every beat, higher on the first of the bar. It is our own sound.
- **Punishing mode:** one press for each shuttle. Press too early while it is coming to you, and you miss it. Presses while
  nothing is coming to you are free.
- **Speed:** 50% to 150% starts at half speed and gets 10% faster every 16 beats. The time to hit is never shorter than the
  original's. The importer stretches the music and the spoken numbers with ffmpeg if there is one with Rubber Band;
  otherwise the pitch of the music changes too and the numbers stay as they are.
- **Course:** Normal is the original scenery. Easy keeps the cloud banks and the snow of the later song out of the way.

| | Keys, left set | Keys, right set | Gamepad |
| --- | --- | --- | --- |
| A | Z or Space | , or number pad 1 | bottom button |
| B | X | . or number pad 2 | right or left button |

With one person at a PC, every control is theirs. Esc, or Start on a gamepad, returns to the menu; F11 is full screen.

## Scoring (co-op)

Each note is worth 100 (middle half of the good window), 95 (rest of it), 80 (just outside: the shuttle pops away) or 0.
The shared percentage is the average over all 240 notes. If player 2 misses, player 1 has
nothing to return: that note counts 0 for the pair but not in player 1's own percentage. The windows are the disc's own.

## Sound and picture delay

The music is the clock. If you hear or see things late (a TV, Bluetooth headphones), raise "delay correction" in the menu.
It moves the moment a press is judged; it never makes the windows wider.

## Tests

```powershell
python -m unittest discover -s tests
build\cmake\Release\test_game.exe build\import
python tests\online_test.py
python tests\voice_test.py
```

`python tools\sound_test.py` writes a listening test of the sounds to `build\soundtest`. Formats and known guesses:
[docs/import-format.md](docs/import-format.md). Licence: GPL-3.0-or-later.
