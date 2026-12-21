# GitHub Actions build and test the engine on macOS and Windows

- Version: 0.62.0
- Entry: no-ci
- Date: 2026-12-21
- Bump: minor

## Added
- `.github/workflows/macos.yml` (`macos-debug`) and `windows.yml` (`windows-clang-debug`) configure, build and run `ctest` and the pytest suites of `tools/control` and `tools/todo` on GitHub-hosted runners, for a push to `main`, a pull request or by hand; no secrets, no publish. `README.md` shows their badges.
- `CI/scripts/setup_vulkan_sdk.py` installs the pinned Vulkan SDK on a clean macOS or Windows machine.
- `CI/scripts/check_test_count.py` fails when a preset registers fewer tests than its floor in `CI/test_count_floor.json`; the ctest floor of Windows is not set yet.
