# OpenCode in the editor: connects under OpenCode 2, scrolls, and the MCP tools no longer trip agents

- Version: 0.59.0
- Entry: opencode-integration
- Date: 2026-12-19
- Bump: minor

## Added
- The chat terminal reports the mouse to a program that asks for it, and every Ctrl and Alt chord of OpenCode reaches the program.
- `content_validate` measures against a stated target; a wrong property path names the right one.

## Changed
- OpenCode is started with `--standalone` where its help lists it.
- A new project gets `opencode.json` in the OpenCode 2 layout, which OpenCode 1 cannot read. Existing projects are not rewritten.
- `UIElementShapes::SavedTransition` is deprecated. Adapt: use `UICanvasLayout::Probe::SavedTransition`.

## Breaking
- The fallback output size is gone: the last parameter of `CountSceneProblems`, `FallbackOutputProvider`, `ContentValidateSources::fallbackOutput` and `ContentCheckSources::fallbackOutput`. Adapt: drop the argument and the member.
