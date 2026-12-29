# ASan builds on macOS have room for a script's recursion

- Version: 1.92.18
- Entry: asan-macos-script-stack
- Date: 2026-12-29
- Bump: patch

## Changed
- `be_link_engine` links an executable with a 128 MB main-thread stack on macOS when `address` is in `BE_SANITIZERS`: Luau's limit of nested C calls now ends a script's endless re-entry before the stack does. Other builds keep the default stack.
