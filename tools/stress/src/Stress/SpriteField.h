#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore::Stress {

    /// A rectangle of scene units from the origin: the view of the scene `StressSprites`, or the field the sprites are placed in
    struct FieldView {
        float width = 1920.0f;
        float height = 1080.0f;

        [[nodiscard]] bool operator==(const FieldView&) const = default;
    };

    inline constexpr float kSpriteMinSize = 16.0f;
    inline constexpr float kSpriteMaxSize = 48.0f;
    /// The spin of a sprite in degrees per second, either way round
    inline constexpr float kSpriteMinSpin = 30.0f;
    inline constexpr float kSpriteMaxSpin = 270.0f;
    /// An atlas is `kAtlasCellsPerSide` x `kAtlasCellsPerSide` cells of `kAtlasCellSize` pixels
    inline constexpr uint32_t kAtlasCellsPerSide = 4;
    inline constexpr uint32_t kAtlasCellSize = 32;
    /// Consecutive sprites that share a blend mode when the sprites are in runs (the way a game sorts by blend mode)
    inline constexpr uint32_t kBlendRunLength = 256;
    /// How fast the emulated camera moves along each axis, in scene units per second
    inline constexpr float kCameraSpeedX = 480.0f;
    inline constexpr float kCameraSpeedY = 270.0f;

    /// What an object of a mixed field (`--stress-mix`) is
    CORE_ENUM(MixKind, uint8_t, Sprite, Text, Shape, Particles)
    /// A mixed field gives each kind so many parts of kMixParts; the sprites take the rest
    inline constexpr uint32_t kMixParts = 16;
    inline constexpr uint32_t kMixTextParts = 1;
    inline constexpr uint32_t kMixShapeParts = 1;
    inline constexpr uint32_t kMixParticleParts = 1;
    inline constexpr uint32_t kMixSpriteParts = kMixParts - kMixTextParts - kMixShapeParts - kMixParticleParts;
    /// The node layers a mixed field is spread over
    inline constexpr uint32_t kMixLayers = 4;

    /// Where and how one sprite is drawn. Everything but the atlas and the blend mode depends on the index alone, so growing the count keeps the first sprites in place.
    struct SpritePlacement {
        float x = 0.0f;  // the top-left corner of the sprite's rect
        float y = 0.0f;
        float size = 0.0f;   // the sprite is a square of this side
        float spin = 0.0f;   // degrees per second, clockwise when positive
        uint32_t atlas = 0;  // 0..settings.atlases - 1
        Rect srcRect;        // one cell of the atlas, in its pixels
        BlendMode blend = BlendMode::Alpha;
    };

    /**
     * @brief The placement of sprite @p index of @p count, the same on every machine (an own integer hash: the standard distributions are not
     *        the same in every standard library).
     *
     * The side is `settings.load.spriteSize`, or without one a side of its own between kSpriteMinSize and kSpriteMaxSize.
     * The position keeps the whole sprite inside @p field. The atlas and the blend mode follow what a batcher sees: by default the sprites are in
     * runs, the way a game sorts by atlas: `count / atlases` consecutive sprites share an atlas and `kBlendRunLength` share a blend mode.
     * `settings.interleave` changes both on every sprite (the worst case).
     */
    SpritePlacement Place(uint32_t index, uint32_t count, const StressSettings& settings, const FieldView& field);

    /**
     * @brief Where the emulated camera is after @p seconds: the top-left corner of the view in a field of @p world x @p world views.
     *
     * Each axis goes to and fro between 0 and `world - 1` sides of @p view at its own speed, so the view never leaves the field;
     * a world of one view leaves it no room.
     */
    Vec2 CameraOffset(double seconds, uint32_t world, const FieldView& view);

    /// The kind of object @p index of a mixed field, the same on every machine; it depends on the index alone
    MixKind MixKindOf(uint32_t index);
    /// The node layer of object @p index of a mixed field, 0..kMixLayers - 1; independent of the kind, so every layer holds all kinds
    int32_t MixLayerOf(uint32_t index);

    /// How many consecutive sprites share an atlas when the sprites are in runs: `count / atlases`, at least 1
    uint32_t AtlasRunLength(uint32_t count, uint32_t atlases);

    /**
     * @brief The RGBA8 pixels (red first, rows from the top) of atlas @p atlasIndex: `cells` x `cells` cells of `cellSize` pixels.
     *
     * Every cell has a flat colour of its own, a marker inside it and translucent corners, so Alpha, Add and Multiply visibly differ and a
     * wrong `srcRect` shows. The atlases differ from each other.
     */
    Vector<uint8_t> MakeAtlasPixels(uint32_t atlasIndex, uint32_t cells, uint32_t cellSize);

}  // namespace BECore::Stress
