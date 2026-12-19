# The editor takes a model changed in Blender without a restart

- Version: 0.59.1
- Entry: blender-live-sync
- Date: 2026-12-19
- Bump: patch

## Added
- The editor reloads a changed `.glb`: model renderers, model colliders and the asset inspector follow (`ModelHotReload`, `ModelEvents::ModelReloadedEvent`).
- A Blender panel links a `.blend` to a game model and publishes it, on demand or on every save (`tools/artgen/model3d/blender_live.py`).
