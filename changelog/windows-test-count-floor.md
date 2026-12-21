# The test count floors of windows-clang-debug

- Version: 0.65.2
- Entry: windows-test-count-floor
- Date: 2026-12-21
- Bump: patch

## Changed
- `CI/test_count_floor.json` holds floors for `windows-clang-debug` (99 ctest entries, 18816 gtest cases, 923 pytest cases of `tools/control/tests`), so `CI/scripts/check_test_count.py` fails there too when tests go missing.
