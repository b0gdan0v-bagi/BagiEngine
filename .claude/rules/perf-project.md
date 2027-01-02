---
paths:
  - "tools/perf/**/*"
  - "src/Modules/BECore/Profiler/**/*"
---

# The benchmarks of this repository

Read by the skills `perf`, `perf-investigate` and `perf-render` and by the sentinel step of `todo-merge` (`.claude/skills/perf/SKILL.md`; the runner and the format of the set: `tools/perf/CLAUDE.md`). An app that carries this repository as the submodule `engine/` has a file of the same name with its own set (it can run `{engine}/tools/perf/headless_frames.py` on its own executable); the skills are the same text in both.

## Benchmark set

```json
{
  "area": "engine",
  "preset": {"macos": "macos-release", "windows": "windows-clang-release"},
  "profilePreset": {"macos": "macos-profile", "windows": "windows-clang-profile-editor"},
  "targets": ["BagiStress", "BagiEngineTests", "StressTests"],
  "repetitions": 5,
  "thresholdPercent": 3,
  "benchmarks": [
    {
      "name": "stress-sprites",
      "about": "BagiStress sprites without a window: 5000 spinning sprites, one IRenderer call each, 300 frames after 30 of warm-up. work_ms_p50 is about 0.8 ms (the scene update and the calls); a frame is about 63 ms because the software renderer draws the sprites in its present, so more sprites or frames only make the run longer (10000 sprites: 43 s a run). The 2D batcher leaves textured quads unbatched on the software renderer (a byte-exactness gate, rendering-module.md, Batching), so work_ms does not move and draw_calls stays one per sprite; the gain of batching is on a GPU driver, which a headless run does not use: see stress-sprites-gpu and stress-sprites-vulkan",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-gpu",
      "about": "5000 spinning sprites over 4 atlases, 300 frames after 30 of warm-up, a run of about 2 s, in a hidden window with the present uncapped (no vsync wait); the benchmark is skipped (never failed) on a machine without the backend or a display. SDL's hardware renderer (Metal on macOS). work_ms_p50 is the frame without the present: the scene update and the IRenderer calls, the part the 2D batcher cuts (on the benchmark machine 0.28 ms batched, 0.52 ms with --no-batching; cpu_ms_p50 shows no gain: 0.7 to 1.5 ms batched, 1.2 ms unbatched, the present and the noise around it hide what work_ms shows); draw_calls is exact (23 batched against 5000 for one sprite per call), so any change of it is a change of the batcher. cpu_ms_p50 and frame_ms_p50 include the present and are noisy on a laptop, so they only inform. `--no-batching` of stress_frames.py gives the unbatched side for a comparison by hand",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-vulkan",
      "about": "5000 spinning sprites over 4 atlases, 300 frames after 30 of warm-up, a run of about 2 s, in a hidden window with the present uncapped (no vsync wait); the benchmark is skipped (never failed) on a machine without the backend or a display. VulkanRendererBackend on the driver the instance picks (KosmicKrisp on the benchmark machine). work_ms_p50 is the frame without the present: the scene update and the IRenderer calls, the part the 2D batcher cuts (on the benchmark machine 0.24 ms batched, 2.9 ms with --no-batching, cpu_ms_p50 1.8 against 3.5); draw_calls is exact (23 batched against 5000 for one sprite per call), so any change of it is a change of the batcher. cpu_ms_p50 and frame_ms_p50 include the present and are noisy on a laptop, so they only inform. `--no-batching` of stress_frames.py gives the unbatched side for a comparison by hand",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-vulkan-500k",
      "about": "Where a heavy 2D frame goes: BagiStress sprites on Vulkan, 500000 spinning sprites over 4 atlases, 200 frames after 30 of warm-up in a hidden window with the present uncapped, a run of about 7 s; skipped where the backend or a display is missing. The stage metrics are the medians of the stages of the app's line (tools/stress/CLAUDE.md, Fixed mode): update_ms_p50 is the Update stage (the spin of every sprite), draw_ms_p50 the draw pass without the submissions (the draw-list walk and the quad building), submit_ms_p50 SubmitBatch (the vertex copy and the command record), present_ms_p50 the present, wait_ms_p50 the wait for the GPU and the swapchain. gpu_ms_p50 is the GPU time over the frames that have a value only (KosmicKrisp hands out stale timestamps, so about 6 frames in 10 had one at this count), 0 when none has. On a Mac16,7 (M4 Pro), macos-release, three runs on a machine at load average 5 to 7: work_ms_p50 24.4, cpu_ms_p50 24.6, frame_ms_p50 24.6, gpu_ms_p50 16.0, update 2.4, draw 18.4, submit 3.6, present 0.11, wait 0.06 ms, 1957 draw calls. At 200000 sprites (one run): cpu 10.0, gpu 6.3, update 1.0, draw 7.3, submit 1.4 ms, so every stage grows with the count in a straight line. The frame is CPU-bound there: the GPU takes two thirds of the CPU frame and the CPU waits for it next to nothing. Inside draw_ms, by two 10 s samples (Profiler/HowToProfile.md, Sampling profilers): the walk (SceneDrawSystem::Run with DrawSprite, the clips, the sprite fit, the texture sizes) 12 to 13 %, the quad building 87 to 88 % (the sine and cosine of the rotation 55 to 57 %, AppendQuad 21 to 22 %, BatchTransformedTexture and MakeTransformedQuad 10 to 11 %). The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "present_ms_p50": {"source": "json", "key": "presentMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "wait_ms_p50": {"source": "json", "key": "waitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-world-vulkan",
      "about": "What culling of off-screen quads and sprites gains: the run of stress-sprites-vulkan-500k with --world 4, a field of 4 x 4 views under a moving emulated camera, so about one sprite in 14 is sent (tools/stress/src/Stress/CLAUDE.md, Loads); skipped where the backend or a display is missing. primitives is what the renderer was asked to draw; update_ms_p50 includes the camera shift of every sprite, draw_ms_p50 the walk and the cull test of all 500000 entries. On a Mac16,7 (M4 Pro), macos-release, medians of five runs alternated at load average 4 to 8, before culling against after it. With --world 4: work_ms_p50 23.4 against 12.2, draw 17.5 against 8.5, submit 3.4 against 1.25, update 2.5 against 2.4, gpu_ms_p50 1.36 against 1.15, primitives 500000 against 34783, 1957 draw calls both ways (a batch ends with each run of one blend mode, and every run keeps a visible sprite). The all-visible run (stress-sprites-vulkan-500k), where the test removes nothing: work_ms_p50 23.6 against 23.5, draw 17.8 against 17.7, submit 3.4 both, gpu 14.4 both. The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "vulkan", "--world", "4"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "vulkan", "--world", "4", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-fill-vulkan",
      "about": "Overdraw: 2000 spinning sprites of 512 x 512 over 4 atlases (--sprite-size, tools/stress/src/Stress/CLAUDE.md, Loads), about 250 views of pixels blended a frame, 300 frames after 30 of warm-up in a hidden window with the present uncapped, a run of about 3 s; skipped where the backend or a display is missing. gpu_ms_p50 is the number to read: the CPU does next to nothing (work_ms_p50) and waits for the GPU. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 4 to 6: gpu_ms_p50 7.53 to 7.54, cpu_ms_p50 and frame_ms_p50 7.64 to 7.66, wait 7.48 to 7.53, work_ms_p50 0.10 to 0.13 ms, 11 draw calls; the plain run of stress-sprites-vulkan, alternated with these, had gpu_ms_p50 0.20 to 0.22 ms. The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "2000", "--sprite-size", "512", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "2000", "--sprite-size", "512", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "wait_ms_p50": {"source": "json", "key": "waitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-churn-vulkan",
      "about": "Despawn and spawn: 20000 spinning sprites of which the 100 oldest are replaced every frame (--churn, tools/stress/src/Stress/CLAUDE.md, Loads), 300 frames after 30 of warm-up in a hidden window with the present uncapped, a run of about 4 s; skipped where the backend or a display is missing. update_ms_p50 holds the removals, the spawns and the update of every sprite's Life, draw_ms_p50 the full draw list rebuild and the walk. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 4 to 6: work_ms_p50 6.97 to 7.40, update 5.06 to 5.25, draw 1.75 to 1.98, submit 0.16, gpu_ms_p50 0.64 ms, 83 draw calls. Alternated with these, the same count with --churn 1: work 2.06 to 2.18, update 0.15 to 0.17, draw 1.74 to 1.84; without churn: work 0.78 to 0.82, update 0.02 to 0.03, draw 0.61 to 0.64 ms. A Release build counts no allocations: read those of a churn frame with `perf.py --trace stress-sprites-churn-vulkan` (a macos-profile build) or by the allocation cases of StressSpritesTest there. The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--churn", "100", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--churn", "100", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-mix-vulkan",
      "about": "A field that breaks batches: 20000 objects of which about 13 in 16 are sprites and the rest texts, hexagons and particle emitters, over 4 node layers (--mix, tools/stress/src/Stress/CLAUDE.md, Loads), 300 frames after 90 of warm-up (the emitters fill their pools in the first second of game time) in a hidden window with the present uncapped, a run of about 4 s; skipped where the backend or a display is missing. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 4 to 6: work_ms_p50 6.00 to 6.40, cpu_ms_p50 6.55 to 6.96, update 0.25 to 0.35, draw 3.32 to 3.60, submit 2.33 to 2.56, present 0.49 to 0.52, gpu_ms_p50 1.30 to 1.31 ms (all taken with every geometry draw made at once, outside submit); 6073 draw calls and 21236 primitives (the plain 20000 sprites: work 0.78 to 0.82 ms, 82 draw calls). The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--mix", "--frames", "300", "--warmup", "90", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--mix", "--frames", "300", "--warmup", "90", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "present_ms_p50": {"source": "json", "key": "presentMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-sdl-gpu-api",
      "about": "stress-sprites-vulkan on the SDL GPU API (Metal on macOS), the same load and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing. On a Mac16,7 (M4 Pro), macos-release, medians of five runs alternated with the Vulkan one at load average 6 to 7: work_ms_p50 0.25, cpu_ms_p50 0.35 ms, 23 draw calls (Vulkan 0.26 and 0.45)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-sdl-gpu-api-500k",
      "about": "stress-sprites-vulkan-500k on the SDL GPU API (Metal on macOS), the same load and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing. On a Mac16,7 (M4 Pro), macos-release, medians of five runs alternated with the Vulkan one at load average 5 to 7: work_ms_p50 23.7, cpu_ms_p50 23.8, update 4.6, draw 16.8, submit 2.3, present 0.04, wait 0.02 ms, 1957 draw calls (Vulkan work 23.4, submit 2.5). The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "present_ms_p50": {"source": "json", "key": "presentMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "wait_ms_p50": {"source": "json", "key": "waitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-world-sdl-gpu-api",
      "about": "stress-sprites-world-vulkan on the SDL GPU API (Metal on macOS), the same load and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing. On a Mac16,7 (M4 Pro), macos-release, medians of five runs alternated with the Vulkan one at load average 4 to 5: work_ms_p50 12.9, update 4.6, draw 6.3, submit 2.0 ms, 34783 primitives, 1957 draw calls (Vulkan work 12.7, submit 1.9). The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "sdl-gpu-api", "--world", "4"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "500000", "--frames", "200", "--warmup", "30", "--backend", "sdl-gpu-api", "--world", "4", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-fill-sdl-gpu-api",
      "about": "stress-sprites-fill-vulkan on the SDL GPU API (Metal on macOS), the same load and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing. Without a GPU time the number to read is cpu_ms_p50, almost all of it the wait for the GPU. On a Mac16,7 (M4 Pro), macos-release, medians of five runs alternated with the Vulkan one at load average 4 to 5: cpu_ms_p50 5.41, wait 5.29, work_ms_p50 0.10 ms, 11 draw calls (Vulkan cpu 7.51). The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "2000", "--sprite-size", "512", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "2000", "--sprite-size", "512", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "wait_ms_p50": {"source": "json", "key": "waitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-churn-sdl-gpu-api",
      "about": "stress-sprites-churn-vulkan on the SDL GPU API (Metal on macOS), the same load and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing. On a Mac16,7 (M4 Pro), macos-release, medians of five runs alternated with the Vulkan one at load average 5: work_ms_p50 8.7, update 5.9, draw 2.6, submit 0.12 ms, 83 draw calls (Vulkan work 8.4). The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--churn", "100", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--churn", "100", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-mix-sdl-gpu-api",
      "about": "stress-sprites-mix-vulkan on the SDL GPU API (Metal on macOS), the same load and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing. On a Mac16,7 (M4 Pro), macos-release, medians of five runs alternated with the Vulkan one at load average 4 to 5: work_ms_p50 7.7, cpu_ms_p50 7.7, update 0.41, draw 2.2, submit 5.0 ms, 6073 draw calls (Vulkan work 6.7, cpu 7.2, submit 3.8, present 0.47). The times inform until a baseline shows their noise",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--mix", "--frames", "300", "--warmup", "90", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--count", "20000", "--mix", "--frames", "300", "--warmup", "90", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "submit_ms_p50": {"source": "json", "key": "submitMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "present_ms_p50": {"source": "json", "key": "presentMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "batch_break_texture": {"source": "json", "key": "batchBreakTexture", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_blend": {"source": "json", "key": "batchBreakBlend", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_full": {"source": "json", "key": "batchBreakFull", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_clip": {"source": "json", "key": "batchBreakClip", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_unbatched": {"source": "json", "key": "batchBreakUnbatched", "unit": "per frame", "better": "lower", "gate": false},
        "batch_break_boundary": {"source": "json", "key": "batchBreakBoundary", "unit": "per frame", "better": "lower", "gate": false},
        "geometry_upload_bytes": {"source": "json", "key": "geometryUploadBytes", "unit": "bytes/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-cubes-vulkan",
      "about": "The 3D load: BagiStress cubes on Vulkan, 5000 lit turning cubes over a floor, instances of one mesh in the shadow map and in the picture, 300 frames after 30 of warm-up in a hidden window with the present uncapped, a run of a few seconds; skipped where the backend or a display is missing. update_ms_p50 is the model matrices, draw_ms_p50 the per-instance data and the recording of the two passes, gpu_ms_p50 the GPU's time; draw_calls is exact (one into the map, the cubes and the floor apart into the picture) and so is primitives (the cubes and the floor, once per pass) (tools/stress/src/Stress/CLAUDE.md, The cubes scene)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-cubes-sdl-gpu-api",
      "about": "stress-cubes-vulkan on the SDL GPU API (Metal on macOS), the same scene and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-cubes-world-vulkan",
      "about": "stress-cubes-vulkan in a world of 8 x 8 views (--world): field and floor are 8 times wider under the same camera and light, so most of the 5000 cubes are outside what they see and are culled; primitives says what was left to draw and draw_ms_p50 what culling gains, read against stress-cubes-vulkan (tools/stress/src/Stress/CLAUDE.md, The cubes scene)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--world", "8", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--world", "8", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-cubes-world-sdl-gpu-api",
      "about": "stress-cubes-world-vulkan on the SDL GPU API (Metal on macOS), the same world and count, without a GPU time; skipped where the backend or a display is missing",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--world", "8", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "cubes", "--world", "8", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-crowd-vulkan",
      "about": "The animated crowd: BagiStress crowd on Vulkan, 5000 characters of a 20 joint figure, each a node with a ModelRendererComponent and an AnimatorComponent, a third with a layer over the upper body, over a floor with a shadow map, 300 frames after 30 of warm-up in a hidden window; skipped where the backend or a display is missing. update_ms_p50 is the clips, blends and joint matrices, draw_ms_p50 the instances, the joint block and the recording of the two passes; draw_calls is exact (the crowd and the floor, once per pass) and so is primitives (tools/stress/src/Stress/CLAUDE.md, The crowd scene)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-crowd-sdl-gpu-api",
      "about": "stress-crowd-vulkan on the SDL GPU API (Metal on macOS), the same scene and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-crowd-lod-vulkan",
      "about": "stress-crowd-vulkan with the figure's levels of detail (--lod): the same 5000 characters, the near ones whole and the farther ones in fewer boxes, none dropped, so primitives is that of the crowd and triangles says what the levels saved; choosing a level is part of draw_ms_p50 (tools/stress/src/Stress/CLAUDE.md, The crowd scene)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--lod", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--lod", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-crowd-lod-sdl-gpu-api",
      "about": "stress-crowd-lod-vulkan on the SDL GPU API (Metal on macOS), the same scene and count, without a GPU time; skipped where the backend or a display is missing",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--lod", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "crowd", "--lod", "--count", "5000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-vegetation-vulkan",
      "about": "The vegetation load: BagiStress vegetation on Vulkan, 100000 plants of grass, flowers and trees in real ModelScatterComponents, in the wind, with their levels of detail and flat pictures and a shadow map, 300 frames after 30 of warm-up in a hidden window, a run of a few seconds; skipped where the backend or a display is missing. draw_calls, primitives (the instances in view, over both passes) and texture_switches are exact. On a Mac16,7 (M4 Pro), macos-release: 338 draw calls, 170129 primitives, work_ms_p50 0.27 ms, gpu_ms_p50 7.1 to 7.5 ms (tools/stress/src/Stress/CLAUDE.md, The vegetation scene)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "vegetation", "--count", "100000", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "vegetation", "--count", "100000", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false},
        "gpu_ms_p50": {"source": "json", "key": "gpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-vegetation-sdl-gpu-api",
      "about": "stress-vegetation-vulkan on the SDL GPU API (Metal on macOS), the same scene and counts, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing. On the same machine: work_ms_p50 0.19 ms, cpu_ms_p50 3.5 to 4.4 ms",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "vegetation", "--count", "100000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "vegetation", "--count", "100000", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-terrain-vulkan",
      "about": "The terrain load: BagiStress terrain on Vulkan, 256 tiles of 32 m of seeded generated land, each a TerrainComponent with a road's strip, drawn chunk by chunk at the level of detail its distance asks for, with shadow cascades, 300 frames after 30 of warm-up in a hidden window; skipped where the backend or a display is missing. The camera stands still, so draw_calls (a chunk in view per pass) and primitives are exact (tools/stress/src/Stress/CLAUDE.md, The terrain scene)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "terrain", "--count", "256", "--frames", "300", "--warmup", "30", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "terrain", "--count", "256", "--frames", "300", "--warmup", "30", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-terrain-sdl-gpu-api",
      "about": "stress-terrain-vulkan on the SDL GPU API (Metal on macOS), the same scene and count, without a GPU time (the API has no timestamp queries); skipped where the backend or a display is missing",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "terrain", "--count", "256", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "terrain", "--count", "256", "--frames", "300", "--warmup", "30", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "frame_ms_p50": {"source": "json", "key": "frameMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-ride-vulkan",
      "about": "The long frames of a streamed world: BagiStress ride on Vulkan, a camera over a world of 1024 tiles of 256 m with a collider each, which brings and drops about 110 tiles in 1500 frames after 120 of warm-up, in a hidden window and on the real clock, since on the manual one the streaming shows every piece in the same call; skipped where the backend or a display is missing. Read work_ms_max and work_ms_p99; nothing gates, as no count of a run on the real clock is exact (tools/stress/src/Stress/CLAUDE.md, The ride scene). Before the work of terrain-open-world (2027-01-02, Apple M4 Pro, macOS, three runs beside other builds, load 9; p50 / p99 / max of work_ms): 1.81 / 17.4 / 48.2, 1.77 / 16.6 / 33.2, 1.65 / 15.2 / 49.2; 151 allocations a frame in macos-profile (a release build counts none and says 0)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "ride", "--count", "1024", "--frames", "1500", "--real-clock", "--backend", "vulkan"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "ride", "--count", "1024", "--frames", "1500", "--real-clock", "--backend", "vulkan", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "work_ms_max": {"source": "json", "key": "workMsMax", "unit": "ms", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-ride-sdl-gpu-api",
      "about": "stress-ride-vulkan on the SDL GPU API (Metal on macOS). Before the work of terrain-open-world (2027-01-02, Apple M4 Pro, macOS, three runs beside other builds, load 9; p50 / p99 / max of work_ms): 0.78 / 6.8 / 12.1, 0.82 / 8.6 / 27.0, 0.77 / 8.3 / 15.6; 98 allocations a frame in macos-profile",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "ride", "--count", "1024", "--frames", "1500", "--real-clock", "--backend", "sdl-gpu-api"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "ride", "--count", "1024", "--frames", "1500", "--real-clock", "--backend", "sdl-gpu-api", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "work_ms_max": {"source": "json", "key": "workMsMax", "unit": "ms", "better": "lower", "gate": false},
        "update_ms_p50": {"source": "json", "key": "updateMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_ms_p50": {"source": "json", "key": "drawMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "terrain-tile",
      "about": "The main-thread cost of one terrain tile that goes into a scene and is first drawn (TerrainTileCostTest), by the samples along a side of its height map, 1 m apart: a line per side, medians of 7 runs. field_ms is HeightField::FromR16, strips_ms CarveTerrainStrips of a road across the tile, meshes_ms the chunk grid, bounds and full-resolution mesh of every chunk (the CPU side only: the upload to the GPU is not in it), shape_ms the physics step that makes the shape of the collider, prepared_ms the attach and the first step of a tile that was prepared before it went in (PrepareSubtree(); no renderer, so no draw). On an Intel Core i7-13700K, Windows 11, windows-clang-release, with other loops running, two runs, ms as field / strips / meshes / shape: 129: 0.015 / 0.2 / 0.65 / 0.65; 257: 0.05 to 0.08 / 0.5 to 0.6 / 2.8 to 3.5 / 2.3 to 2.4; 513: 0.4 / 1.9 / 13.5 / 10.4; 1025: 1.7 / 6.5 to 7.4 / 50 to 57 / 42 to 49 (with every core busy a run was up to 2 times slower). gate false until a baseline shows the noise. The advice drawn from it: src/Modules/BECore/Terrain/CLAUDE.md, \"Streamed tiles\"",
      "fast": false,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=TerrainTileCostTest.DISABLED_*"],
      "metrics": {
        "257_field_ms": {"source": "regex", "pattern": "^TerrainTileCost side=257 field_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "257_strips_ms": {"source": "regex", "pattern": "^TerrainTileCost side=257 field_ms=[0-9.]+ strips_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "257_meshes_ms": {"source": "regex", "pattern": "^TerrainTileCost side=257 field_ms=[0-9.]+ strips_ms=[0-9.]+ meshes_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "257_shape_ms": {"source": "regex", "pattern": "^TerrainTileCost side=257 field_ms=[0-9.]+ strips_ms=[0-9.]+ meshes_ms=[0-9.]+ shape_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "257_prepared_ms": {"source": "regex", "pattern": "^TerrainTileCost side=257 .* prepared_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "1025_field_ms": {"source": "regex", "pattern": "^TerrainTileCost side=1025 field_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "1025_strips_ms": {"source": "regex", "pattern": "^TerrainTileCost side=1025 field_ms=[0-9.]+ strips_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "1025_meshes_ms": {"source": "regex", "pattern": "^TerrainTileCost side=1025 field_ms=[0-9.]+ strips_ms=[0-9.]+ meshes_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "1025_shape_ms": {"source": "regex", "pattern": "^TerrainTileCost side=1025 field_ms=[0-9.]+ strips_ms=[0-9.]+ meshes_ms=[0-9.]+ shape_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "1025_prepared_ms": {"source": "regex", "pattern": "^TerrainTileCost side=1025 .* prepared_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-entities",
      "about": "BagiStress entities without a window: 30000 nodes with a transform and a looping tween each, nothing drawn, 3000 frames after 120 of warm-up. On a Mac16,7 (M4 Pro), macos-release, three runs on a machine loaded by other loops: work_ms_p50 0.49 to 0.50 ms, p99 0.52 to 0.55 (with every tween restarted from onComplete, runs alternated with these: 0.51 to 0.53, p99 0.70 to 0.72)",
      "fast": true,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "entities", "--count", "30000", "--frames", "3000", "--warmup", "120"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "entities", "--count", "30000", "--frames", "3000", "--warmup", "120", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-entities-aging",
      "about": "The `entities` field as it ages (StressEntitiesAgingTest, no app loop): 100000 nodes, a frame of 1/32 s timed over the scene update and the advance of the tweens. young_ms is the median of the first 30 frames, old_ms of 60 frames after two more longest orbits of game time; old_over_young is the guard and about 1 is expected. The line's young2_ms (not a metric) is the field built again in the same process: when old_ms is above young_ms, a young2_ms back near young_ms puts the cost on the age of the field, one near old_ms on the machine or on state that outlives a field (a pool's free list). On a Mac16,7 (M4 Pro), macos-release, three runs each, alternated on a machine loaded by other loops: with every tween restarted from onComplete (engine 0165bee9e) young_ms 2.05 to 2.23, old_ms 1.87 to 2.12, old_over_young 0.91 to 0.95 (its young frames also carry the growth of the tween manager's lists); with looping tweens young_ms 1.67 to 1.74, old_ms 1.68 to 1.76, old_over_young 1.00 to 1.03. gate false until a baseline shows the noise",
      "fast": false,
      "command": ["{bin}/StressTests", "--gtest_also_run_disabled_tests", "--gtest_filter=StressEntitiesAgingTest.DISABLED_*"],
      "metrics": {
        "old_over_young": {"source": "regex", "pattern": "^EntitiesAging .* old_over_young=([0-9.]+)", "unit": "ratio", "better": "lower", "gate": false},
        "young_ms": {"source": "regex", "pattern": "^EntitiesAging .* young_ms=([0-9.]+)", "unit": "ms/frame", "better": "lower", "gate": false},
        "old_ms": {"source": "regex", "pattern": "^EntitiesAging .* old_ms=([0-9.]+)", "unit": "ms/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-ui",
      "about": "BagiStress ui without a window: a canvas of 3000 text labels in English and Russian, 3000 frames after 120 of warm-up. work_ms_p50 is about 1.7 ms of a 2.5 ms frame (the rest is the present), a run about 8 s; 5000 labels would be 2.1 ms and 10 s",
      "fast": true,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "ui", "--count", "3000", "--frames", "3000", "--warmup", "120"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "ui", "--count", "3000", "--frames", "3000", "--warmup", "120", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "primitives": {"source": "json", "key": "primitives", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_switches": {"source": "json", "key": "textureSwitches", "unit": "per frame", "better": "lower", "thresholdPercent": 0},
        "texture_upload_bytes": {"source": "json", "key": "textureUploadBytes", "unit": "bytes/frame", "better": "lower", "thresholdPercent": 0},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "editor-frame",
      "about": "The frame of a headless editor (tools/perf/editor_frames.py): the stress scene `sprites` at 500 sprites with the Viewport, the Scene Editor (the node Run selected, TransformComponent open) and File changes open, 300 frames after 120 of warm-up, on the manual clock and the software renderer, so the present (ImGui's draw data included) is outside work_ms. It needs the editor build and is skipped, never failed, where the executable has none. The numbers of its first run on this machine are not recorded here (a baseline is the owner's word); a hand run measured work_ms_p50 about 1.9 ms of a cpu_ms_p50 of about 8.6 ms. allocs_per_frame is 0 in this Release build (no ENGINE_PROFILER_ALLOC): read the allocations of the editor frame with `perf.py --trace editor-frame` (a macos-profile-editor or windows-clang-profile-editor build)",
      "fast": false,
      "preset": {"macos": "macos-release-editor", "windows": "windows-msvc-release-editor"},
      "profilePreset": {"macos": "macos-profile-editor", "windows": "windows-clang-profile-editor"},
      "targets": ["BagiStress"],
      "timeoutSeconds": 300,
      "command": ["{python}", "{engine}/tools/perf/editor_frames.py", "--exe", "{bin}/BagiStress", "--frames", "300", "--warmup", "120"],
      "traceCommand": ["{python}", "{engine}/tools/perf/editor_frames.py", "--exe", "{bin}/BagiStress", "--frames", "300", "--warmup", "120", "--trace", "{trace}"],
      "metrics": {
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower"},
        "work_ms_p99": {"source": "json", "key": "workMsP99", "unit": "ms/frame", "better": "lower", "gate": false},
        "cpu_ms_p50": {"source": "json", "key": "cpuMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "draw_calls": {"source": "json", "key": "drawCalls", "unit": "per frame", "better": "lower", "gate": false},
        "allocs_per_frame": {"source": "json", "key": "allocsPerFrame", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-sprites-ramp",
      "about": "BagiStress sprites ramp: the count at which the whole CPU frame fits 16.6 ms (measure cpu: headless the software renderer draws the sprites inside its present, which work_ms leaves out, so the work measure would reach 100000 sprites at over a second a frame). About 1300 on the benchmark machine in 6 to 8 s, though one run in four stops lower on a noisy step. gate false until a baseline shows the noise of the number",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 120,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "sprites", "--ramp", "--measure", "cpu"],
      "metrics": {
        "objects_at_60fps": {"source": "json", "key": "objectsAt60fps", "unit": "objects", "better": "higher", "gate": false}
      }
    },
    {
      "name": "stress-entities-ramp",
      "about": "BagiStress entities ramp: the count at which work_ms fits 16.6 ms. On a Mac16,7 (M4 Pro), macos-release, three runs on a machine loaded by other loops: 838000 to 920000 nodes, every line verified true (with every tween restarted from onComplete, runs alternated with these: 769000 to 809000); a fixed run of 150000 nodes after 500 warm-up frames has work_ms_p50 2.6 ms. gate false until a baseline shows the noise of the number",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 180,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "entities", "--ramp"],
      "metrics": {
        "objects_at_60fps": {"source": "json", "key": "objectsAt60fps", "unit": "objects", "better": "higher", "gate": false}
      }
    },
    {
      "name": "stress-ui-ramp",
      "about": "BagiStress ui ramp: the count at which work_ms fits 16.6 ms, about 75000 labels in 9 s (the run to run spread is a few percent). gate false until a baseline shows the noise of the number",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 120,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "ui", "--ramp"],
      "metrics": {
        "objects_at_60fps": {"source": "json", "key": "objectsAt60fps", "unit": "objects", "better": "higher", "gate": false}
      }
    },
    {
      "name": "stress-physics",
      "about": "BagiStress physics without a window: 10000 balls, none asleep, in a box that is shaken (tools/stress/src/Stress/CLAUDE.md), 300 frames of one fixed step each after the scene is ready and 30 of warm-up, a run of about 5 s. step_ms_p50 is Box2D's own time of a step, work_ms_p50 the frame without the present (the engine's sync and transform writes and the draws included). On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 8, the step on 5 threads: step_ms_p50 1.20 to 1.45, work_ms_p50 3.8 to 4.1 ms, 33147 contacts, 10001 awake bodies. The times inform until a baseline shows their noise",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics-1t",
      "about": "stress-physics with the step on one thread (--physics-threads 1): against stress-physics, what splitting the step over threads gains. On a Mac16,7 (M4 Pro), macos-release, three runs alternated with those of stress-physics at load average 7 to 8: step_ms_p50 3.6 to 3.7, work_ms_p50 6.0 to 6.5 ms, the same contacts and awake bodies (the simulation is the same on any number of threads)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-threads", "1"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-threads", "1", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics-settled",
      "about": "10000 balls asleep on shelves (--physics-mode settled), what a world at rest costs: step_ms_p50 is next to nothing and work_ms_p50 the frame the engine still pays for 10000 bodies and their sprites. awake_bodies above 0 says the pile did not fall asleep before the cap. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 8, about 2 s a run: step_ms_p50 under 0.001, work_ms_p50 1.4 to 2.2 ms, 36672 contacts, 0 awake bodies",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-mode", "settled"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-mode", "settled", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics-churn",
      "about": "stress-physics with the 100 oldest balls replaced every fixed step (--churn), from the moment the scene is ready: bodies, shapes and contacts made and dropped. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 8, about 6 s a run: step_ms_p50 1.5 to 1.6, work_ms_p50 8.0 to 8.2 ms (update about 5.4 against 2.5 without churn), 33509 contacts, 10001 awake bodies. A Release build counts no allocations: that a churn frame makes none is pinned by StressPhysicsTest in macos-profile",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30", "--churn", "100"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--count", "10000", "--frames", "300", "--warmup", "30", "--churn", "100", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics-ramp",
      "about": "BagiStress physics ramp, the shaken box: the count of balls at which work_ms fits 16.6 ms; every step of the search first waits for the scene to be ready, so a run is long. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 5 to 10: 29000 to 36000 balls in 43 to 48 s, every line verified. gate false until a baseline shows the noise of the number",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 300,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics", "--ramp"],
      "metrics": {
        "objects_at_60fps": {"source": "json", "key": "objectsAt60fps", "unit": "objects", "better": "higher", "gate": false}
      }
    },
    {
      "name": "stress-physics3d",
      "about": "BagiStress physics3d without a window: 10000 spheres, none asleep, in a box on a kinematic body that is shaken (tools/stress/src/Stress/CLAUDE.md), 300 frames of one fixed step each after the scene is ready and 30 of warm-up, a run of about 11 s; Jolt's world, and the scene draws nothing without its `meshes` field. step_ms_p50 is Jolt's own time of a step, work_ms_p50 the frame without the present (the engine's sync and write-back included). On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9, the step on 5 threads: step_ms_p50 11.7 to 15.4, work_ms_p50 16.0 to 19.9 ms, 36381 contacts, 10001 awake bodies (the balls and the box). The times inform until a baseline shows their noise",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics3d-1t",
      "about": "stress-physics3d with the step on one thread (--physics-threads 1): against stress-physics3d, what splitting the step over threads gains. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9, alternated with those of stress-physics3d: step_ms_p50 35.1 to 37.9, work_ms_p50 39.4 to 42.6 ms, the same contacts and awake bodies (the simulation is the same on any number of threads: PhysicsDeterminism3DTest)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-threads", "1"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-threads", "1", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics3d-settled",
      "about": "10000 spheres asleep on shelves (--physics-mode settled), what a 3D world at rest costs: step_ms_p50 is next to nothing and work_ms_p50 the frame the engine still pays for 10000 bodies. awake_bodies above 0 says the pile did not fall asleep before the cap. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9, about 1 s a run: step_ms_p50 under 0.002, work_ms_p50 0.45 to 0.50 ms, 10000 contacts, 0 awake bodies (the ready state waits for the pile to sleep, so the run measures the rest)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-mode", "settled"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-mode", "settled", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics3d-churn",
      "about": "stress-physics3d with the 100 oldest spheres replaced every fixed step (--churn), from the moment the scene is ready: bodies, shapes and contacts made and dropped. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9, about 16 s a run: step_ms_p50 15.2 to 16.3, work_ms_p50 36.9 to 38.7 ms (about 20 ms more than without churn, which is Jolt making and removing 100 bodies a step and the engine's sync of them), 36971 contacts, 10001 awake bodies. A Release build counts no allocations: a churn step is not pinned allocation free, its price is measured by PhysicsAllocation3DTest in macos-profile",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--churn", "100"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--churn", "100", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics3d-mixed",
      "about": "stress-physics3d with spheres, boxes, capsules and hulls together (--physics-shape mixed, the shapes by a fixed table of the index): what the other narrow phases cost against the sphere's. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9: step_ms_p50 18.5 to 30.9, work_ms_p50 22.7 to 37.6 ms (the spread is the load of the machine; the lowest run is the one to read), 30793 contacts, 10001 awake bodies",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-shape", "mixed"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-shape", "mixed", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics3d-mesh",
      "about": "stress-physics3d with the floor a mesh collider on the kinematic body (--physics-floor mesh): the spheres lie on the triangles of physics_floor.glb instead of a box, so the contacts come per triangle. On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9, alternated with those of stress-physics3d: step_ms_p50 11.9 to 13.2, work_ms_p50 15.7 to 17.2 ms, 31109 contacts, 10001 awake bodies; the mesh costs next to nothing over the box floor",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-floor", "mesh"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-floor", "mesh", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics3d-hulls-churn",
      "about": "The finding of slice 3 (a runtime spawn of a model collider cooks again) as a benchmark: 10000 hulls (physics_gem.glb, --physics-shape hull) with the 100 oldest replaced every fixed step (--churn 100). Read against stress-physics3d-churn, the same churn of spheres, and against the same run without churn (the hull alone: work_ms_p50 19.2 to 20.9 ms, three runs). On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9: step_ms_p50 16.1 to 19.4, work_ms_p50 30.2 to 34.4 ms, 22236 contacts, 10001 awake bodies, so the churn adds about 13 ms to the hulls and 20 ms to the spheres: a replaced hull cooks nothing while other hulls of the model are alive (ModelShapeCache3D keeps the entry as long as a collider uses it), and hulls ask for fewer contacts. Replacing all of 100 hulls at once, with the cache holding none beyond them, costs 0.24 ms a frame against 0.22 ms for 100 spheres. These numbers decided against a keep-alive window for the cache (src/Modules/Physics/src/Physics/Jolt/CLAUDE.md, model colliders)",
      "fast": false,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-shape", "hull", "--churn", "100"],
      "traceCommand": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--count", "10000", "--frames", "300", "--warmup", "30", "--physics-shape", "hull", "--churn", "100", "--trace", "{trace}"],
      "metrics": {
        "step_ms_p50": {"source": "json", "key": "stepMsP50", "unit": "ms/step", "better": "lower", "gate": false},
        "work_ms_p50": {"source": "json", "key": "workMsP50", "unit": "ms/frame", "better": "lower", "gate": false},
        "contacts": {"source": "json", "key": "contacts", "unit": "per frame", "better": "lower", "gate": false},
        "awake_bodies": {"source": "json", "key": "awakeBodies", "unit": "per frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "stress-physics3d-ramp",
      "about": "BagiStress physics3d ramp, the shaken box of spheres: the count at which work_ms fits 16.6 ms; every step of the search first waits for the scene to be ready, so a run is long (about 27 s). On a Mac16,7 (M4 Pro), macos-release, three runs at load average 7 to 9: 3789, 7447 and 8178 spheres (the machine's other work moves the cliff a lot at this size: repeat before reading a change). gate false until a baseline shows the noise of the number",
      "fast": false,
      "repetitions": 3,
      "timeoutSeconds": 600,
      "command": ["{python}", "{engine}/tools/perf/stress_frames.py", "--exe", "{bin}/BagiStress", "--scene", "physics3d", "--ramp"],
      "metrics": {
        "objects_at_60fps": {"source": "json", "key": "objectsAt60fps", "unit": "objects", "better": "higher", "gate": false}
      }
    },
    {
      "name": "script-bridge",
      "about": "A property read, a write and a method call on one object through a Luau script, through ScriptHost by id and through get_property / set_property / call_method of the control API (ScriptBenchTest): the first two ways have to stay allocation-free for scalars (the lines carry the counts in the profile build only)",
      "fast": false,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=ScriptBenchTest.DISABLED_*"],
      "metrics": {
        "luau_read_ns": {"source": "regex", "pattern": "^ScriptBench path=luau op=read ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "luau_write_ns": {"source": "regex", "pattern": "^ScriptBench path=luau op=write ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "luau_call_ns": {"source": "regex", "pattern": "^ScriptBench path=luau op=call ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "host_read_ns": {"source": "regex", "pattern": "^ScriptBench path=host op=read ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "host_write_ns": {"source": "regex", "pattern": "^ScriptBench path=host op=write ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "host_call_ns": {"source": "regex", "pattern": "^ScriptBench path=host op=call ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "control_read_ns": {"source": "regex", "pattern": "^ScriptBench path=control op=read ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "control_write_ns": {"source": "regex", "pattern": "^ScriptBench path=control op=write ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false},
        "control_call_ns": {"source": "regex", "pattern": "^ScriptBench path=control op=call ns=([0-9.]+)", "unit": "ns/op", "better": "lower", "gate": false}
      }
    },
    {
      "name": "script-spawn",
      "about": "A node made by a script and taken out again (ScriptSpawnBenchTest): self:spawn of a node file, self:clone and node:remove in batches of 100 and 1000 among 3000 alive nodes with an updating script each, per node. A removal is what the frame that takes the nodes out costs over a frame with none (the counts in the profile build only)",
      "fast": false,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=ScriptSpawnBenchTest.DISABLED_*"],
      "metrics": {
        "spawn_ns": {"source": "regex", "pattern": "^ScriptSpawnBench op=spawn batch=1000 alive=[0-9]+ ns=([0-9]+)", "unit": "ns/node", "better": "lower", "gate": false},
        "clone_ns": {"source": "regex", "pattern": "^ScriptSpawnBench op=clone batch=1000 alive=[0-9]+ ns=([0-9]+)", "unit": "ns/node", "better": "lower", "gate": false},
        "remove_ns": {"source": "regex", "pattern": "^ScriptSpawnBench op=remove batch=1000 alive=[0-9]+ ns=([0-9]+)", "unit": "ns/node", "better": "lower", "gate": false}
      }
    },
    {
      "name": "value-get",
      "about": "The cost of a Get of a Value<T> (ValueBenchTest, int32_t and Vec3): plain is a field read in place, const and slot are the two kinds of Value, tree_field and tree_slot end a chain of three virtual reads in a field or in a slot. Slot is expected within a few percent of plain; the trees show what the virtual calls add. The formula_* lines time one formula of about five operations over two objects: int32_t `caster.attack * (100 + cast.level * 10) / 100`, Vec3 `(caster.velocity + cast.target) * cast.power - caster.velocity * 0.5`; plain is C++, tree a heap object and a virtual Eval per step (the shape of a formula held as parts), program the compiled `expr` run with `Evaluate` in the interpreter, native the same program through its generated function (`Programs/Native/CLAUDE.md`; the test switches generated code off for program and unfused), unfused the same with `CompileOptions::fuse = false`, cached a `CachedValue` read with nothing changed. The madd_* lines time `slot * k + b` alone (int32_t `caster.attack * 3 + 7`, Vec3 `caster.velocity * 2 + vec3(1, 2, 3)`): program against unfused is what the peephole gains, native against program what generated code gains (Release: the formula about 6.5 times faster than the interpreter and 2.2 times plain C++). The mask_* lines time a formula over an app's registered type (the toy 256-bit mask: `popcount(or_mask(and_mask(a.mask, shift(b.mask, East)), c.mask)) > 3` over three objects, five CallDomain instructions): mask_plain is C++ over the mask, mask_program the interpreter, mask_run `Run` called directly, mask_native the generated function (Release: plain 1.2 ns, program 27, native 12). The trigger_* lines time a script of `Values/Effects/CLAUDE.md` over one cell (a timer counted down, a flag flipped and a command emitted at zero, or a mask narrowed and another command emitted): trigger_plain is C++ writing the same cell and pushing into the same `EmitBuffer`, trigger_script is `RunEffects` (Release: plain 4.4 ns, script 46, about 10 times; each includes the copy of the prototype cell and a digest). The ratios to watch: program against plain and against tree, native against program, unfused against program, cached against program. On the machine of the loop (lowest of three, with other worker loops running at load 40 to 77, so the ratios hold better than the absolute times): the program costs about 12 to 14 times plain C++ and about 1.8 to 2.1 times the virtual tree, (a program of one fused instruction already costs about 5 ns); fusing `slot * k + b` is worth 1.37 times for int32_t, and a cached read of two levels costs about 0.19 times the program for int32_t and 0.17 for Vec3 (about 2.5 ns against 13 to 14; before the raw stamp compare 0.84 and 0.93; one loaded run). The iterations come from BE_VALUE_BENCH, set by env in the command (a run of about fifteen seconds in Release). Nothing here gates until the owner records a baseline. The list_* lines time a formula with a loop over the lists of a hand (count, any over a full loop and answered by the first element, sum, a loop in a loop) as a plain C++ loop, in the interpreter and as generated code. The derived_* lines time a Derived value read with nothing changed (one level, two levels, one source counter) against the hand-kept version compare it replaces.",
      "fast": true,
      "command": ["env", "BE_VALUE_BENCH=100000000", "{bin}/BagiEngineTests", "--gtest_filter=ValueBench*"],
      "metrics": {
        "int32_t_plain_ns": {"source": "regex", "pattern": "^ValueBench int32_t plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_const_ns": {"source": "regex", "pattern": "^ValueBench int32_t const ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_slot_ns": {"source": "regex", "pattern": "^ValueBench int32_t slot ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_tree_field_ns": {"source": "regex", "pattern": "^ValueBench int32_t tree_field ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_tree_slot_ns": {"source": "regex", "pattern": "^ValueBench int32_t tree_slot ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_formula_plain_ns": {"source": "regex", "pattern": "^ValueBench int32_t formula_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_formula_program_ns": {"source": "regex", "pattern": "^ValueBench int32_t formula_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_formula_native_ns": {"source": "regex", "pattern": "^ValueBench int32_t formula_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_formula_tree_ns": {"source": "regex", "pattern": "^ValueBench int32_t formula_tree ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "mask_plain_ns": {"source": "regex", "pattern": "^ValueBench mask_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "mask_program_ns": {"source": "regex", "pattern": "^ValueBench mask_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "mask_native_ns": {"source": "regex", "pattern": "^ValueBench mask_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_formula_unfused_ns": {"source": "regex", "pattern": "^ValueBench int32_t formula_unfused ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_formula_cached_ns": {"source": "regex", "pattern": "^ValueBench int32_t formula_cached ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_madd_plain_ns": {"source": "regex", "pattern": "^ValueBench int32_t madd_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_madd_program_ns": {"source": "regex", "pattern": "^ValueBench int32_t madd_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_madd_native_ns": {"source": "regex", "pattern": "^ValueBench int32_t madd_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_madd_unfused_ns": {"source": "regex", "pattern": "^ValueBench int32_t madd_unfused ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "trigger_plain_ns": {"source": "regex", "pattern": "^ValueBench trigger_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "trigger_script_ns": {"source": "regex", "pattern": "^ValueBench trigger_script ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "derived_hit_1_ns": {"source": "regex", "pattern": "^ValueBench derived_hit_1 ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "derived_hit_2_ns": {"source": "regex", "pattern": "^ValueBench derived_hit_2 ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "derived_hit_sources_ns": {"source": "regex", "pattern": "^ValueBench derived_hit_sources ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "derived_hand_ns": {"source": "regex", "pattern": "^ValueBench derived_hand ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_plain_ns": {"source": "regex", "pattern": "^ValueBench Vec3 plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_const_ns": {"source": "regex", "pattern": "^ValueBench Vec3 const ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_slot_ns": {"source": "regex", "pattern": "^ValueBench Vec3 slot ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_tree_field_ns": {"source": "regex", "pattern": "^ValueBench Vec3 tree_field ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_tree_slot_ns": {"source": "regex", "pattern": "^ValueBench Vec3 tree_slot ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_formula_plain_ns": {"source": "regex", "pattern": "^ValueBench Vec3 formula_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_formula_tree_ns": {"source": "regex", "pattern": "^ValueBench Vec3 formula_tree ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_formula_program_ns": {"source": "regex", "pattern": "^ValueBench Vec3 formula_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_formula_native_ns": {"source": "regex", "pattern": "^ValueBench Vec3 formula_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_formula_unfused_ns": {"source": "regex", "pattern": "^ValueBench Vec3 formula_unfused ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_formula_cached_ns": {"source": "regex", "pattern": "^ValueBench Vec3 formula_cached ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_madd_plain_ns": {"source": "regex", "pattern": "^ValueBench Vec3 madd_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_madd_program_ns": {"source": "regex", "pattern": "^ValueBench Vec3 madd_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_madd_native_ns": {"source": "regex", "pattern": "^ValueBench Vec3 madd_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "vec3_madd_unfused_ns": {"source": "regex", "pattern": "^ValueBench Vec3 madd_unfused ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_count_plain_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_count_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_count_program_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_count_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_count_native_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_count_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "bool_list_any_plain_ns": {"source": "regex", "pattern": "^ValueBench bool list_any_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "bool_list_any_program_ns": {"source": "regex", "pattern": "^ValueBench bool list_any_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "bool_list_any_native_ns": {"source": "regex", "pattern": "^ValueBench bool list_any_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "bool_list_any_early_plain_ns": {"source": "regex", "pattern": "^ValueBench bool list_any_early_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "bool_list_any_early_program_ns": {"source": "regex", "pattern": "^ValueBench bool list_any_early_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "bool_list_any_early_native_ns": {"source": "regex", "pattern": "^ValueBench bool list_any_early_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_sum_plain_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_sum_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_sum_program_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_sum_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_sum_native_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_sum_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_nested_plain_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_nested_plain ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_nested_program_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_nested_program ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false},
        "int32_t_list_nested_native_ns": {"source": "regex", "pattern": "^ValueBench int32_t list_nested_native ns_per_get=([0-9.]+)", "unit": "ns/get", "better": "lower", "gate": false}
      }
    },
    {
      "name": "websocket-handshake-scans",
      "about": "The slowest read of a request or response head of the largest allowed size, built of repeated tokens: the scan has to stay linear",
      "fast": false,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=*HandshakeCostTest.DISABLED_*"],
      "metrics": {
        "server_scan_ms": {"source": "regex", "pattern": "^HandshakeCost server_scan_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "client_scan_ms": {"source": "regex", "pattern": "^HandshakeCost client_scan_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false}
      }
    },
    {
      "name": "block-pool-cost",
      "about": "An allocate and free of one block of a ConcurrentBlockPool against new and delete, on one and on four threads (ConcurrentBlockPoolCostTest): the pool has to stay cheaper than the heap and the per-thread shards keep four threads from slowing down",
      "fast": true,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=ConcurrentBlockPoolCostTest.DISABLED_*"],
      "metrics": {
        "pooled_1t_ns": {"source": "regex", "pattern": "^ConcurrentBlockPoolCost threads=1 pooled_ns=([0-9.]+)", "unit": "ns/pair", "better": "lower", "gate": false},
        "heap_1t_ns": {"source": "regex", "pattern": "^ConcurrentBlockPoolCost threads=1 pooled_ns=[0-9.]+ heap_ns=([0-9.]+)", "unit": "ns/pair", "better": "lower", "gate": false},
        "pooled_4t_ns": {"source": "regex", "pattern": "^ConcurrentBlockPoolCost threads=4 pooled_ns=([0-9.]+)", "unit": "ns/pair", "better": "lower", "gate": false},
        "heap_4t_ns": {"source": "regex", "pattern": "^ConcurrentBlockPoolCost threads=4 pooled_ns=[0-9.]+ heap_ns=([0-9.]+)", "unit": "ns/pair", "better": "lower", "gate": false}
      }
    },
    {
      "name": "task-submit-cost",
      "about": "What one submitted task costs on every route of the task system (inline, pool, main-thread queue, delayed, a started coroutine, a nested one, a yielded one; TaskAllocationTest): allocations per task have to stay at 0 and the time per task must not grow (the bench line carries the allocations only in a build with the tracker, not in the Release one the perf set runs)",
      "fast": true,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=TaskAllocationTest.DISABLED_*"],
      "metrics": {
        "inline_submit_ns": {"source": "regex", "pattern": "^TaskAllocCost route=inline-submit ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false},
        "pool_submit_ns": {"source": "regex", "pattern": "^TaskAllocCost route=pool-submit ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false},
        "main_queue_ns": {"source": "regex", "pattern": "^TaskAllocCost route=main-queue ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false},
        "delayed_ns": {"source": "regex", "pattern": "^TaskAllocCost route=delayed ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false},
        "run_coroutine_ns": {"source": "regex", "pattern": "^TaskAllocCost route=run-coroutine ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false},
        "run_nested_ns": {"source": "regex", "pattern": "^TaskAllocCost route=run-nested ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false},
        "yield_inline_ns": {"source": "regex", "pattern": "^TaskAllocCost route=yield-inline ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false},
        "run_coroutine_4_workers_ns": {"source": "regex", "pattern": "^TaskAllocCost route=run-coroutine-4-workers ns_per_task=([0-9.e+-]+)", "unit": "ns/task", "better": "lower", "gate": false}
      }
    },
    {
      "name": "particles-parallel",
      "about": "The geometry of N particle emitters of M particles built per frame, serial against `ParallelFor` over four workers (ParticleParallelBenchTest, the flipbook and jitter maths of a looping effect). A `ParticleParallel emitters=N particles=M` line is one cell of the grid of 1, 8, 64 emitters by 64 to 4096 particles, a median over 400 frames; only three cells are metrics: 1 x 4096 (one big emitter), 8 x 1024 (the threshold) and 64 x 256 (many small ones: the bench forks every emitter, as the component never does below its threshold, so parallel is slower here by design and shows the price of a fork-join). The `ParticleParallelChunk` lines sweep the smallest chunk. The numbers set `kDefaultParallelMinParticles` (1024) and `kMinChunkParticles` (128) of ParticleEmitterComponent.cpp: on the benchmark machine parallel breaks even at 512 particles, wins by a third at 1024 and by two thirds at 4096. Watch parallel against serial in each cell, not the absolute times (they move with the load of the machine)",
      "fast": true,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=ParticleParallelBenchTest.DISABLED_*"],
      "metrics": {
        "1x4096_serial_us": {"source": "regex", "pattern": "^ParticleParallel emitters=1 particles=4096 serial_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "1x4096_parallel_us": {"source": "regex", "pattern": "^ParticleParallel emitters=1 particles=4096 serial_us=[0-9.]+ parallel_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "8x1024_serial_us": {"source": "regex", "pattern": "^ParticleParallel emitters=8 particles=1024 serial_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "8x1024_parallel_us": {"source": "regex", "pattern": "^ParticleParallel emitters=8 particles=1024 serial_us=[0-9.]+ parallel_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "64x256_serial_us": {"source": "regex", "pattern": "^ParticleParallel emitters=64 particles=256 serial_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "64x256_parallel_us": {"source": "regex", "pattern": "^ParticleParallel emitters=64 particles=256 serial_us=[0-9.]+ parallel_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false}
      }
    },
    {
      "name": "ui-web-limits",
      "about": "The web-style UI compiler on documents far over its limits (depth, nodes, a 10 MiB sheet, the cascade work, a descendant selector over a deep chain, a hostile cascade of long class attributes and selectors, a megabyte of `&` and of at-rules with no `;`, thousands of children under elements that matched every declaration): the limits have to keep hostile files cheap",
      "fast": false,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=UIWebTest.DISABLED_TheDocumentsAtTheLimitsCost"],
      "metrics": {
        "total_ms": {"source": "regex", "pattern": "^UIWebLimits total_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false}
      }
    },
    {
      "name": "asset-load",
      "about": "A TextureLibrary of 2000 sprites with names new to the pool, loaded from XML (parse and Load) and from binary (AssetLoadAllocBenchTest). Only the times of the `AssetLoad` lines are metrics; the lines also print allocs, bytes, newStrings and writeLocks (`AssetLoadReserved`: the same load after one `PoolString::Reserve` of the exact totals, the most one `PoolString::Reserve` could save), and the allocation counts need the profile preset (zero in Release). `AssetLoadWide`: 500 objects of 24 scalar fields and a nested object in both formats, where a lookup that scans the whole scope per field shows; `AssetLoadBinSource`: the sprite stream in binary copied from the caller's buffer, viewed in it and read from a file. `AssetLoadScene`: a synthetic scene of 600 groups (a few thousand nodes with components, node references) loaded from XML (parse, expansion, deserialize) and from its cooked bytes (`LoadSceneManagerFromBinary`). `AssetLoadParticles`: 100 particle emitters (a transform and an emitter each) loaded the same two ways. The lines `AssetLoadZone*` (one more load per case, phases in zones: allocations per zone, size and name) and `AssetLoadParticlesRun` (allocations of the update and the draw per frame of that scene) are not metrics",
      "fast": true,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=AssetLoadAllocBenchTest.DISABLED_*"],
      "metrics": {
        "load_xml_ms": {"source": "regex", "pattern": "^AssetLoad format=xml .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_bin_ms": {"source": "regex", "pattern": "^AssetLoad format=bin .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_wide_xml_ms": {"source": "regex", "pattern": "^AssetLoadWide format=xml .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_wide_bin_ms": {"source": "regex", "pattern": "^AssetLoadWide format=bin .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_bin_buffer_ms": {"source": "regex", "pattern": "^AssetLoadBinSource source=buffer .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_bin_view_ms": {"source": "regex", "pattern": "^AssetLoadBinSource source=view .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_bin_file_ms": {"source": "regex", "pattern": "^AssetLoadBinSource source=file .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_scene_xml_ms": {"source": "regex", "pattern": "^AssetLoadScene format=xml .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_scene_bin_ms": {"source": "regex", "pattern": "^AssetLoadScene format=bin .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_particles_xml_ms": {"source": "regex", "pattern": "^AssetLoadParticles format=xml .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "load_particles_bin_ms": {"source": "regex", "pattern": "^AssetLoadParticles format=bin .* loadMs=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false}
      }
    },
    {
      "name": "ui-box-raster",
      "about": "The skinned UI boxes of a 1920x1080 screen on the SDL software renderer (UIBoxRasterCostTest, headless window): 23 boxes (a 1200x800 panel with 12 buttons on it, three mid panels, seven tiles; vertical gradient, border, shadow, glow, highlight) drawn through UIElement::DrawBoxIn, the median Present() of 30 frames at scale 1 and 2 (the skin in UI units, the output the same). Before the cached box texture the screen cost 17.9 ms at 1x and 24.0 ms at 2x (33.5 k and 46.0 k mesh triangles, 11.2 M and 13.6 M bounding-box pixels); with it 1.6 ms and 1.7 ms as 69 blits over 2.0 M and 2.3 M pixels (`triangles` counts a blit as its two triangles). The cost is also pinned in ctest by UIBoxRasterBudgetTest (blits, blended pixels, the Full mesh), so triangles and bbox_px only show the size of a change; present_ms_1x is the gate (about 1.6 ms, runs agree within 2 %, so 10 % is a real change)",
      "fast": true,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=UIBoxRasterCostTest.DISABLED_Screen*"],
      "metrics": {
        "present_ms_1x": {"source": "regex", "pattern": "^UIBoxRasterCost part=screen scale=1 .* present_ms=([0-9.]+)", "unit": "ms", "better": "lower", "thresholdPercent": 10},
        "present_ms_2x": {"source": "regex", "pattern": "^UIBoxRasterCost part=screen scale=2 .* present_ms=([0-9.]+)", "unit": "ms", "better": "lower", "gate": false},
        "triangles": {"source": "regex", "pattern": "^UIBoxRasterCost part=screen scale=1 triangles=([0-9]+)", "unit": "triangles", "better": "lower", "gate": false},
        "bbox_px": {"source": "regex", "pattern": "^UIBoxRasterCost part=screen scale=1 triangles=[0-9]+ bbox_px=([0-9]+)", "unit": "px", "better": "lower", "gate": false}
      }
    },
    {
      "name": "item-board",
      "about": "A board with many items (ItemBoardCostTest): 144 and 1000 tiles dealt over four grid zones, a tile a quad with a shadow quad and a hidden face, run by a SceneManager and drawn into the RecordingRenderer of the tests, so a drawn frame includes the recording. Each value is a median of 201 timed runs: steady_us a frame of a resting board (update and draw), update_us its update alone, show_us a Show() of the view the board already shows, moving_us a frame while every item flies, hit_us one HitTest through the middle of an item. The walk of the zones, the placing and the hit test grow with the items, so compare the two sizes: a number that grows much faster than the count is the finding. On a Mac16,7 (M4 Pro), macos-release, five runs at load average about 175 (28 busy processes of other sessions), medians of the runs: 144 items steady 4.0, update 1.2, show 13.5, moving 9.9, hit 17.0 us; 1000 items steady 31.7, update 10.5, show 113, moving 73, hit 97 us. One run in five read some of the steady, update and show values about three times higher (it lost its core), so trust the median of the samples over the mean. Nothing gates until a baseline shows the noise",
      "fast": false,
      "command": ["{bin}/BagiEngineTests", "--gtest_also_run_disabled_tests", "--gtest_filter=ItemBoardCostTest.DISABLED_*"],
      "metrics": {
        "steady_us_144": {"source": "regex", "pattern": "^ItemBoardCost items=144 .*steady_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "update_us_144": {"source": "regex", "pattern": "^ItemBoardCost items=144 .*update_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "show_us_144": {"source": "regex", "pattern": "^ItemBoardCost items=144 .*show_us=([0-9.]+)", "unit": "us/call", "better": "lower", "gate": false},
        "moving_us_144": {"source": "regex", "pattern": "^ItemBoardCost items=144 .*moving_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "hit_us_144": {"source": "regex", "pattern": "^ItemBoardCost items=144 .*hit_us=([0-9.]+)", "unit": "us/call", "better": "lower", "gate": false},
        "steady_us_1000": {"source": "regex", "pattern": "^ItemBoardCost items=1000 .*steady_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "update_us_1000": {"source": "regex", "pattern": "^ItemBoardCost items=1000 .*update_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "show_us_1000": {"source": "regex", "pattern": "^ItemBoardCost items=1000 .*show_us=([0-9.]+)", "unit": "us/call", "better": "lower", "gate": false},
        "moving_us_1000": {"source": "regex", "pattern": "^ItemBoardCost items=1000 .*moving_us=([0-9.]+)", "unit": "us/frame", "better": "lower", "gate": false},
        "hit_us_1000": {"source": "regex", "pattern": "^ItemBoardCost items=1000 .*hit_us=([0-9.]+)", "unit": "us/call", "better": "lower", "gate": false}
      }
    },
    {
      "name": "engine-tests",
      "about": "BagiEngineTests in one process (it waits on threads and sockets, so wall time, not CPU); it runs in build/<preset>, as ctest runs it, because the tests find their files from __FILE__, which is relative to that folder",
      "group": "tests",
      "cwd": "{build}",
      "command": ["{bin}/BagiEngineTests", "--gtest_brief=1"],
      "metrics": {
        "wall_s": {"source": "wall", "unit": "s", "better": "lower"}
      }
    },
    {
      "name": "web-size",
      "about": "the size of the browser build: the bytes of BagiStress.wasm and BagiStress.data of web-release, uncompressed and exact, so only the Emscripten SDK is needed (no display, no browser); a run builds BagiStress for web-release (minutes the first time)",
      "group": "web",
      "fast": false,
      "preset": "web-release",
      "targets": ["BagiStress"],
      "repetitions": 1,
      "warmup": 0,
      "timeoutSeconds": 120,
      "requires": ["{python}", "{engine}/CI/scripts/setup_emsdk.py", "--check"],
      "command": ["{python}", "{engine}/tools/web/wasm_size/wasm_size.py", "size", "{bin}/BagiStress.wasm", "--skip-missing"],
      "metrics": {
        "wasm_bytes": {"source": "json", "key": "wasmBytes", "unit": "bytes", "better": "lower", "thresholdPercent": 1},
        "data_bytes": {"source": "json", "key": "dataBytes", "unit": "bytes", "better": "lower", "thresholdPercent": 1},
        "total_bytes": {"source": "json", "key": "totalBytes", "unit": "bytes", "better": "lower", "gate": false}
      }
    }
  ]
}
```

## Notes

- Headless, the present of the SDL software renderer is most of a frame whatever the scene draws; `work_ms` (the frame without the present) is the number that moves with scene and UI code.
- The `stress-*` benchmarks run `BagiStress` (`tools/stress/CLAUDE.md`) through `tools/perf/stress_frames.py`; the app measures itself (`work_ms` is the CPU time of a frame without the present, nearest-rank percentiles) and the ramp is a number per scene and machine (the scenes do not compare with one another). The stress scenes are the engine's frame benchmarks; the engine has no app of its own. Their baseline is the owner's word, like every other. `stress-sprites-gpu` and `stress-sprites-vulkan` run the same scene on a GPU backend in a hidden window (`--backend`, `--hidden-window`: `tools/stress/CLAUDE.md`), `stress-sprites-vulkan-500k` at a count where the frame is long enough to read its stages and GPU time (its times inform only), and the loads of the `sprites` scene have one each, their times informing only too: `stress-sprites-world-vulkan` (culling), `-fill-vulkan` (overdraw), `-churn-vulkan` (despawn and spawn) and `-mix-vulkan` (broken batches); every `-vulkan` sprite one has a `sdl-gpu-api` twin (`stress-sprites-sdl-gpu-api`, `-sdl-gpu-api-500k`, `stress-sprites-<load>-sdl-gpu-api`) with the same load and counts and no GPU time; `stress-cubes-vulkan` and `stress-cubes-sdl-gpu-api` are the 3D ones (`stress-cubes-world-*` is their culling load: `primitives` is what was left to draw, and `--no-culling` of `stress_frames.py` measures the same without it), `stress-crowd-vulkan` and `-sdl-gpu-api` the skinned and animated ones (`stress-crowd-lod-*` the same with levels of detail), `stress-vegetation-vulkan` and `-sdl-gpu-api` the scattered models in the wind; all of these skip where the backend is missing (`tools/perf/CLAUDE.md`, exit codes); a machine under load of other workers moves their cpu and frame numbers, not the counts.
- The `stress-physics*` benchmarks (the scenes `physics`, Box2D, and `physics3d`, Jolt) inform only until a baseline shows their noise: read `-1t` against `stress-physics` for what the threads of the step gain, `-settled` for a world asleep and `-churn` for bodies made and removed. The `stress-physics3d-*` ones read the same way against `stress-physics3d`, and `-mixed` (all four shapes) and `-mesh` (a mesh floor) are read against it too; `-hulls-churn` is read against `-churn` (the same churn of spheres), the gap showing what a replaced model collider costs (the hull cooks nothing while another of its model lives). The 3D ramp is noisy at its size: repeat it before reading a change.
- **Exact counts gate at 0 %:** `draw_calls`, `primitives`, `texture_switches` and `texture_upload_bytes` of the benchmarks of the `sprites`, `ui`, `entities`, `cubes`, `crowd`, `vegetation` and `terrain` scenes (the ramps and `editor-frame` aside) are what the renderer was asked to do on the manual clock, so any change of one is a change of the scene, of the engine's draws or of the batcher: no repeat with more runs makes it noise, and a change on purpose becomes the baseline on the owner's word. `batch_break_<reason>` and `geometry_upload_bytes` of the GPU benchmarks inform: they say why a gated count moved (`.claude/skills/perf-render/SKILL.md`).
- `value-get` has a line per case and type (`ValueBench <type> <case> ns_per_get=<x>`: `plain`, `const`, `slot`, `tree_field`, `tree_slot`, then `formula_plain`, `formula_tree`, `formula_program`, `formula_native`, `formula_run` (printed, not in the set: `Run` without the look for a bound function), `formula_unfused`, `formula_cached` and `madd_plain`, `madd_program`, `madd_native`, `madd_unfused`; the `Vec3` `madd` program is fused like the numbers), then `ValueBench mask_<case>` with no type (`mask_plain`, `mask_program`, `mask_run` (printed, not in the set), `mask_native`), then `ValueBench derived_hit_1`, `derived_hit_2`, `derived_hit_sources` and `derived_hand` (a `Derived` hit over one level, two levels and one source counter against the hand-kept compare, no type), then `ValueBench trigger_plain` and `trigger_script` (a script of a cell over `RunEffects` against C++, no type), then `ValueBench int32_t list_<op>_<case>` and `ValueBench bool list_<op>_<case>` (`list_count`, `list_any`, `list_any_early`, `list_sum` and `list_nested`, each as `_plain`, `_program` and `_native`: a formula with a loop over a hand's lists against a C++ loop). Nothing in it gates. Only the ratios of one run mean anything, and a loaded machine (other worker loops) moves every one: take the lowest of several runs.
- **Three groups:** a benchmark without `group` is in `perf`, the frames and the engine's code, run after every larger change (`/perf`); `group: "tests"` is the time of the tests, run more rarely (`/perf tests`, `perf.py --group tests`); `group: "web"` is the size of the browser build (own preset, skipped without the Emscripten SDK, never in plain `/perf`; a growth is read with `wasm_size.py compare` of the two builds). `--group all` runs all three, `--only` picks by name across them.
- `web-size` metrics are exact byte counts of the files on disk; they gate at 1 % because any source change moves them and a byte-exact gate would flag every commit; `total_bytes` informs, as a growth of either part would give two verdicts for one cause.
- The set's presets are per platform, from the rows "release measure" and "profile" of `.claude/rules/build-project.md`, "Presets by purpose"; a baseline is per machine, so the two OSes never compare.
- `editor-frame` names its own `preset` (`macos-release-editor`; on Windows `windows-msvc-release-editor`, the only Release build with the editor there), so a run that selects it builds the editor too (a full editor build the first time), which is why it is not `fast`; its baseline is the owner's word like every other.
- The sentinel (`todo-merge`): `ask`. Its commands: the fast run `python3 <engine>/tools/perf/perf.py --fast --json <scratchpad>/sentinel-<branch-id>.json` after the preflight of `.claude/skills/perf/SKILL.md` step 1; the repeat of the regressed ones `--only <names> --repetitions 10 --no-build`; the investigate command an entry ends with: `/perf-investigate <benchmark>`. A report whose baseline is unavailable (`baselineError`: no store) compared nothing: say that, never "no regression". Exit 1 of `perf.py` with a non-empty `failed` map in this run's `--json` is no stop: show the `FAILED` lines and still read the verdicts, a regressed one as for exit 3 (`.claude/skills/perf/SKILL.md` step 2).
