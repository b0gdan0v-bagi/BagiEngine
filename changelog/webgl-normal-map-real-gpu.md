# WebGL on Windows: normal maps are lit right

- Version: 1.80.2
- Entry: webgl-normal-map-real-gpu
- Date: 2026-12-26
- Bump: patch

## Changed
- A page of the WebGL renderer on Windows, where the browser draws through Direct3D 11, lights normal-mapped surfaces and their reflections as every other backend does. A published page needs a new deploy.
- A fragment shader of an app that takes a derivative, or samples a texture without a level, inside a loop that can be left early draws wrong on such a page: `.claude/rules/rendering-module.md`, "GLSL ES 3.00", says how to write it.
