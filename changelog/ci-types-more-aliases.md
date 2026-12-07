# The types check knows every alias of BECore/Types

- Version: 0.42.5
- Entry: ci-types-more-aliases
- Date: 2026-12-07
- Bump: patch

## Changed
- `check_types.py` (ctest `BagiTypesCheck`) now also reports raw `basic_string`, `basic_string_view`, `fixed_hash_map`, `vector_map` / `flat_map`, `vector_set` / `flat_set` and `basic_stringstream`, and a test keeps a rule for every alias declared in `BECore/Types`. Adapt: a game's types check may report new lines; spell the alias (`String`, `StringView`, `FixedHashMap`, `FlatMap`, `FlatSet`) or mark a real boundary `//-NoStd: <why>`.
