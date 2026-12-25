# The tree of files

`AssetTree` (`AssetTree.{h,cpp}`, no ImGui, no `CoreManager`; `AssetTreeTest`) flattens an `AssetCatalog` into the rows of the Asset Browser, so that a list can clip them. It holds which folders are open; everything else is the query of a `Rebuild`. The rest of the panel: `../CLAUDE.md`.

## What is listed

- **A folder** is a row only when a file below it passes the search and the filter, and its count is the number of those files at any depth. A closed folder's rows are left out, its count stays.
- **Order.** Folders before files, siblings in path order. The mounts are the top rows; there is no root above them.
- **Search.** The text is split at spaces and every word must occur in the file's whole virtual path, ASCII case ignored, so a folder's name narrows the matches too. A text of spaces searches for nothing. While there is a word every listed folder is open and the open set is neither read nor written, so clearing the search gives the tree back as it was.
- **Sections** stand above the tree only with no search and the filter `All`: the files an agent changed (every listed one) and the recent ones (at most `kShownRecent`), each under its header, then a header for the tree. A section that would list nothing has no header. A path the catalog does not list is skipped, never forgotten: the lists belong to the caller.
- **Counts by kind** (`GetKindCount`) are of the whole catalog, whatever is searched or filtered.

## Open folders

The mounts start open. `Reveal` opens what is above a listed path, and a folder itself; a path the catalog does not list changes nothing. `CollapseAll` closes the mounts too. The set outlives the catalog, so a folder that was removed and made again comes back as it was. `GetOpenRevision` moves with every change.

## Rows

A row holds indices into the catalog of the last `Rebuild`: after `AssetCatalog::Rebuild` they are stale until the tree is rebuilt. A file of a section is also a row of the tree when its folders are open, so a row is told apart by its section and its path together. A `Rebuild` whose catalog and result are no larger than before allocates nothing.
