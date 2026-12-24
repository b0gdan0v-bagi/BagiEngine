# 3D: quality levels low, medium and high, and a 3D picture smaller than the screen

- Version: 1.39.0
- Entry: render-quality-levels
- Date: 2026-12-24
- Bump: minor

## Added
- Three quality levels of the 3D picture in `config/RenderQualityConfig.xml`: each limits shadows, bloom, FXAA, colour grade, vignette, the density of instance sets and the size of the 3D picture. A level only lowers what a scene asks for. Read or switch it with `CoreManager::GetRenderQuality()`, `bagi.quality.get()` / `bagi.quality.set("low")` in a script, or `render_quality_state` / `render_quality_set` of the control API.
- `Scene3D::renderScale`: the 3D picture is drawn at this share of the output's width and height and scaled up; the 2D scene and the interface stay sharp.

## Changed
- Experimental: Android, iOS and the web start at `medium`, so shadows and bloom are simpler and 3D is drawn at 0.8 of the screen's width and height; a desktop starts at `high`, which limits nothing. Adapt: to keep the full picture, put a `RenderQualityConfig.xml` of your own into the app's `config` folder with `android="High" ios="High" web="High"`.
