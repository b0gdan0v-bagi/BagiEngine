# UI tree view

- Version: 1.17.0
- Entry: ui-tree-view
- Date: 2026-12-23
- Bump: minor

## Added
- `UITreeView`: expandable rows over the virtual list, from a `UITreeSource` or from variables, with single and multiple choice by the pointer (`selectionBind`, `selectAction`, `multiSelect`) and rename in place (`renameAction`). It has no keyboard navigation yet.
- `data-widget="tree"` makes the same tree from HTML and CSS.
- `ui_tree` shows the node, depth and state of each row; `ui_click` takes a `node` and can expand, select or rename it.
- `UITextFieldComponent::SetValue()` and `SelectAll()`.
