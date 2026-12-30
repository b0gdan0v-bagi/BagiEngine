# Tests: one ImGui harness, recorders, service fakes and text helpers instead of copies

- Version: 1.119.0
- Entry: tests-common-helpers
- Date: 2026-12-30
- Bump: minor

## Added
- `tests/Common/`: `ImGuiHarness.h`, `ToastRecorder.h`, `EditorCommandRecorder.h`, `FakeMainWindow.h`, a loopback HTTP server, a drain of resources with a limit, a round trip of reflected values, and helpers that replace, repeat and count in a text. An app's tests can use them (`.claude/rules/tests-module.md`).

## Changed
- `tests/Common/ErrorToastRecorder.h` and `WarningToastRecorder.h` are gone. Adapt: use `ToastRecorder.h`, which keeps the level of each toast.
