# Prefabs: "Apply to prefab" with one script file twice on a node writes the right script

- Version: 1.37.1
- Entry: bug-script-apply-same-file
- Date: 2026-12-24
- Bump: patch

## Changed
- "Apply to prefab" after one of two scripts of the same file was removed or moved writes the values of the right one into the node file, also across two instances. Where the values do not tell which script is which, the whole group is refused with that reason and nothing of it is written.
- A removal of such a script is applied also after another one was reverted or applied alone.
