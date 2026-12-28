# WebGPU: every screen capture leaks a copy of the picture

- Version: 1.85.11
- Entry: webgpu-capture-leak
- Date: 2026-12-27
- Bump: patch

## Changed
- WebGPU: a screen or viewport capture gives back the memory of its picture; before, every capture left a full copy in the page's heap (about 8 MB at 1920 x 1080), and a long session of captures ended the page.
