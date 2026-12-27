#pragma once

#include <BECore/Board/ItemPlacement.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <cstdint>

namespace BECore {

    /// What a zone is asked about one slot
    struct ItemSlotQuery {
        int32_t index = 0;  ///< of the slot, from 0
        int32_t count = 0;  ///< the highest index among the items of the zone plus one, so a free slot below it keeps its place
        Vec2 area;          ///< the size of the RectComponent of the zone's node; a side that is zero is unbounded
        Vec2 itemSize;      ///< of the box of the root of the item's prefab
    };

    /**
     * @brief The layout of the items of one zone, in the box space of the node that holds it. A game derives a layout of its own from this class
     *
     * PlaceSlot() answers from the query, the fields and the zone's own run-time state alone, and allocates nothing. Whoever keeps an answer asks again when
     * the query or the layout version changed. A turn or a scale of the zone's node is no part of the answer: whoever places the item composes it.
     */
    class ItemZoneComponent : public IComponent {
        BE_CLASS(ItemZoneComponent, ICON = frame, CATEGORY = logic)
    public:
        /// The most items a preview shows in one zone: the count is a file's to write
        static constexpr int32_t kMaxPreviewCount = 512;

        ItemZoneComponent() = default;
        ~ItemZoneComponent() override = default;

        /// Safe for any @p query, a negative index and sizes that are no numbers included (Sanitized())
        BE_CPP_ONLY("a call carries no ItemSlotQuery") [[nodiscard]] virtual ItemPlacement PlaceSlot(const ItemSlotQuery& query) const = 0;

        /**
         * @brief How many slots of the zone, counted from 0, a pointer may hit: those of its items and those an item could be put into. By default one
         * above the items, the next free one
         *
         * The `count` of @p query is the highest index among the items of the zone plus one, zero with none; its `index` says nothing. Takes any
         * input, as PlaceSlot() does; whoever walks the slots holds the answer within a limit of its own.
         */
        BE_CPP_ONLY("a call carries no ItemSlotQuery") [[nodiscard]] virtual int32_t CountSlots(const ItemSlotQuery& query) const;

        /// The size every slot has; a side that is zero leaves the item its own
        BE_CPP_ONLY("engine: the drop slots of a board") [[nodiscard]] Vec2 GetSlotSize() const;

        /// Moves whenever the answers of PlaceSlot() may differ for the same query
        BE_CPP_ONLY("engine: the board tells a changed layout by it") [[nodiscard]] uint32_t GetLayoutVersion() const {
            return _layoutVersion;
        }

        /// For a layout whose answers follow its own run-time state: call it when that state changed. The setters and a write of a field from outside call it
        BE_CPP_ONLY("engine: a zone layout whose own state changed") void Invalidate() {
            ++_layoutVersion;
        }

        /// How many items the editor shows in the zone while scenes are edited (SyncBoardPreviews()), from 0 to kMaxPreviewCount; a game sees none of them
        BE_CPP_ONLY("engine: the preview of a board while scenes are edited") [[nodiscard]] int32_t GetPreviewCount() const;

        /// The face of the items of the preview (BoardViewItem::face)
        BE_CPP_ONLY("a script reads the field previewFace") [[nodiscard]] PoolString GetPreviewFace() const {
            return _previewFace;
        }

        /// The node file of the items of the preview; empty: the board's
        BE_CPP_ONLY("a script reads the field previewPrefab") [[nodiscard]] PoolString GetPreviewPrefab() const {
            return _previewPrefab;
        }

        /// The size of a slot, which the item is scaled to; a side that is zero leaves the item its own
        BE_CPP_ONLY("a script writes the fields slotWidth, slotHeight") void SetSlotSize(Vec2 size);
        /// The room between two neighbouring slots, where the layout has neighbours side by side; negative: they overlap
        BE_CPP_ONLY("a script writes the fields gapX, gapY") void SetGap(Vec2 gap);

        void OnPropertyWritten(StringView /*field*/) override {
            Invalidate();
        }
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }
        /// The items of the zone are placed by it, so there is no state without it to switch to
        bool CanBeDisabled() const override {
            return false;
        }

    protected:
        /// @p query with numbers a layout can count with: an index from 0, a count above the index, sizes that are finite and not negative
        [[nodiscard]] static ItemSlotQuery Sanitized(const ItemSlotQuery& query);

        /// @p value, or zero for one that is not finite: what a field read from a file goes through
        [[nodiscard]] static float FiniteOrZero(float value);

        /// The room a slot of this zone takes for an item of @p itemSize
        [[nodiscard]] Vec2 ResolveSlotSize(Vec2 itemSize) const;

        [[nodiscard]] Vec2 GetGap() const;

        /// The placement of the item of a sanitized @p query with its centre at @p centre, scaled from its own size to the slot size, drawn in the order of the slots
        [[nodiscard]] ItemPlacement MakePlacement(const ItemSlotQuery& query, const Vec3& centre) const;

    private:
        BE_REFLECT_FIELD float _slotWidth = 0.0f;
        BE_REFLECT_FIELD float _slotHeight = 0.0f;
        BE_REFLECT_FIELD float _gapX = 0.0f;
        BE_REFLECT_FIELD float _gapY = 0.0f;
        BE_REFLECT_FIELD int32_t _previewCount = 0;
        BE_REFLECT_FIELD PoolString _previewFace;
        BE_REFLECT_FIELD PoolString _previewPrefab;
        uint32_t _layoutVersion = 0;
    };

}  // namespace BECore
