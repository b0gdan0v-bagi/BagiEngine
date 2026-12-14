# Config: a node file yields its name to a config of the same name

- Version: 0.49.10
- Entry: animation-clip-lookup-name-clash
- Date: 2026-12-13
- Bump: patch

## Changed
- `ConfigManager`: a node file (under `nodes/` of its layer, `IsNodeFilePath`) yields its stem to any config file outside `nodes/`, whatever their layers, so a config looked up by name (an animation clip) no longer finds a node file of the same name; which of the two loaded first depended on the OS's listing (`AnimationPlayerContentTest` failed on Windows). Overrides and the `.xml`/`.bin` conflict of one stem are counted apart for the two kinds, in `ConfigManager` and in the cook; a node file that yields is not in `GetAllConfigNames()`. Of two files of one stem and extension inside one layer, the one listed last wins.
