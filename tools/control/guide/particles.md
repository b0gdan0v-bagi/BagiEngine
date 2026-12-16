# Particles: a burst on a click

## A burst on a click
<!-- keywords: particles, burst, click, ParticleEmitterComponent, burstAction, ClickableComponent, sparks -->

A node that sprays particles when it is pressed:

- A box: `TransformComponent` (`x`, `y` are the top left corner) and `RectComponent` (`width`, `height`). The particles come out of the middle of the box, and a click hits the box.
- `ParticleEmitterComponent` with `playOnStart` false and `burstAction` set to an action name. `playOnStart` is true by default and a one-shot effect then fires once when the game starts; with false the burst the click makes is all there is.
- `ClickableComponent` on the same node with `actionName` set to the same name, spelled the same. Pressing the box emits that action and the emitter answers it with `effect.burstCount` particles. A UI button does the same: the `action` of its `UIInputClicker` is the name (the burst is still at the emitter's node, not at the button).
- A canvas drawn above the box takes the press first.

Calls: scene_add_node, scene_add_component for the three types, scene_set for `width`, `height`, `playOnStart`, `burstAction` and `actionName`. The action names are new to the pool: the editor accepts them in the Editor run mode (`status.runMode`), a play included.

The press happens in a running game: ask the person to click the box and look, as no call here sees the particles for you.

## The look of the effect
<!-- keywords: particle effect, burstCount, lifetime, looping, loop, rate, color, blend -->

The effect is the field `effect` of the emitter; describe_type("ParticleEffect") lists every member. Set them with scene_set, for example `effect.burstCount`.

- Count and time: `burstCount` particles per burst (default 24), each living `lifetimeMin` to `lifetimeMax` seconds.
- Motion: `speedMin`, `speedMax` (units per second), `direction` and `spread` in degrees (0 is right, clockwise; 360 is all around), `gravityX`, `gravityY` (positive is down).
- Shape and look: `shape` (`Point`, `Rect`, `Circle` with `shapeRadius`), `size.from` and `size.to`, `color.from` and `color.to`, `blend` (`Alpha` or `Add` for glow). Without a sprite the particles are plain squares.
- A **looping** effect is `playOnStart` true with `effect.looping` true: it emits `effect.rate` particles a second from the start, with no click.
- `effect.maxParticles` (default 256) is the pool: more are dropped.
