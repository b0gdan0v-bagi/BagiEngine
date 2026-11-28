# QA: check_ui_tree reports a hidden canvas that was never shown as not laid out

- Version: 0.31.1
- Entry: qa-ui-tree-hidden-canvas
- Date: 2026-11-27
- Bump: patch

## Changed
- `check_ui_tree` (`tools/qa/bagi_qa_checks.py`) no longer reports `generic.ui_not_laid_out` for a canvas whose `visible` is false: a hidden screen that was never shown has no layout yet. A shown canvas that is not laid out is still reported. Adapt: a game that listed `generic.ui_not_laid_out` among its known QA deviations for hidden screens drops that entry and any check of its own that stood in for it.
