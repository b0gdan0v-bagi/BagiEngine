# Rigging a static humanoid

A generated or stock model has no skeleton. This folder gives a humanoid one, weights the mesh to it and adds the clips `idle` and `walk`, in headless Blender with its Rigify add-on (a separate program's script, as `../blender_clean.py` is).

## What goes in

A `.glb` of a static humanoid standing in a **T or A pose**: two legs, two arms clear of the body, a head above the shoulders, the front toward **+Z**. Several meshes are fine; the size and the place do not matter. Anything else is refused with one sentence and no file: another shape (four legs, no arms, no head), arms hanging against the torso, a model lying down, facing sideways or backwards, sides that differ much, a file that already has a skeleton. Non-humanoid models are out of scope. The thresholds are the named constants of `rig_fit.py`; the fit is geometry only, so clothes that hide the legs or the neck can get a model refused or a joint misplaced.

The meshes come out in world space under the one armature; the file's other nodes and its animations are dropped (the report's `dropped`). Geometry and materials stay; images over `maxTextureSide` are scaled. Nothing is decimated: a heavy model goes through `artgen.py clean` **first**. Only level 0 of a model with levels of detail is rigged and the result has none (`model_make_lods` makes them again).

## The skeleton

```
root                               on the floor under the hips, weightless (the joint the engine takes for root motion)
  hips > spine > chest > neck > head
    chest > shoulder > upperarm > forearm > hand      .L and .R
    hips  > thigh > shin > foot > toe                 .L and .R
```

The names are those of the engine's own figures, so an app's layer masks and clips of its own work on every rigged model. No fingers and no face. It is Rigify's basic human metarig moved onto the joints of the fit; no control rig is generated, the export would drop it.

## The clips

`idle` breathes and sways with the feet planted; `walk` is one cycle of two steps in place (no root motion), the left foot forward at its start and the right at its middle. Both loop. Poses are said as directions and turns in the model's axes (`rig_clips.py`), so the rest pose does not show in them: the arms hang from a T as from an A. Only `hips` translates, and its height puts the lowest sole on the floor. No clip is sampled at export, so a channel exists only where a key was set.

## The weights

Bone heat fails on meshes that are not watertight, as generated ones often are not, so it solves a voxel remesh of all meshes together, and each vertex takes the weights of the nearest point of that proxy. A vertex that gets none follows the nearest bone and is counted (`fallbackVertices`): many of them, or a part bending with the wrong limb, is what to look for. The cut to `influencesPerVertex` is made smooth (`rig_fit.cut_weights`).

## Running it

```bash
python3 tools/artgen/artgen.py rig <in.glb> --out <out.glb> [--blender P] [--engine P] [--json]
```

It prints the joints, the clips and the engine's verdict (`artgen_blender.rig_model`; exit codes: `artgen.py`'s docstring). The export settings are the cleanup's (`../export_settings.json`). The script alone takes `--input`, `--output` and `--settings` after `--` and prints one line `ARTGEN_RIG {json}`. A **Blender MCP** session loads `blender_rig.py` by its path (`importlib.util.spec_from_file_location`) and calls `rig(input, output, settings=None)`, which removes what it made and leaves the session's scene, actions and frame rate as they were.

**Into an app:** `clean` if the model is heavy, then `rig`, then `artgen.py stock` without `--clean`. **To look at it:** copy the result into a content folder's `assets/models`, open the editor's Asset Browser, double click it and play `idle` and `walk`; how a walk looks on a real model is judged by eye only.
