#pragma once

#include <BECore/Animation/Easing.h>
#include <BECore/Math/Color.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/BlendMode.h>

namespace BECore {

    class IDeserializer;
    class ISerializer;

    /// The area a particle is born in: the center of the emitter, a disc around it, or the emitter's rect
    CORE_ENUM(ParticleShape, uint8_t, Point, Rect, Circle)

    /**
     * @brief How much the frame loop has to be awake for an effect (the contract of the render-on-demand entry).
     *
     * Interactive needs a frame all the time, FiniteEffect needs frames until the last particle died, DecorativeLoop is a looping
     * effect that only decorates (it may be drawn at a lower rate or not at all while the rest of the picture sleeps).
     */
    CORE_ENUM(ParticleFrameClass, uint8_t, Interactive, FiniteEffect, DecorativeLoop)

    /// How a flipbook picks the frame of a particle: one pass over the frames during its life, or a steady rate that wraps around
    CORE_ENUM(ParticleFlipbookMode, uint8_t, OverLife, Loop)

    namespace ParticleLimits {
        inline constexpr int32_t kMinParticles = 1;          ///< the smallest pool: an effect always has room for one
        inline constexpr int32_t kMaxParticles = 8192;       ///< the largest pool; a file or the inspector cannot ask for more
        inline constexpr float kMaxRate = 10000.0f;          ///< emitted per second, looping
        inline constexpr float kMinLifetime = 0.01f;         ///< seconds; a particle lives at least this long, so `age / lifetime` is finite
        inline constexpr float kMaxLifetime = 120.0f;        ///< seconds
        inline constexpr float kMaxSpeed = 100000.0f;        ///< scene units per second
        inline constexpr float kMaxGravity = 100000.0f;      ///< scene units per second squared, per axis (absolute value)
        inline constexpr float kMaxRadius = 100000.0f;       ///< scene units, the radius of `Circle`
        inline constexpr float kMaxSize = 100000.0f;         ///< scene units, a side of a particle
        inline constexpr float kMaxAngle = 360000.0f;        ///< degrees, an absolute value of the direction and of a rotation curve end
        inline constexpr float kFullCircle = 360.0f;         ///< degrees; the widest `spread`
        inline constexpr float kMaxJitter = 1.0f;            ///< `sizeJitter` is a fraction of the size
        inline constexpr float kMaxRotationJitter = 360.0f;  ///< degrees, either way
        inline constexpr int32_t kMaxFlipbookAxis = 64;      ///< cells per row and rows per grid of a flipbook
        inline constexpr float kMaxFlipbookFps = 1000.0f;    ///< frames per second of a looping flipbook
    }  // namespace ParticleLimits

    /// A float over the life of a particle: `from` at its birth, `to` at its end, the progress shaped by `ease`
    struct ParticleCurve {
        BE_CLASS(ParticleCurve)

        ParticleCurve() = default;
        ParticleCurve(float from_, float to_, EaseType ease_ = EaseType::Linear) : from(from_), to(to_), ease(ease_) {}

        BE_REFLECT_FIELD float from = 0.0f;
        BE_REFLECT_FIELD float to = 0.0f;
        BE_REFLECT_FIELD EaseType ease = EaseType::Linear;
    };

    /// A color over the life of a particle (straight alpha), like `ParticleCurve`
    struct ParticleColorCurve {
        BE_CLASS(ParticleColorCurve)

        BE_REFLECT_FIELD Color from{255, 255, 255, 255};
        BE_REFLECT_FIELD Color to{255, 255, 255, 0};
        BE_REFLECT_FIELD EaseType ease = EaseType::Linear;
    };

    /**
     * @brief A grid of equal frames inside the sprite's source rect, one of which a particle shows.
     *
     * The default (1 x 1) is off: the one frame is the whole source rect. Frames count row by row, left to right, from the top.
     */
    struct ParticleFlipbook {
        BE_CLASS(ParticleFlipbook)

        BE_REFLECT_FIELD int32_t columns = 1;  ///< cells across the source rect
        BE_REFLECT_FIELD int32_t rows = 1;     ///< cells down the source rect
        BE_REFLECT_FIELD int32_t frames = 0;   ///< how many cells are frames, from the first; 0 is all `columns * rows`
        BE_REFLECT_FIELD ParticleFlipbookMode mode = ParticleFlipbookMode::OverLife;
        BE_REFLECT_FIELD float fps = 12.0f;         ///< frames per second of `Loop`; `OverLife` ignores it
        BE_REFLECT_FIELD bool randomStart = false;  ///< each particle starts at a frame drawn at its birth
    };

    /**
     * @brief A particle effect as data: how many particles, where they are born, how they move and look.
     *
     * The defaults are a usable small burst. The data has no behavior of its own; `ParticleSimulation` runs it, in 2D or in 3D,
     * where a "scene unit" of a field is a unit of the world. The fields are the attributes and child elements of the file
     * (`Particles/CLAUDE.md`). `Sanitize()` makes any values safe to run.
     */
    struct ParticleEffect {
        BE_CLASS(ParticleEffect)

        // Emission
        BE_REFLECT_FIELD bool looping = false;        ///< emit `rate` per second for as long as it plays; false fires `burstCount` once at Play
        BE_REFLECT_FIELD float rate = 30.0f;          ///< per second, when looping
        BE_REFLECT_FIELD int32_t burstCount = 24;     ///< at Play when not looping; the default count of a `Burst` call
        BE_REFLECT_FIELD int32_t maxParticles = 256;  ///< the size of the pool: a full pool drops new particles
        BE_REFLECT_FIELD uint32_t seed = 1;           ///< the same seed and the same game time give the same picture

        // Life and birth place
        BE_REFLECT_FIELD float lifetimeMin = 0.4f;  ///< seconds
        BE_REFLECT_FIELD float lifetimeMax = 0.8f;  ///< seconds
        BE_REFLECT_FIELD ParticleShape shape = ParticleShape::Point;
        BE_REFLECT_FIELD float shapeRadius = 0.0f;  ///< scene units, for `Circle`

        // Motion (a position is a function of age: origin + velocity * age + gravity * age^2 / 2)
        BE_REFLECT_FIELD float speedMin = 40.0f;   ///< scene units per second
        BE_REFLECT_FIELD float speedMax = 120.0f;  ///< scene units per second
        BE_REFLECT_FIELD float direction = 0.0f;   ///< degrees, 0 is right and positive is clockwise (like `TransformComponent::SetRotationDegrees`); 2D alone
        BE_REFLECT_FIELD float spread = 360.0f;    ///< degrees, the full width of the cone around `direction` (in 3D around the emitter's +Y); 360 is all around
        BE_REFLECT_FIELD float gravityX = 0.0f;    ///< scene units per second squared; in 3D the three are a vector of the world, Y up
        BE_REFLECT_FIELD float gravityY = 0.0f;    ///< scene units per second squared, positive is down in 2D and up in 3D
        BE_REFLECT_FIELD float gravityZ = 0.0f;    ///< 3D alone

        // Look over the life
        BE_REFLECT_FIELD ParticleCurve size{8.0f, 0.0f, EaseType::Linear};      ///< a side of the square, scene units
        BE_REFLECT_FIELD float sizeJitter = 0.0f;                               ///< 0..1: the size of a particle is scaled by 1 +- this, drawn at birth
        BE_REFLECT_FIELD ParticleCurve rotation{0.0f, 0.0f, EaseType::Linear};  ///< degrees, clockwise
        BE_REFLECT_FIELD float rotationJitter = 0.0f;                           ///< degrees: the start angle of a particle is shifted by +- this, drawn at birth
        BE_REFLECT_FIELD ParticleColorCurve color;

        // Drawing
        BE_REFLECT_FIELD ParticleFlipbook flipbook;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(drawer(sprite)) PoolString spriteId;     ///< a sprite of the TextureLibrary; empty and no `texturePath` draws plain squares
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Texture)) PoolString texturePath;  ///< a texture file, used when `spriteId` is empty (the whole texture)
        BE_REFLECT_FIELD BlendMode blend = BlendMode::Alpha;
        BE_REFLECT_FIELD ParticleFrameClass frameClass = ParticleFrameClass::FiniteEffect;

        /**
         * @brief Bring every field into its range, in place.
         *
         * Not finite floats become the field's default, the others are clamped to `ParticleLimits`; a min above its max swaps with it.
         * The simulation runs on a sanitized copy, so a typo in a file or in the inspector never loops or allocates without bound; the
         * effect itself keeps what was written.
         */
        void Sanitize();

        /// A sanitized copy of this effect
        [[nodiscard]] ParticleEffect Sanitized() const;
    };

}  // namespace BECore
