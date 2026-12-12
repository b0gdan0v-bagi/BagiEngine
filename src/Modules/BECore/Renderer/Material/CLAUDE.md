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

- A parameter is named by the field of the shader's material block, a texture by the shader's texture (`../Shader/CLAUDE.md`, "The interface"). The lit surface (`LitSurfaceReflection`) has `tint` (a colour), `normalScale`, `alphaCutoff` and the textures `baseColor`, `normalMap`.
- `x y z w` are read as far as the parameter has components. An unwritten `x y z` is 0 and `w` is 1.
- A parameter the file does not set takes the default of the shader's descriptor, else zero.
- A colour (the descriptor's `color` mark) is written as sRGB from 0 to 1, like every colour a person picks, and packed linear; alpha is not converted.
- A name the shader does not have is a finding of `PackMaterial`, and stays in the asset: changing the shader of a material and back loses no value.

## The resource

`ResourceManager::Load<MaterialResource>` picks `MaterialLoader` by the whole suffix `.material.xml`. A file that does not read gives a `Failed` resource, whose `Apply` leaves a surface as it is.

- **Threads:** the loader reads and parses only, so it runs on a pool thread and a run that draws nothing compiles no shader. `Prepare()` and everything after it is main thread: the ShaderLibrary, the textures and the values.
- **Lazy:** a drawer prepares a material at its first use, `Apply` does it too. The reflection is copied, since `ShaderLibrary::Refresh` moves its own.
- **Fallback:** a shader no layer has, or one that does not build, is the lit surface with the material's textures and its state; its parameter values were written for another block and are not read.
- **Lifetime:** `Material::asset` is a borrowed pointer, so whoever fills instances holds the resource until the draw is over.
- **One object per file:** `SetParameter` changes the value for every user of the path.
- **In memory:** `MaterialResource::Create` and `SetTexture` make one with no file and pictures already there.

`Apply(Material&)` fills the fields the lit surface draws from. What the surface already has is its own: a texture there wins over the material's, and the tint is multiplied. A shader of the material's own reads its values from its block, so `tint`, `normalScale` and `alphaCutoff` of the surface stay. A part of a sprite (`uvRect`) is that of `baseColor`, of `normalMap` when nothing else gives the colour.
