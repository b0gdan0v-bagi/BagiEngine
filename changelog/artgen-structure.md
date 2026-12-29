# Generate and Export: the large classes are split by duty

- Version: 1.94.2
- Entry: artgen-structure
- Date: 2026-12-29
- Bump: patch

## Changed
- No change of what a person or an agent sees. Inside `src/Widgets/`: the order of "My GPU machine" is `ArtGenGpuRun`, the control methods and the service reports of `ArtGenSession` have files of their own, the view structs of the Generate panel are in `ArtGenPanelViews.h`, and what the Export window uploads is `ExportUploadPhase`.
- The art panels share one picture tile and one wave row, and view fields that no slot bound are gone.
