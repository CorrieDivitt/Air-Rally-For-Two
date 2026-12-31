# What the importer writes (build/import)

| File | Contents |
| --- | --- |
| `music.wav` | the song, as decoded (no volume applied) |
| `music_50.wav` to `music_90.wav` | the song at 50 to 90% speed, for two shuttles (the same) |
| `music_speedup.wav`, `music_speedup_loop.wav` | the song for the speeding-up option, 50% to 150%: once to the end, and with one lap at 150% to repeat (only if ffmpeg with Rubber Band was found) |
| `chart.json` | see below |
| `scene.json` | how things move: `constants`, the `scenery` table, and `events` of the song (distance, speed, colours, clouds, snow) |
| `sounds/NNN_NAME.wav` | each effect and voice from its trigger on, leading silence kept, 32 kHz stereo. `_v2`... are random variants |
| `sounds.json` | the common gain of those files, start time of each sound, commands not simulated |
| `raw/` | the effect sequences, bank and waves in the game's own formats, for rendering with shared state |
| `sprites/*.png` | the sprite sheets |
| `sprites/sprites.json` | textures, and per animation file: `cells` (lists of parts: source rectangle, position, scale, angle, flip, opacity) and `animations` (keys: cell, duration in frames, offset, scale, angle, opacity) |

`chart.json`: ticks are counted from the start of the rally, `ticks_per_beat` to a beat.
`seconds after the music starts = (tick - music.start_tick) * seconds_per_tick`.

- `hits`: `tick`, `who` (`cpu`/`player`), `shot` (`fast`/`slow`), `flight_ticks`; player hits also have `distance` and `window_ticks`.
- In `sounds/`, a number ten times that of a "change" call is the same call without its first syllable; plus 1 is only the first beat of that, plus 2 the rest, starting 46 ticks after that beat; plus 3 and 4 the second and third beat alone, each starting 2 ticks before its beat; plus 5 the first syllable of the "change" call alone.
- A spoken number plus 100000 times the speed in tenths is that number stretched for that speed, with the silence before it (only if ffmpeg with Rubber Band was found).
- `cues`: `silent` marks a voice that a shared variable of the game mutes; `tick` (when the sound is triggered), `kind`, `sound` (archive id), `name`, `who`, `distance`.
- `distances`: when the planes move to another distance.
- `rules`: per distance, the sound ids and the timing window.

## Playback rules that are assumptions, not measured

- Volume: note velocity and track volumes are squared; instrument and sound volumes are linear (archive value / 127, so up to 2x).
- Pan law: square root (centre is -3 dB). The stereo song is added directly at its archive volume.
- Envelope tables and rates as we understand NW4R's.
- When a sound player is full, the oldest sound is cut.
- Shared sequence variables start at -1, as in NW4R; the count-in sets the one that matters before the first hit.
- Resampling is 4-point cubic. Events start at their exact time (the game works in 3 ms audio frames and 60 Hz game frames).
- Not simulated: the console's effect bus send (`fx_send_c`, probably a small reverb).
- The game's own extra pitch change on an early hit is not used (all hits here are perfect).

## Drawing: known guesses and differences

- The rise and fall of cloud hills uses a symmetrical curve; the reading of the original's curve is not certain.
- The left character has no serve picture, so its "ready" picture is used. The right player gets a plain-size hit effect.
- Nobody has compared the moving picture side by side with the original yet.
