# Clean-repo policy

Copied from our own Rhythm-Heaven-Fever-VR repository (commit 9435ae9 plus working changes), GPL-3.0-or-later. Adapted to this repository.

This repository holds tools and original code only. You build the game locally
from a disc you own. Nothing that is, or is derived from, the game is ever
committed or shipped.

This is a project rule, not legal advice.

## What never goes in

| Kind | Examples |
| --- | --- |
| Disc and cartridge images | `.iso` `.rvz` `.wbfs` `.3ds` `.cia` `.ncch` |
| Game executables | `main.dol`, `.rel`, 3DS `.code` |
| Game files in Nintendo formats | `.szs` `.arc` `.brcad` `.tpl` `.brsar` `.brlyt` `.bmg` `.bccad` `.ctpk` `.bcsar` |
| Anything decoded from them | sprite sheets as PNG, music or sound effects as WAV, text dumps of messages or charts |
| Code produced from the game | recompiler output, disassembly, decompiled functions |
| Compiled builds | any `.exe`, `.apk`, `.so` or ELF, since a build contains translated game code |
| Console keys | the Wii common key and similar |
| Saves and input recordings | `.sav`, `.dtm` |
| Archives | `.zip`, `.7z` and friends, because their contents cannot be checked |

Screenshots and videos of the game are also out. Images are accepted only under
`docs/images/`, and only our own diagrams and screenshots of our own tools.

## What does go in

- Source code we wrote.
- Build scripts that read the user's own disc and write to an ignored folder.
- Configuration we authored: hook points by address or symbol name, per-game
  depth profiles, input bindings.
- Hashes that identify a supported disc (for example the SHA-1 of `main.dol`).
- Documentation.

Third-party projects are referenced as submodules or downloaded by the build,
not copied in.

## Where game data lives instead

Keep disc images in a folder outside the clone. Everything imported or rendered goes under `build/`,
which git ignores.

## How it is enforced

`scripts/check_clean.py` inspects files by path, extension, content signature,
known hash, size and a few text heuristics. A renamed file is still caught by
its content.

| Where | Command | Checks |
| --- | --- | --- |
| Before each commit | `.githooks/pre-commit` | staged files |
| By hand | `python scripts/check_clean.py PATH` | files on disk |

This repository is local only and has no CI. Run `--all` and `--history` before ever publishing it.

Turn the hook on once per clone:

```
git config core.hooksPath .githooks
```

The history check matters because a file that was committed and later deleted
is still downloadable from the repository.

## If the check stops you

Read the reason it printed. If the file really is your own work and trips a
text heuristic (for example a hand-written list of many hook addresses), add
its path to `scripts/clean_repo_allow.txt` with a reason. Extension, signature,
hash, key and size rules have no override: change the policy in a reviewed
commit instead.

Never bypass the hook with `--no-verify`. Once data is in history it is
hard to remove.

## If game data gets committed anyway

1. Do not push. If it is already pushed, treat the data as published.
2. Remove it from history (for example with `git filter-repo`), not only from
   the latest commit.
3. Force-push the rewritten history and ask anyone with a clone to re-clone.
4. Add a rule or test so the same thing is caught next time.

## Limits of the check

It recognises known formats and patterns. It cannot recognise game data in a
form nobody anticipated, such as sprite pixels pasted into a source file as an
array or song timings typed out by hand. Reviewers still need to ask where a
file's contents came from.
