# Review cleanup of BECore/UI

- Version: 0.49.17
- Entry: review-low-ui
- Date: 2026-12-14
- Bump: patch

## Added
- `Rect::operator==`; `kWhite` and `ShiftChannel` in `BECore/UI/UIColor.h`.
- The component inspector shows the `margin` and `padding` of a UI element's style.

## Changed
- Deprecated for one merge: `UIDropdown::IsOpen` (use `IsPopupOpen`) and `GetCurrentFill` (use `GetCurrentBox().fill`).
- Deprecated for one merge: `UIText::Trim` (use `AsciiText::TrimBlanks`), `UIWebText::ToLower` (use `AsciiText::ToLowerString`), `UIWebText::WebColor` (use `UIColor`, `IsToken()` is `HasToken()`), `UIWebText::FormatWebColor` (use `UIText::FormatColorRef`).
- Deprecated for one merge: `UICssDeclaration::HtmlSource`, `UIHtmlNode::NoNode`, `UIHtmlDocument::RootIndex`, `UINineSlice::PieceCount`, `UIWebText::MaxShadowLayers` (use the same name with the `k` prefix).
- A `nan` or `inf` number in `UIConfig` keeps the default.
- A selected composed button with an `@token` caption no longer shows a wrong accent for one frame after load or a theme switch.
