# fmt 12.2.1 vendored, compiled as C++23 on every platform

- Version: 0.42.4
- Entry: fmt-update-new-xcode
- Date: 2026-12-07
- Bump: patch

## Changed
- The vendored {fmt} is 12.2.1 (was 11.0.2) and compiles as C++23 everywhere: the C++17 fallback for Clang 21+ (web, Android, sanitizers) is gone. `FMT_USE_EXCEPTIONS=0` replaces `FMT_EXCEPTIONS=0` when exceptions are off. Adapt: a game that names `fmt::` directly (marked `//-NoStd`) rebuilds and follows fmt 12's API where it changed.
- `std::byte` is a format argument of `Format` and `LOG_X` (written as its number). Adapt: nothing.
