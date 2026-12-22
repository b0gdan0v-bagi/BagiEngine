# UI containers for a meta-game: scroll views, virtual lists and grids, window stack, tabs, badges

- Version: 1.5.0
- Entry: ui-meta-kit
- Date: 2026-12-22
- Bump: minor

## Added
- `UIScrollView`: an element that scrolls and clips its content, with drag, fling, bounce, wheel, a scroll bar, snap and nesting; `overflow: auto` in HTML + CSS.
- `UIListView`: a virtual list or grid of one item template, filled by a `UIListSource` or by the UI variables under `bind`; `data-widget="list"` in HTML + CSS.
- `UIWindows` (`CoreManager::GetUIWindows()`) and the element `UIWindowLayer`: a stack of windows with a dim, a queue of pop-ups, `UIWindowOpenedEvent` / `UIWindowClosedEvent`, `UIWindowButtonComponent` and the bindings `ui.OpenWindow`, `ui.CloseWindow`, `ui.QueueWindow` and `ui.ClearWindows`.
- `UIPages` (tab pages), `UIBadgeComponent` (a dot or a count from variables) and `UICounterComponent` (a number that rolls to its new value).
- Control method and editor MCP tool `ui_back`; `ui_tree` answers scroll views, lists, pages, badges, counters and the window stack; `ui_click` and `ui_type` take the `index` of a list item.

## Changed
- Back and Escape close the top window of the UI first. An Escape that closed one presses no action of `InputMap` and is no `KeyDownEvent`, from the keyboard and from `key_down` alike.
- A shown `modal` canvas keeps Back from the windows below it.
