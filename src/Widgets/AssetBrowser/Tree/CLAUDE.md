# The tree of files

`AssetTree` (`AssetTree.{h,cpp}`, no ImGui, no `CoreManager`; `AssetTreeTest`) flattens an `AssetCatalog` into the rows of the Files panel, so that a list can clip them. It holds which folders are open; everything else is the query of a `Rebuild`. The slot that draws the rows and the rest of the panel: `../CLAUDE.md`.

## What is listed

- **A folder** is a row only when a file below it passes the search and the filter, and its count is the number of those files at any depth. A closed folder's rows are left out, its count stays.
- **Order.** Folders before files, siblings in path order. The mounts are the top rows; there is no root above them.
- **Search.** The text is split at spaces and every word must occur in the file's whole virtual path, ASCII case ignored, so a folder's name narrows the matches too. A text of spaces searches for nothing. While there is a word every listed folder is open and the open set is neither read nor written, so clearing the search gives the tree back as it was.
- **Sections** stand above the tree only with no search and the filter `All`: the files an agent changed (every one of the query) and the recent ones (at most `kShownRecent`), each under its header, then a header for the tree. A section that would list nothing has no header. A path the catalog does not list is skipped, never forgotten: the lists belong to the caller.
- **Counts by kind** (`GetKindCount`) are of the whole catalog, whatever is searched or filtered.

## Open folders

The mounts start open. `Reveal` opens what is above a listed path, and a folder itself; a path the catalog does not list changes nothing. `CollapseAll` closes the mounts too. The set outlives the catalog, so a folder that was removed and made again comes back as it was. `GetOpenRevision` moves with every change.

## Rows

A row holds indices into the catalog of the last `Rebuild`: after `AssetCatalog::Rebuild` they are stale until the tree is rebuilt. A file of a section is also a row of the tree when its folders are open, so a row is told apart by its section and its path together. A `Rebuild` whose catalog and result are no larger than before allocates nothing.

## Files an agent changed

The model lists those of `ControlService::FileTouches()` (`.claude/rules/control-activity.md`) that wait for the person, an agent's touch not yet settled (`src/Widgets/Feedback/CLAUDE.md`, "Agent changes"), and that the catalog has, the newest first, at most `kShownChanged` of them in the section, and every one of them carries the agent's mark on its rows. It reads again when the record or the catalog moved, so a file a client made shows once it is listed. Not in it: a file written on disk past the control API, a script (the catalog lists none) and a write made by a panel's own button, also one an agent presses with `editor_command`.

## Recent files

The model keeps the files chosen last: a choice is a click or a reveal, not `SelectAsset`. **A choice made on a row of the Recent section does not reorder it:** the second press of a double click would meet another file. A rename in the panel renames the entry where it stands, and a path this content does not list is kept, so a file that comes back, or one of another project, is not forgotten. The list is stored with the editor's preferences (`RecentFilesChangedEvent` out, `EditorPreferencesChangedEvent` back); with no layout widget it lasts as long as the model.

## Unsaved files

A row and a tile of a file with unsaved edits, as `EditorDocuments` (`editor_state`) lists them, carry a mark in the palette's `modified` after the name; the agent's mark stays at the right. `Collect()` allocates, so the model asks `kUnsavedReadDelay` frames after a cause, when the edit has landed, and never on a timer: the panel opened or drawn again, the catalog listed, an editor command, a client's write of a file or a touch of a node, a selection change, a mouse button let go anywhere and Enter. An edit or a save with none of these leaves the mark stale until the next one: a field left with Tab, a control's `editor_panel_set`, a write an app makes by itself.

## On screen

`AssetBrowserSlots` draws the rows in one child window, all of one height and clipped, so a frame submits only those in view (`AssetBrowserAssetTest`).

- **Ids.** A row's ImGui id is its section and path under the label `##<name>`, which tests and the control API find it by. A tile of the grid is found the same way.
- **Rows made again must not jump under the pointer.** The clicked file or folder row, else the topmost one, keeps its place on screen; without a click a list at its very top stays there, so a section that appears above is seen. The scroll and the content height are set before the child begins, so no frame shows the rows elsewhere.
- **A double click opens the file of its first press,** not the row under the pointer at the second: the first press may move the rows.
- **Chips** (`assetKinds`) stand for the filter; their counts are of the whole catalog, and their labels are made only when it is listed again. The first five kinds stand even with no file, so the usual ones do not move as content changes.
- **The path line** says where the topmost file or folder is (under a section's title, its first file), a part of it scrolls the list there and keeps the search and the filter. It is one line of a fixed height, so the list never moves under a scroll: a long path loses its outer folders. During a search it says how many files were found, and a click on a folder row leaves the search for that folder.

## The chosen file

With a file chosen the slot stacks the list over its detail: name, folder, the button that opens its window and what `IAssetDetailView` draws (`../AssetDetail.h`; with none registered the name and folder alone). A scene file offers the Scene Editor in place of a window. A picture and the sprite library's file hold the sprite editor (`../../TextureEditor/CLAUDE.md`, "The detail"). A loaded config that the file's inspector does not edit has a section "As config" there (`../../AssetInspector/Detail/CLAUDE.md`). `AssetBrowserAssetTest`.

- **The border is dragged,** and ImGui keeps the height in `imgui.ini`. The split list is a window of its own, so the frame it appears or goes carries the scroll over and keeps the chosen row in view.
- **A mouse chooses a file when the press is let go,** never after a drag: a press that chose would rebuild the list under the drag and lose it, and would swap the detail a file is being dragged to.
- **A double click stays the list's.** The second press is read over the whole panel, and the detail takes no press until the double click time has passed, because it may have appeared under the pointer.
- **Closing** (the button or `assetBrowser.closeFile`) deselects. A closed panel, or no chosen file, gives the detail view back (`CloseDetail`); a search with nothing to show only hides it.

## Commands

`assetBrowser.reveal` (a virtual path of a file or folder), `filter` (an `AssetTypeFilter` name), `collapseAll` (the search goes too) and `toggleGrid` (nothing unless the filter is `Texture`) do for an agent what the controls do for a person; the search is the panel's binding `browser.search`. A text that is no listed path or no kind changes nothing and the panel's message says so, and it is never interned: it came from a client (`AssetBrowserPanelModelTest`).

## The grid

- **The grid** (`grid` of the view, only while the filter is `Texture`) shows the pictures of every folder that pass the search, as tiles.
- **Only a row or a tile in view loads a texture**: what is outside the clip rect draws and loads nothing. The thumbnails are a `SpriteTextureCache` (an evicted texture is loaded again; a failed load is remembered and shows a warning icon until the catalog is made again, by a file change or Rescan). The thumbnails kept are those in view plus a bounded amount of older ones; closing the panel lets every one go. The control API finds a tile by its label `##<file name>`.
