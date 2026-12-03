# Computed values: generated code never binds a program with a text constant

- Version: 0.32.2
- Entry: data-values-native-text-constants
- Date: 2026-12-01
- Bump: patch

## Changed
- A program with a text constant (`a.text == 'Fire'`) binds its generated function: the constant is matched and written by its text (`Program::TextConstants()`, `NativeTextConstant`, `NativeProgramEntry::textConstants`). Adapt: regenerate a game's native program files to bind such programs.
- `ProgramBuilder` has typed forms of `AddConstant` and `AddConstantRun` that mark texts; the same bytes as a text and as raw data are two programs. Adapt: a program assembled by hand adds its text constants with the typed forms.
