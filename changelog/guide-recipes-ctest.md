# Tests: ctest checks the recipe limits of the script guide

- Version: 1.41.2
- Entry: guide-recipes-ctest
- Date: 2026-12-25
- Bump: patch

## Changed
- `BagiMcpExport` fails, naming the recipe and the limit, when a recipe in `tools/control/guide/` has too few or too many keywords or is too long, or a topic has no recipe. `export_mcp.py` writes nothing then. Before, only the Python tests of `tools/control` saw it.
