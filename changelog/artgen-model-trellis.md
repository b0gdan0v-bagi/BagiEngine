# Art generation: a local 3D model generator: TRELLIS.2 through ComfyUI on a Windows PC with an NVIDIA GPU

- Version: 0.59.7
- Entry: artgen-model-trellis
- Date: 2026-12-20
- Bump: patch

## Added
- `artgen_setup.py install --model` installs the models of the kind `model` on `windows-nvidia`: TRELLIS.2 (int8, MIT) and its image encoder DINOv3 ViT-L (DINOv3 License, its text copied beside the weights), about 8.5 GB; other platforms refuse the kind. Adapt: nothing; a game that wants local 3D models runs `install --model` on its Windows PC.
- The workflow `trellis2_model` (SDXL picture, BiRefNet background removal, TRELLIS.2 at 512, `.glb`) and the starter engine preset `model`; `artgen.py --generate model` and the health check report the kind. Adapt: nothing; a game may copy the preset into its own `artgen/presets/`.
