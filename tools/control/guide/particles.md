# Particles: a burst on a click

## A burst on a click
<!-- keywords: particles, burst, click, ParticleEmitterComponent, burstAction, ClickableComponent, sparks -->

A node that sprays particles when it is pressed:

- A box: `TransformComponent` (`x`, `y` are the top left corner) and `RectComponent` (`width`, `height`). The particles come out of the middle of the box, and a click hits the box.
- `ParticleEmitterComponent` with `playOnStart` false and `burstAction` set to an action name. `playOnStart` is true by default and a one-shot effect then fires once when the app starts; with false the burst the click makes is all there is.
- `ClickableComponent` on the same node with `actionName` set to the same name, spelled the same. Pressing the box emits that action and the emitter answers it with `effect.burstCount` particles. A UI button does the same: the `action` of its `UIInputClicker` is the name (the burst is still at the emitter's node, not at the button).
- A canvas drawn above the box takes the press first.

Calls: scene_add_node, scene_add_component for the three types, scene_set for `width`, `height`, `playOnStart`, `burstAction` and `actionName`. The action names are new to the pool: the editor accepts them in the Editor run mode (`status.runMode`), a play included.

The press happens in a running app. Where this server plays it, try it yourself: `play`, press the box with `click_at` in scene coordinates, `step` a few frames, look with `screenshot`, then `stop`. Without those tools, ask the person to click the box and look.

## The look of the effect
<!-- keywords: particle effect, burstCount, lifetime, looping, loop, rate, color, blend -->

The effect is the field `effect` of the emitter; describe_type("ParticleEffect") lists every member. Set them with scene_set, for example `effect.burstCount`.

- Count and time: `burstCount` particles per burst (default 24), each living `lifetimeMin` to `lifetimeMax` seconds.
- Motion: `speedMin`, `speedMax` (units per second), `direction` and `spread` in degrees (0 is right, clockwise; 360 is all around), `gravityX`, `gravityY` (positive is down).
- Shape and look: `shape` (`Point`, `Rect`, `Circle` with `shapeRadius`), `size.from` and `size.to`, `color.from` and `color.to`, `blend` (`Alpha` or `Add` for glow). Without a sprite the particles are plain squares.
- A **looping** effect is `playOnStart` true with `effect.looping` true: it emits `effect.rate` particles a second from the start, with no click.
- `effect.maxParticles` (default 256) is the pool: more are dropped.

## Particles in a 3D scene
<!-- keywords: 3d particles, smoke, dust, ParticleEmitter3DComponent, billboards -->

`ParticleEmitter3DComponent` plays the same `effect` in the 3D world: squares that face the camera, drawn with the meshes. It goes on a node with a `TransformComponent`, in a scene with a `Camera3DComponent`. `playOnStart` and `burstAction` are those of the 2D emitter; the click for it is a `Clickable3DComponent`.

- Lengths are world units: `speedMin`, `speedMax`, `size`, `shapeRadius`, `gravityX`, `gravityY`, `gravityZ`. Its defaults are of that scale (size 0.2, speed 0.4 to 1.2); the numbers of a 2D effect are a hundred times too large.
- `spread` is the cone around the node's +Y, so turn the node to aim it; `direction` is not read. A positive `gravityY` rises.
- `Point` is the node, `Circle` a disc across the axis, `Rect` the square of the node's local XZ sized by its scale.
- `lit` true on the component (not in the effect) puts the scene's light on the particles: smoke and dust want it, sparks and fire do not. The scene's fog covers them either way.
- A faint smoke: `looping` true, `rate` 6, `lifetimeMin` 2, `lifetimeMax` 3, `speedMin` 0.1, `speedMax` 0.2, `spread` 20, `size.from` 0.1, `size.to` 0.4, `color.from.a` 80, `color.to.a` 0, `frameClass` `DecorativeLoop`.
- The Particle Editor and its presets are for the 2D emitter; the viewport neither draws a gizmo for a 3D one nor picks it.
