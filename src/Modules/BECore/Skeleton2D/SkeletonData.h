#pragma once

#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class IDeserializer;
    class ISerializer;

    /// What of its parent a bone takes: the whole map, only the place, or the map without the parent's rotation or without its scale
    CORE_ENUM(SkeletonInherit, uint8_t, Normal, OnlyTranslation, NoRotation, NoScale)

    /// A region is one textured quad in the bone's space, a mesh is a list of triangles over vertices (weighted to bones or not)
    CORE_ENUM(SkeletonAttachmentKind, uint8_t, Region, Mesh)

    /// How the value goes from a key to the next one: a straight line, a step that holds until the next key, or a cubic ease
    CORE_ENUM(SkeletonCurve, uint8_t, Linear, Stepped, Bezier)

    /// What a skeleton file may hold. The validator (`SkeletonValidate.h`) refuses a file over any of these, so they bound what a loader allocates.
    namespace SkeletonLimits {
        inline constexpr uint32_t kMaxBones = 256;  ///< a phone's palette of bone maps
        inline constexpr uint32_t kMaxSlots = 512;
        inline constexpr uint32_t kMaxSkins = 64;
        inline constexpr uint32_t kMaxClips = 256;
        inline constexpr uint32_t kMaxKeys = 1u << 20;       ///< over every timeline of the file
        inline constexpr uint32_t kMaxEvents = 4096;         ///< events of one clip, which the animator reserves per track
        inline constexpr uint32_t kMaxMeshVertices = 4096;   ///< one mesh attachment
        inline constexpr uint32_t kMaxInfluences = 4;        ///< bones that move one vertex
        inline constexpr uint32_t kMaxNameBytes = 64;        ///< a name of a bone, slot, skin, clip, attachment or event, and the string of an event
        inline constexpr float kMaxDuration = 3600.0f;       ///< seconds, a clip
        inline constexpr float kMaxColorChannel = 255.0f;    ///< a colour key holds 0..255 floats
        inline constexpr float kWeightSumTolerance = 1e-3f;  ///< how far the weights of one vertex may be from adding up to 1
    }  // namespace SkeletonLimits

    /**
     * @brief One bone: its place in the tree and the setup pose, the values the bone has with no clip playing.
     *
     * Angles are degrees in the engine's 2D space (+Y down, a positive angle turns +X toward +Y, clockwise on screen). A parent comes
     * before its children in `SkeletonData::bones`.
     */
    struct SkeletonBone {
        BE_CLASS(SkeletonBone)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD int32_t parent = -1;  ///< index in `bones`, -1 for a root
        BE_REFLECT_FIELD float length = 0.0f;
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
        BE_REFLECT_FIELD float rotation = 0.0f;
        BE_REFLECT_FIELD float scaleX = 1.0f;
        BE_REFLECT_FIELD float scaleY = 1.0f;
        BE_REFLECT_FIELD float shearX = 0.0f;
        BE_REFLECT_FIELD float shearY = 0.0f;
        BE_REFLECT_FIELD SkeletonInherit inherit = SkeletonInherit::Normal;
    };

    /// A place on a bone where one attachment at a time is drawn; the order of the slots is the draw order (first is behind)
    struct SkeletonSlot {
        BE_CLASS(SkeletonSlot)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD int32_t bone = 0;                 ///< index in `bones`
        BE_REFLECT_FIELD Color color{255, 255, 255, 255};  ///< straight alpha
        BE_REFLECT_FIELD PoolString attachment;            ///< the setup attachment, empty for none
        BE_REFLECT_FIELD BlendMode blend = BlendMode::Alpha;
    };

    /// The vertex of a weighted mesh seen from one bone: its place in that bone's space and its share of the vertex
    struct SkeletonInfluence {
        BE_CLASS(SkeletonInfluence)

        BE_REFLECT_FIELD int32_t bone = 0;
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
        BE_REFLECT_FIELD float weight = 1.0f;
    };

    /**
     * @brief The picture a slot shows: a region or a mesh over a sprite of the `TextureLibrary`.
     *
     * `sprite` is a name, not a path: the sprite is resolved when the skeleton is bound for drawing (`SkeletonSpriteSet`), so the data holds no
     * file and a game may repack its atlas. A mesh has `uvs` (2 per vertex, 0..1 over the sprite's own rect) and `triangles`; its vertices are `positions` (2 per vertex, in the
     * slot bone's space) or, when `influenceCounts` is not empty, are weighted: `influenceCounts[v]` consecutive entries of `influences`
     * belong to vertex `v`, and their weights add up to 1.
     */
    struct SkeletonAttachment {
        BE_CLASS(SkeletonAttachment)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD SkeletonAttachmentKind kind = SkeletonAttachmentKind::Region;
        BE_REFLECT_FIELD PoolString sprite;
        BE_REFLECT_FIELD Color color{255, 255, 255, 255};

        // Region: a box in the slot bone's space, centred on (x, y)
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
        BE_REFLECT_FIELD float rotation = 0.0f;
        BE_REFLECT_FIELD float scaleX = 1.0f;
        BE_REFLECT_FIELD float scaleY = 1.0f;
        BE_REFLECT_FIELD float width = 0.0f;
        BE_REFLECT_FIELD float height = 0.0f;

        // Mesh
        BE_REFLECT_FIELD Vector<float> uvs;
        BE_REFLECT_FIELD Vector<int32_t> triangles;
        BE_REFLECT_FIELD Vector<float> positions;          ///< an unweighted mesh; empty for a weighted one
        BE_REFLECT_FIELD Vector<int32_t> influenceCounts;  ///< one per vertex; empty means an unweighted mesh
        BE_REFLECT_FIELD Vector<SkeletonInfluence> influences;
    };

    /// An attachment of one slot in a skin
    struct SkeletonSkinEntry {
        BE_CLASS(SkeletonSkinEntry)

        BE_REFLECT_FIELD int32_t slot = 0;  ///< index in `slots`
        BE_REFLECT_FIELD SkeletonAttachment attachment;
    };

    /// A set of attachments by slot and name. Skin 0 is the default skin; the others override it entry by entry (equipment, colour variants).
    struct SkeletonSkin {
        BE_CLASS(SkeletonSkin)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD Vector<SkeletonSkinEntry> entries;  ///< a name is used once per slot
    };

    /**
     * @brief One key of a channel: the values at `time` and the curve of the segment that starts here.
     *
     * A rotation uses `v0`; a translation, scale and shear `v0` and `v1`; a colour `v0` to `v3` as 0..255 floats. The curve is one for all
     * values of the key. (`d` would be a name the generated `Deserialize` already uses for its reader.) The bezier controls (`cx1`, `cy1`, `cx2`, `cy2`) are normalised to the segment: x over its
     * time, y over its value.
     */
    struct SkeletonKey {
        BE_CLASS(SkeletonKey)

        BE_REFLECT_FIELD float time = 0.0f;  ///< seconds
        BE_REFLECT_FIELD float v0 = 0.0f;
        BE_REFLECT_FIELD float v1 = 0.0f;
        BE_REFLECT_FIELD float v2 = 0.0f;
        BE_REFLECT_FIELD float v3 = 0.0f;
        BE_REFLECT_FIELD SkeletonCurve curve = SkeletonCurve::Linear;
        BE_REFLECT_FIELD float cx1 = 0.0f;
        BE_REFLECT_FIELD float cy1 = 0.0f;
        BE_REFLECT_FIELD float cx2 = 1.0f;
        BE_REFLECT_FIELD float cy2 = 1.0f;
    };

    /// The slot's attachment from `time` on; an empty name hides the slot
    struct SkeletonAttachmentKey {
        BE_CLASS(SkeletonAttachmentKey)

        BE_REFLECT_FIELD float time = 0.0f;
        BE_REFLECT_FIELD PoolString name;
    };

    /// The draw order from `time` on: the slot index drawn at each position; an empty list is the setup order
    struct SkeletonDrawOrderKey {
        BE_CLASS(SkeletonDrawOrderKey)

        BE_REFLECT_FIELD float time = 0.0f;
        BE_REFLECT_FIELD Vector<int32_t> order;
    };

    /// A named moment of a clip with a payload for the game
    struct SkeletonClipEvent {
        BE_CLASS(SkeletonClipEvent)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD float time = 0.0f;
        BE_REFLECT_FIELD int32_t intValue = 0;
        BE_REFLECT_FIELD float floatValue = 0.0f;
        BE_REFLECT_FIELD String stringValue;
    };

    /// The channels of one bone; a channel with no keys leaves the bone at rest in it
    struct SkeletonBoneTimeline {
        BE_CLASS(SkeletonBoneTimeline)

        BE_REFLECT_FIELD int32_t bone = 0;
        BE_REFLECT_FIELD Vector<SkeletonKey> rotate;
        BE_REFLECT_FIELD Vector<SkeletonKey> translate;
        BE_REFLECT_FIELD Vector<SkeletonKey> scale;
        BE_REFLECT_FIELD Vector<SkeletonKey> shear;
    };

    /// The channels of one slot
    struct SkeletonSlotTimeline {
        BE_CLASS(SkeletonSlotTimeline)

        BE_REFLECT_FIELD int32_t slot = 0;
        BE_REFLECT_FIELD Vector<SkeletonKey> color;
        BE_REFLECT_FIELD Vector<SkeletonAttachmentKey> attachment;
    };

    /**
     * @brief An animation: what changes over `duration` seconds.
     *
     * The values of a clip are offsets from the setup pose, so a bone with no timeline stays at rest and an importer copies values
     * without a rebase: rotate, translate and shear ADD to the setup value, scale MULTIPLIES it.
     */
    struct SkeletonClip {
        BE_CLASS(SkeletonClip)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD float duration = 0.0f;
        BE_REFLECT_FIELD Vector<SkeletonBoneTimeline> boneTimelines;
        BE_REFLECT_FIELD Vector<SkeletonSlotTimeline> slotTimelines;
        BE_REFLECT_FIELD Vector<SkeletonDrawOrderKey> drawOrder;
        BE_REFLECT_FIELD Vector<SkeletonClipEvent> events;
    };

    /**
     * @brief A 2D skeleton as data: bones, slots, skins and clips (`Skeleton2D/CLAUDE.md`).
     *
     * Plain data with no behavior; a file holds any values, so run `ValidateSkeleton` before anything indexes it. The field names are the
     * format: importers write them.
     */
    struct SkeletonData {
        BE_CLASS(SkeletonData)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD Vector<SkeletonBone> bones;
        BE_REFLECT_FIELD Vector<SkeletonSlot> slots;
        BE_REFLECT_FIELD Vector<SkeletonSkin> skins;  ///< skin 0 is the default skin and must exist
        BE_REFLECT_FIELD Vector<SkeletonClip> clips;

        /// Linear lookups by name for tools and set-up code; frame code keeps the index
        [[nodiscard]] Optional<uint32_t> FindBone(PoolString boneName) const;
        [[nodiscard]] Optional<uint32_t> FindSlot(PoolString slotName) const;
        [[nodiscard]] Optional<uint32_t> FindSkin(PoolString skinName) const;
        [[nodiscard]] Optional<uint32_t> FindClip(PoolString clipName) const;
    };

}  // namespace BECore
