# Tests: a loaded machine no longer fails a sound run

- Version: 1.88.1
- Entry: tests-tight-limits
- Date: 2026-12-27
- Bump: patch

## Changed
- Tests: the ctest limit of every entry that starts an app is 600 s, an app's own entries of `be_add_*` included, and start-up and shutdown get 60 s each: only a hang reaches them.
- `tools/control`: an app whose port another process took is started once more in one shared place (`launch_app` of `app_process.py`), and a killed app is reported as killed, with its threads.
- Vulkan: a backend without a window waits up to two minutes for a frame instead of five seconds, so a loaded machine does not lose a picture.
- Tests: about twenty cases that raced the clock or a late thread wait for the event itself, and the Vulkan and SDL GPU test programs no longer run at the same time.
