#include "ItemFaceComponent.h"

#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Generated/ItemFaceComponent.gen.hpp>

namespace BECore {

    namespace {

        PoolString ComposeSpriteId(PoolString prefix, PoolString face) {
            return PoolString::Intern(Format("{}{}", prefix.ToStringView(), face.ToStringView()));
        }

    }  // namespace

    PoolString ItemFaceIds::Get(PoolString prefix, PoolString face) {
        if (face.Empty()) {
            return {};
        }
        PoolString& id = _ids[prefix][face];
        if (id.Empty()) {
            id = ComposeSpriteId(prefix, face);
        }
        return id;
    }

    void ItemFaceComponent::ShowFace(PoolString face, ItemFaceIds& ids) {
        _face = face;
        WriteSprite(ids.Get(_spritePrefix, face));
    }

    void ItemFaceComponent::OnPropertyWritten(StringView /*field*/) {
        if (!_face.Empty()) {
            WriteSprite(ComposeSpriteId(_spritePrefix, _face));
        }
    }

    void ItemFaceComponent::WriteSprite(PoolString spriteId) const {
        const SceneNode* const node = TryGetNode();
        if (node == nullptr) {
            return;
        }
        const IntrusivePtr<SpriteRendererComponent> sprite = node->GetComponent<SpriteRendererComponent>();
        if (!sprite || sprite->_spriteId == spriteId) {
            return;
        }
        sprite->_spriteId = spriteId;
        // Cleared first: an id the library does not know would otherwise leave the picture of the face shown before
        sprite->_texturePath = {};
        sprite->_srcRect = {};
        sprite->ReloadTexture();
    }

}  // namespace BECore
