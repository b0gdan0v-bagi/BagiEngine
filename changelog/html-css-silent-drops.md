# HTML screens: what the compiler skips is reported, and opposite edges stretch an element

- Version: 1.86.3
- Entry: html-css-silent-drops
- Date: 2026-12-27
- Bump: patch

## Changed
- `.ui.html`: `left` with `right`, and `top` with `bottom`, stretch an element between the edges as CSS does. A screen that gave both sides of an axis can lay out in another way.
- `.ui.html` and its CSS: what was dropped in silence is now a line of the report: a declaration that is not `property: value`, a property its element cannot show, a style or attribute of an element inside a text, an unknown `data-*`, text outside any element, a `<link>` that loads nothing. A screen can log new warnings after the update.
- A style sheet with a comment or a `{` that is never closed keeps the old screen on a reload, as unclosed markup does.
- A byte order mark at the start of a `.ui.html` is no longer text of the page.
