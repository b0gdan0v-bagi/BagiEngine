# Versions: changelog.py knows a major bump and the rule from 1.0.0

- Version: 0.64.0
- Entry: engine-version-major
- Date: 2026-12-21
- Bump: minor

## Added
- `changelog.py add --bump major`; `propose` and `--bump auto` follow the version of the header: from 1.0.0 a `Breaking` section takes `major`, `Added` alone `minor`, the rest `patch`; below 1.0.0 the rule stays as it was.
- `tools/changelog/CLAUDE.md`, "Releasing a major version": how 1.0.0 is released.

## Changed
- `add` and `check` refuse a bump that does not fit the number of its fragment: `major` goes only with `X.0.0`, and from 1.0.0 a `Breaking` section with `minor` or `patch` is refused.
