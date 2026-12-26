# Art generation: the second Ctrl+C stops a paid run that was started in the background

- Version: 1.69.1
- Entry: artgen-second-ctrl-c-flaky
- Date: 2026-12-26
- Bump: patch

## Changed
- A paid `artgen.py generate` started as a shell's background job (`&`, where SIGINT is ignored) now ends at the second Ctrl+C, as its message says. Before, the second one was dropped and the call in flight was waited for and charged in full.
