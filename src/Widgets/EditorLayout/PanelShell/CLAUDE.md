# PanelShell: the panels and their places

The editor's panels as a person finds them: which panels there are. Editor only, part of `EditorLayout`.

## The catalogue

`PanelCatalog` lists every panel a person can open, and the panels list themselves, so a new panel file needs no second table. What a tab shows of a panel asset are its attributes `tab`, `icon`, `place` and `pin` (`BECore/Widgets/PanelAssets/CLAUDE.md`); `MakePanelCatalogEntry` turns an asset into an entry.

- **Listed:** an `AssetPanelWidget` of a `Docked` or `Floating` asset whose `command` the host offers, the Scene Editor (`MakeSceneEditorCatalogEntry`, a C++ window), and a document's panel, which has no command and is listed only while it lives.
- **Not listed:** dialog hosts, bars, chat windows, asset inspector windows and the Viewport, which is the middle of the editor and no panel beside it.
- An entry means "available in this host": nothing lists a panel the host cannot run.
