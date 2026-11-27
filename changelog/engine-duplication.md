# Engine duplication: copied file readers, UIThemes copies UIStrings, the RmlUi canvas copies the UI canvas, PreviewSettings spelled out five times

- Version: 0.31.0
- Entry: engine-duplication
- Date: 2026-11-27
- Bump: minor

## Added
- `UIKeyedTables` (`BECore/UI/UIKeyedTables.h`): the keyed, versioned tables `UIThemes` and `UIStrings` both sit on; `UICanvasSeam` (`BECore/UI/UICanvasSeam.h`): the helpers `UICanvasComponent` and `RmlUiDocumentComponent` share (input order, layout context, scaler parameters). Adapt: nothing.
- `TextureAssetList` (`Widgets/AssetBrowser/`): one list of the texture assets for the inspector and the Sprite Library, rescanned by the model and read lazily by the inspector. Adapt: nothing.

## Changed
- One source for the dropdown box, the touch-target rule and the UI compiler's constants; one builder of `UITransitionSpec` (`UITransitionSpec::Of`) for both canvas kinds; the reflected XML reader and writer have one template per direction (`ReadElementValue` / `ReadAttributeValue`, `WriteValue` / `WriteAttributeValue`; the two `ReadStrict*` templates are gone, strict and lenient reads share one path). Content attributes and public reflected fields of the canvases are unchanged. Adapt: nothing.
- Stress: the hash runs over `BECore::Rng` with identical numbers, one JSON line writer and one key-order check. Adapt: nothing.

## Breaking
- The editor preference events `PreviewShape`, `PreviewOverlays` and `PreviewSettings` are reflected (`BE_EVENT`) and carry the preview as one member `preview` instead of the flat fields `previewAspect` ... `overlayFindings`. Adapt: a game's editor code that read the flat fields reads `event.preview` (or `GetPreview()`).
