# The merge of a node file no longer writes one child over another

- Version: 1.89.14
- Entry: node-file-merge-pairs
- Date: 2026-12-28
- Bump: patch

## Changed
- When a node file with unsaved `doc_*` edits changes on disk, its children and components are matched by what they are and not by their place in the list: after a removed, inserted or moved child nobody's data is written over another node. Where siblings cannot be told apart, the element of the file stays and the unsaved one is added beside it.
- In a node the other writer changed, an unsaved removal or move of a child or component is not kept.
- Saving a scene or a node file with many changed siblings is much faster.
