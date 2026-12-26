# Scripts keep values between launches: `bagi.store`

- Version: 1.11.0
- Entry: script-storage
- Date: 2026-12-23
- Bump: minor

## Added
- `bagi.store.get(name, default)`, `bagi.store.set(name, value)` and `bagi.store.clear()`: a script keeps texts, numbers and booleans between launches, each project its own; up to 256 values, a text up to 1024 bytes.
- `ScriptStore` and `CoreManager::GetScriptStore()`: the same values for C++ code.
- The editor command `play.clearSaves` (App > Clear Saved Data) empties the store, to test a first start.
- The guide topic `scripts` has a recipe for a best score and settings.
