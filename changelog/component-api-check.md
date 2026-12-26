# Scripts: every method of a component is open to scripts or says why not

- Version: 1.51.0
- Entry: component-api-check
- Date: 2026-12-26
- Bump: minor

## Added
- Every component gives scripts `SetEnabled` and `IsEnabled`.
- `AudioSourceComponent` and the 2D and 3D particle emitters give scripts `Play` and `Stop`; the emitters also `Clear`, `IsEmitting` and their bursts.
- `AnimatorComponent` and `SkeletonComponent` give scripts `Stop`, `SetLayerWeight`, `SetTime`, `GetTime` and `IsFinished`.
- `ItemBoardComponent::FindItemNode`, the regions of `UICanvasComponent` (`SetRegion`, `RemoveRegion`, `ClearRegions`) and `RopeComponent::SetPin` are open to scripts.
- `BE_CPP_ONLY("why")` marks a public method of a component that scripts do not get.
