# Shaders: a slangc below 2026.17 is refused with the version it needs

- Version: 0.50.1
- Entry: shader-cook-slangc-min-version
- Date: 2026-12-14
- Bump: patch

## Changed
- The shader cook and the running program ask `slangc` its version once and refuse one below 2026.17
  before any compile, naming the version found, the one needed and the SDK to install (the skinned
  shaders failed with slangc 2026.1). Adapt: install a newer Vulkan SDK / slangc where the message says.
