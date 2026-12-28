# Optional parameters of the control API take null everywhere they can, and copies of helpers are gone

- Version: 1.90.7
- Entry: use-shared-helpers-mac
- Date: 2026-12-28
- Bump: patch

## Added
- `Backoff` (`BECore/Time/Backoff.h`): the growing waits between the retries of something that fails.

## Changed
- More control methods read a `null` in an optional parameter as left out, where they answered `invalid_params`. `step` and the other methods that count frames still refuse it.
- A tutorial gate no longer takes a tap exactly on the right or the bottom edge of its target, as the hit test does.
- A save slot or a scenario cannot have the name of a Windows device (`con`, `nul`, `com1`), on any platform. An existing file of such a name is no longer listed.
- A text of a client or of a state dump that a message quotes shows a control character as `?`, and is cut between characters.
- A skybox face with a rooted backslash path is refused on every platform, and an empty part (`a//b.png`) too; so is `a//b` as the file of `profiler_dump`. The page server refuses such names as well.
- About 730 lines of copied helpers (hex, UTF-8, paths, hashes, rectangles, rounding) are gone from the engine's modules.
