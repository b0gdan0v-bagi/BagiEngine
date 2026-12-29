# The script garbage collector keeps its pace after the heap shrank

- Version: 1.95.2
- Entry: asan-luau-gc-heap-shrink
- Date: 2026-12-29
- Bump: patch

## Changed
- The engine turns on Luau's own fix `LuauGcHeapShrinkFix`: after a collection that shrank the heap, the collector no longer takes the difference for a huge allocation rate, an undefined conversion that could start its next cycle too early.
- The sanitizer builds check `lgc.cpp` of Luau again: its two lines left the ignore list.
