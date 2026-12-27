# Performance: what a 3D frame costs, a preview of a weaker device, and a run of the app on an Android device from the editor

- Version: 1.82.0
- Entry: agent-device-performance
- Date: 2026-12-26
- Bump: minor

## Added
- **Run on device**: the section **Device** of the Export window installs the exported APK on an Android phone or emulator, starts it, and shows its frame times, the errors of its log and a screenshot. Needs Android's platform-tools. An agent has `export.listDevices`, `export.runOnDevice` and the tool `device_screenshot`. Tried with an emulator only.
- `frame_costs`: what the 3D frame draws, by source (terrain, a scatter field, a model), to find what makes a scene heavy.
- A preview of a quality level or a platform in the Viewport: the **Quality** list of its toolbar, or `render_quality_preview`. It is saved nowhere, and the app does not see it.
- `modelLodSkip` of a level in `RenderQualityConfig.xml` leaves out the finest levels of detail of models. No level sets it by default.
- `thinByQuality="false"` on a `ModelScatterComponent` keeps a quality level from thinning a field that has colliders of its own.
- `model_make_lods` with `replace`, and **Replace levels made elsewhere** in the model's window, replace levels of detail made in another tool.

## Changed
- Experimental: `gpuMs` of `frame_stats` is null where the renderer cannot measure the GPU, not 0. Adapt: a reader of `gpuMs` takes null as "not measured".
