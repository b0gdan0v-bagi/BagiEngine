# Material: a surface as content

A material is a `*.material.xml` file: a shader, the state it is drawn with and the values of its parameters and textures. `MaterialAsset` is the file as data, `PackMaterial` lays its values out for a shader. `MaterialResource` is the file ready to draw with. A material knows no draw path.

## The file

```xml
<Material shader="Water" cull="None" blend="Alpha" depthTest="true" depthWrite="false">
  <parameters>
    <item name="tint" x="0.2" y="0.6" z="0.9" w="0.5"/>
    <item name="speed" x="0.25"/>
  </parameters>
  <textures>
    <item name="baseColor" texturePath="assets/water.png"/>
    <item name="foam" spriteId="Foam"/>
  </textures>
</Material>
```

- Every attribute of the root may be left out: `shader` empty is the engine's lit surface, `cull` is `Back`, `blend` is `Alpha`, `depthTest` and `depthWrite` are true.
- `ReadMaterialAsset` is strict: each finding carries the line of the text.

## The values

- A parameter is named by the field of the shader's material block, a texture by the shader's texture (`../Shader/CLAUDE.md`, "The interface"). The lit surface (`LitSurfaceReflection`) has `tint` (a colour), `normalScale`, `alphaCutoff` and the textures `baseColor`, `normalMap`; it also carries `metallicFactor`, `roughnessFactor`, `emissiveFactor` (linear, no colour mark), `occlusionStrength` (default 1) and `translucency` (0 to 1, the share of the sun that passes through: a leaf), which the instanced lit shaders draw with: GGX specular, an ambient specular term, emission, a metal's lack of diffuse and light from behind (`Pbr.slangh`, `Render3D/PbrShading.h` is its CPU form), and the textures `metallicRoughnessMap`, `occlusionMap` and `emissiveMap` (the first two are data textures, the third a colour one; the surface shaders read them: `rendering-module.md`, "Surface shaders").
- `x y z w` are read as far as the parameter has components. An unwritten `x y z` is 0 and `w` is 1.
- A parameter the file does not set takes the default of the shader's descriptor, else zero.
- A colour (the descriptor's `color` mark) is written as sRGB from 0 to 1, like every colour a person picks, and packed linear; alpha is not converted.
- A name the shader does not have is a finding of `PackMaterial`, and stays in the asset: changing the shader of a material and back loses no value.
- The pictures of `normalMap`, `metallicRoughnessMap` and `occlusionMap` load as data, every other slot as sRGB colour. The name decides, in any shader's material, a sprite shader's too. A file that is both gets one texture of each: the data one is cached under `DataTexturePath(file)` (`BECore/Resource/DataTexturePath.h`), which `CollectAssets` names, and is read from the picture, never from its cooked file. `weightMap` stays a colour load.
- `wrapU` / `wrapV` of a texture item say what a mesh shows past UV 0 to 1: `Clamp` (the default), `Repeat` or `Mirror`, each axis apart. Tiling is by the mesh's own UVs over the whole texture, so a road repeats along the axis its UVs run past 1 on. `Apply` gives a surface the wraps of the maps it takes, and `SetTexture` takes them for a picture given in memory. They are not read on an item with a `spriteId` (a repeat would tile the whole atlas) or by a sprite shader (2D keeps one sampler).

## The resource

`ResourceManager::Load<MaterialResource>` picks `MaterialLoader` by the whole suffix `.material.xml`. A file that does not read gives a `Failed` resource, whose `Apply` leaves a surface as it is.

- **Threads:** the loader reads and parses only, so it runs on a pool thread and a run that draws nothing compiles no shader. `Prepare()` and everything after it is main thread: the ShaderLibrary, the textures and the values.
- **Lazy:** a drawer prepares a material at its first use, `Apply` does it too. The reflection is copied, since `ShaderLibrary::Refresh` moves its own. Preparing subscribes to the shader, so the last reference of a prepared material is let go on the main thread.
- **Fallback:** a shader no layer has, or one that does not build, is the lit surface with the material's textures and its state; its parameter values were written for another block and are not read.
- **Lifetime:** `Material::asset` is a borrowed pointer, so whoever fills instances holds the resource until the draw is over.
- **One object per file:** `SetParameter` and `Reload` change what every user of the path draws.
- **Writes are free:** `SetParameter` of a prepared material allocates nothing, since packing the block makes room for what it writes.
- **Reload in place:** `Reload` hands the object a new asset (a `Failed` one becomes `Loaded`), so no holder has to load again, and a prepared one is ready when the call returns. Values and state are packed anew without asking for the shader or a texture; a finding already said is not said again. A texture it lets go stays in the resource cache, so a draw recorded this frame keeps it. What `Apply` copied onto a surface follows at the next `Apply`.
- **Shader replaced** (`../Shader/CLAUDE.md`, "Reload"): a prepared material that names the shader, one drawn as the lit surface for want of it too, takes the new block and textures within the event. Values go by name, the file's and those `SetParameter` wrote; a new name takes the shader's default, a lost one is a finding and keeps its value for a shader that has it again. A `Reload` of the asset still drops what `SetParameter` wrote.
- **Put:** `MaterialEdits::Put` applies `doc_put` to a copy of the asset: a scalar by `Set`, an item (`PutParameter`, `PutTexture`) built whole and put by `PutItem`, so the rules of the leaf writes hold for the items; a material has no list.
- **A new file** (`doc_open {create: "material"}`, `MaterialDocumentSource::Create`): a root with at most a `shader`, below `assets/`, so every value is the shader's default.
- **Who reloads:** `MaterialDocumentSource` gives an open document's resource every form the document takes, unsaved ones too, and re-reads the resource of a watched file that changed. `MaterialDocument::Preview` shows an asset there with no step of the document, as a drag in the material window does. So a material file is never evicted from the resource cache: the holders of the old object would be left with one that nothing reaches.
- **In memory:** `MaterialResource::Create` and `SetTexture` make one with no file and pictures already there.

`Apply(Material&)` fills the fields the lit surface draws from. What the surface already has is its own: a texture there wins over the material's, and the tint is multiplied. The three factors are the material's: `Apply` sets `metallic`, `roughness` and `emissive` of the surface from the file, replacing what the surface had. A shader of the material's own reads its values from its block, so `tint`, `normalScale` and `alphaCutoff` of the surface stay. `occlusionStrength` and `translucency` are the material's like the factors. One `uvRect` serves every map: it is the colour's (the first map's when nothing gives a colour or a map), and a map lying in another part of its texture is left out.

## Drawing

`Renderer3D` draws an instance whose `Material::asset` has its own pipeline (`HasOwnPipeline()`: a shader, cull `Front`, a blend that adds or multiplies, a depth test or write off) as a batch of that material, and one without that like any surface.

A decal takes of a material the lit surface's colour, normal and metallic-roughness and the `blend`, never a shader of its own (`Render3D/Decal.h`).

- **Order:** blend `Add` or `Multiply`, or depth write off, keeps the instances in list order behind the opaque ones (`KeepsListOrder()`). A see-through surface of a shader of its own needs `depthWrite="false"` for that: the renderer does not read its alpha.
- **Shadows:** the shadow map is drawn with the engine's depth shaders, so a shader that moves vertices or discards pixels casts the shadow of the plain mesh, solid even with a cutoff; without a shader of its own a static cutout casts a cut-out shadow. Cull `None` casts from both sides; cull `Front` casts, occludes the ambient light and writes its motion with the faces the picture shows.
- **Fallbacks:** a member that is missing, is no surface shader or is refused leaves the lit surface, in the material's state, with the instance's textures. A state the device refuses for the lit surface is drawn in the engine's own. Each is tried and logged once per shader and state.

## A surface shader

A family is up to four descriptors (`../Shader/CLAUDE.md`) named after the material's `shader`:

| Name | Draws | Without it |
|------|-------|------------|
| `<name>` | static meshes | the material is the lit surface |
| `<name>Shadowed` | static meshes of a scene with a shadow | `<name>`: the surface receives no shadow |
| `<name>Skinned` | skinned meshes | the engine's skinned lit shader |
| `<name>SkinnedShadowed` | skinned meshes of a scene with a shadow | `<name>Skinned`: no shadow |

Each declares what `config/shaders/Lit3D.slang` compiled the same way does, as far as it reads it:

- the `Frame` block: `FrameConstants` (`Renderer3DConstants.h`), in a `Shadowed` one `ShadowedFrameConstants`, whole; such a member draws without local lights. One that reads them declares `LitFrameConstants` whole, or without the ambient occlusion at its end (`kLitFrameBytesWithoutAmbientOcclusion`), or also without the wind before it (`kLitFrameBytesWithoutWind`), or also without the shadow's cascades before that (`kLitFrameBytesWithoutCascades`), or also without the environment and the fog before them (`kLitFrameBytesWithoutEnvironment`), or also without the camera position (`kLitFrameBytesWithoutCamera`); the scene's environment and fog (`Scene3D::environment`, `fog`) reach a family only as its shader applies them: their numbers are at the tail of the block, and the environment's texture is `environmentMap`. With a blend of two skies it holds both, so a shader reads it through `SampleEnvironment()` of `config/shaders/Environment.slangh` with `irradiance[0].w` and `irradiance[1].w` of the block, never by the plain equirectangular UV. It follows `config/shaders/LocalLights.slangh` (`InstanceData::lights` at location 12), as `Lit3D.slang` with `INSTANCED` does. `BAGI_ADD_LOCAL_LIGHTS` adds them as Lambert; `BAGI_ADD_LOCAL_LIGHTS_PBR` (behind `Pbr.slangh`) adds them with the model, and reads `InstanceData::pbr` (location 13) and the camera at the end of `LitFrameConstants` besides;
- vertex inputs at the locations of `Vertex3D` and `InstanceData`, in a `Skinned` one those of `SkinnedVertex3D` and the joint storage of `Skinning.slangh`;
- a fragment stage, which holds the colour it writes with `HoldHdr()` of `config/shaders/Finite.slangh` (`.claude/rules/rendering-module.md`, "Generic GPU interface and 3D");
- the material block, the same in every member: the values are laid out by `<name>`. Its type is `DrawConstants` (`../Shader/CLAUDE.md`);
- textures, bound by their names in any slots: `shadowMap` gets the shadow map, `environmentMap` the environment's radiance (white without one) and `ambientOcclusionMap` the frame's ambient occlusion (white where the draw takes none; read `.r` at the own pixel times `ambientOcclusion.xy` of the whole block, while `.z` is above 0, and leave a see-through pixel alone), which no material names; a name the material does not set takes the instance's `texture` for `baseColor` and the instance's own map for `normalMap`, `metallicRoughnessMap`, `occlusionMap` and `emissiveMap` (the lit surface's textures: `SurfaceTextureNames`), else white; a map the instance gave is read with the instance's wraps, a texture the material names with its item's. A shader that declares none of these names still draws.

With shadow cascades (`DirectionalShadow::cascades`) `shadowMap` is an atlas of tiles. A `Shadowed` member that reads it declares `LitFrameConstants` up to the cascades at least and calls the `ShadowShare()` of `config/shaders/Shadows.slangh` that takes the block's `cascades`; one that declares less is passed over with a warning while the light has cascades, and the member without the shadow draws.

`tests/Common/GpuMaterialCases.h` is a worked example: a surface shader with its descriptor and material, drawn by every GPU backend.

### The stock `Terrain` family

`Terrain` and `TerrainShadowed` (`Lit3D.slang` with `TERRAIN`, so they are lit, shadowed, fogged, lit by the environment and ambient-occluded as the engine's surfaces are) mix four tiled layers over a tile of ground (`../../Terrain/CLAUDE.md` has a material file). Static meshes only.

| Name | What it is |
|------|------------|
| `weightMap` | red, green and blue are the weights of layers 1 to 3 over the mesh's UVs, layer 0 takes the rest; alpha is not read. Leave it clamped |
| `layer0` to `layer3` | the layers' colours, tiled: their items take `wrapU` and `wrapV` `Repeat` |
| `repeats` | how many times each layer (`x y z w`) repeats over the UVs' 0 to 1 |
| `tint0` to `tint3` | the colour each layer is multiplied by |
| `roughness` | that of each layer |
| `detile` | for each layer the side in metres of a cell of the lattice that hides its repeat, 0 (the default): the layer is read as it is |
| `variation` | for each layer how far a slow noise over the ground makes it lighter and darker, 0 (the default) to 1 |

**Against the repeat** (`config/shaders/TerrainDetile.slangh`): both work in the scene's world XZ, so tiles agree at their border, but a detiled layer only where its `repeats` is a whole number. For the same reason an origin shift of the scene moves the cells and the noise over the ground. An unwritten `w` of a parameter the file sets is 1 ("The values"), so write all four of `detile` and `variation`. The two fill the `Draw` block to `kMaxDrawConstantsBytes`: a further parameter of the family needs a free component. A quality level with `fullTerrainDetiling="false"` (the shipped `low` and `medium`) reads a detiled layer twice instead of three times: a noise of the cell's size picks two shifts, with no mirror, and blends them (`Scene3D::fullTerrainDetiling`).

With the shadow map the family takes every numbered texture slot (`kMaxNumberedTextureSlots`), so no layer has a normal map. A sprite's part of an atlas cannot be a layer: a layer is read over its whole texture.

## A sprite shader

A sprite material's `shader` names a sprite shader directly, with no family: one that includes `config/shaders/Sprite2D.slangh` and so fits `GpuPainter2D::MakeSpritePipelineDesc`. `MaterialResource::PrepareForSprite()` is the test. A material that fails it (no shader of its own, a surface shader, a missing or broken one) leaves a sprite drawn as if it had none, with one warning.

The include gives the `Frame` block (`Draw2DConstants`: the projection; `options.x` an sRGB target, `options.y` game time in seconds), the texture `sprite` in slot 0, which is what is drawn, the vertex stage `vsMain` and the helpers `SpritePictureUv` and `SampleSpriteInside`. The shader adds:

- its material block, the type `DrawConstants`, if it has parameters;
- textures from slot 1, which the material names and which are white where it does not;
- the fragment stage `fsMain`, which takes a `SpriteVertexOutput`.

A loop over `SampleSpriteInside` is unrolled (`[ForceUnroll]`): left a loop, it samples mip level 0 in WebGL on Windows (`.claude/rules/rendering-module.md`, "GLSL ES 3.00").

Its vertex (`SpriteGpuVertex`) carries two values that stay flat over the primitive. `bounds` is the uv rect of the primitive, so a sprite of an atlas knows its own part and can leave its neighbours out. `values` is four numbers of the one sprite: what differs per sprite goes there, since a parameter of the block is the same for every user of the material. Colours are straight alpha, and a `color` parameter arrives linear.

`tests/Common/Gpu2DMaterialCases.h` is a worked example.

A sprite or a UI image takes one as its field `material` (`SpriteMaterial`): `materialPath` and `x y z w`, which the shader reads as `values`. On a sprite a clip animates one as `component/SpriteRendererComponent/material.x` with the batch whole; a UI image sits behind the canvas's element list, which no clip path reaches. Code that writes the path of a sprite calls `OnPropertyWritten("material")`; a UI image takes a written path at its next draw.

### Stock sprite materials

`assets/materials/` ships four, each over the shader of its name in `config/shaders/`. The strength of each is a parameter plus `values.x`, so one material serves every sprite and each sprite animates its own; a share is cut to 0 to 1.

| Material | Draws | Strength | Also reads |
|----------|-------|----------|------------|
| `SpriteFlash` | the picture painted over with a colour | `amount` | `color`, whose alpha scales the share |
| `SpriteGrayscale` | the picture drained of its colour, the tint included | `amount`, full as shipped: a negative `values.x` gives the colour back | |
| `SpriteDissolve` | the picture burnt away in patches of noise with a lit edge | `amount` | `scale` (noise cells across the picture), `edgeColor`, `edgeWidth` |
| `SpriteOutline` | a line around what is opaque | `width`, in texels | `color` |

The outline does not grow the sprite: it is drawn into the transparent texels inside the sprite's rect, so the picture needs a transparent margin as wide as the line.
