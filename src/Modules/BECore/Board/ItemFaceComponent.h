#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The sprite ids of the faces of items: each pair of a prefix and a face is composed and interned once
    class ItemFaceIds {
    public:
        /// @p prefix followed by @p face; none for an empty face
        [[nodiscard]] PoolString Get(PoolString prefix, PoolString face);

    private:
        HashMap<PoolString, HashMap<PoolString, PoolString>> _ids;  // by prefix, then by face
    };

    /**
     * @brief Shows the face of an item (BoardViewItem::face): the SpriteRendererComponent of its node gets the sprite `spritePrefix + face`
     *
     * It stands on a node of an item prefab, the root included. An empty face leaves the sprite without a picture, and the board makes the node
     * invisible, so that the prefab draws the back of the item under it.
     */
    class ItemFaceComponent : public IComponent {
        BE_CLASS(ItemFaceComponent, ICON = image, CATEGORY = render)
    public:
        ItemFaceComponent() = default;
        ~ItemFaceComponent() override = default;

        /// Gives the sprite beside this component the picture of @p face. The visibility of the node is the caller's
        BE_CPP_ONLY("a call carries no ItemFaceIds") void ShowFace(PoolString face, ItemFaceIds& ids);

        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }
        /// The face of an item is what the view says, so there is nothing to switch off
        bool CanBeDisabled() const override {
            return false;
        }

    private:
        void WriteSprite(PoolString spriteId) const;

        BE_REFLECT_FIELD PoolString _spritePrefix;
        PoolString _face;  // the one shown now
    };

}  // namespace BECore
