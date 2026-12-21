# Deprecated names removed before 1.0.0

- Version: 0.67.0
- Entry: deprecated-removal
- Date: 2026-12-21
- Bump: minor

## Changed
- Experimental: the `CookNodeDocument` without a file reference and a node loader is removed. Adapt: pass both.
- Experimental: `kMaxConstantsBytes` is removed. Adapt: use `kMaxDrawConstantsBytes`.
- `LowerAscii`, `EqualsIgnoreCase` and `TrimHeaderValue` of `RemoteControl/WebSocketHandshake.h` are removed. Adapt: use `AsciiText::ToLowerString`, `AsciiText::EqualsIgnoreCase`, `AsciiText::TrimBlanks`.
- `ConfigDocumentStore::ForEachHeld` is removed. Adapt: use `ForEachSession` and `FindHeld`.
- `ConfigFieldSchema` (`RegisterEnum`, `RegisterFactoryTypes`, `RegisterFlags`) is removed with its header. Adapt: register the config's type with `CookableConfig<T>`.
- `<Widgets/SceneEditor/SceneConfigWriter.h>`, `<Widgets/SceneEditor/ScenePick.h>` and `<CoreSDL/SDLEvents.h>` are removed. Adapt: include `<BECore/Scene/SceneConfigWriter.h>`, `<BECore/Scene/ScenePick.h>`, `<Events/SDLEvents.h>`.
- `<RemoteControl/WebSocketHandshake.h>` no longer includes `AsciiText.h`. Adapt: include `<BECore/Utils/AsciiText.h>` where `AsciiText::` is used.
- `CI/scripts/check_deprecated.py` lists the `[[deprecated]]` names and CMake deprecations the last release already had, for the next major release to remove. Adapt: nothing.

## Breaking
- `XmlConfig::LoadFromVirtualPath`, `LoadFromFile`, `LoadFromString` no longer have `const` overloads. Adapt: load into a non-const `XmlConfig`.
- `ActionsLibrary::GetInstance()` is removed. Adapt: call `CoreManager::GetActionsLibrary()`.
- `IntrusivePtrAtomic<T>` and `IntrusivePtrNonAtomic<T>` are removed, also as spellings the meta generator reads. Adapt: spell `IntrusivePtr<T>`.
- `MakeIntrusive<T>()` is removed. Adapt: call `New<T>()`.
- `ISerializer::IsSkipDefaults` and `SetSkipDefaults` are removed. Adapt: delete the calls, every field is written.
- The `ReadNodeFileDetached` without a file reference and a node loader is removed. Adapt: pass the reference of the file and a `NodeFileLoader` (`MakeFailingNodeLoader` when there are no files).
- `UIColor::IsToken()` is removed. Adapt: call `HasToken()`.
- `UIDropdown::IsOpen()` and `GetCurrentFill()` are removed. Adapt: call `IsPopupOpen()` and `GetCurrentBox().fill`.
- `UICssDeclaration::HtmlSource`, `UIHtmlNode::NoNode`, `UIHtmlDocument::RootIndex`, `UINineSlice::PieceCount` and `UIWebText::MaxShadowLayers` are removed. Adapt: use `kHtmlSource`, `kNoNode`, `kRootIndex`, `kPieceCount`, `kMaxShadowLayers`.
- `UIElementShapesScratch::SavedTransition` is removed. Adapt: use `UICanvasLayout::Probe::SavedTransition`.
- `UIFindingsCache::Get(canvas, minTouchSize)` is removed. Adapt: call `Get(canvas, UIFindingsQuery{.minTouchSize = ...})`.
- `UIText::Trim` and `UIWebText::ToLower` are removed. Adapt: use `AsciiText::TrimBlanks` and `AsciiText::ToLowerString`.
- `UIWebText::WebColor` and `UIWebText::FormatWebColor` are removed. Adapt: use `UIColor` and `UIText::FormatColorRef`.
- `overload` is removed. Adapt: use `Overload`.
- `StringUtils::hashOffset` and `hashPrime` are removed. Adapt: use `kHashOffset` and `kHashPrime`.
- `<BECore/UI/UIValueText.h>` and `<BECore/UI/UIWebText.h>` no longer include `AsciiText.h`. Adapt: include `<BECore/Utils/AsciiText.h>` where `AsciiText::` is used.
