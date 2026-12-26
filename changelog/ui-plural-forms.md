# UI strings: plural forms

- Version: 1.31.0
- Entry: ui-plural-forms
- Date: 2026-12-24
- Bump: minor

## Added
- A string can have a form per plural category (`one`, `few`, `many`, `other`, ...) and a text picks one by a number with `{#key|variable}`: "1 очко, 2 очка, 5 очков". The rules are those of CLDR for the languages the engine knows.
- `content_validate` of `config:UIStrings` and `UIStrings::FindGaps()` report the keys and forms a language lacks, and a language whose rules are not known.
- The String Table panel shows and edits the forms.

## Changed
- A string key with a `|` is refused with a warning at load, since `|` now stands before the variable of a reference. Rename such a key.
- The warning of a missing string says "the string '...' or its form is missing".
