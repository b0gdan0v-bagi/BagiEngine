# The Windows ASan build links and tells the truth

- Version: 1.88.2
- Entry: windows-asan-qoi-duplicate
- Date: 2026-12-28
- Bump: patch

## Changed
- `windows-clang-asan` links every executable: the basisu encoder's copy of QOI takes names of its own, so a program can link it beside a static SDL_image.
- An edit of `cmake/sanitizers/ignorelist.txt` no longer gives back old objects from ccache.
- The PNG writer of an art order no longer computes an address before the picture for its first row.
- With AddressSanitizer on Windows `be_link_engine` reserves a 32 MB main-thread stack.
