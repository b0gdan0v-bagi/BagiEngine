# EnumUtils finds enum names without std::string_view

- Version: 0.42.6
- Entry: nostd-move-now
- Date: 2026-12-07
- Bump: patch

## Changed
- `EnumUtils.h` cuts an enumerator's name out of the compiler's function signature with a consteval loop instead of `std::string_view`, and a signature with no name now stops the build with a `static_assert`. Adapt: nothing.
