#include "PictureUsers.h"

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ParticleEmitter3DComponent.h>
#include <Widgets/AssetInspector/TextureAssetInspector.h>

namespace BECore {

    namespace {

        bool NamesPicture(const TextureLibrary& library, PoolString picture, PoolString spriteId, PoolString texturePath) {
            const SpriteEntry* const sprite = spriteId.Empty() ? nullptr : library.GetSprite(spriteId);
            return sprite != nullptr ? IsSpriteOfTexture(*sprite, picture) : texturePath == picture;
        }

        bool DrawsPicture(const IComponent& component, const TextureLibrary& library, PoolString picture) {
            // By the exact type, as the draw systems tell the components apart
            const StringView type = component.GetTypeMeta().typeName;
            if (type == SpriteRendererComponent::GetStaticTypeName()) {
                const auto& sprite = static_cast<const SpriteRendererComponent&>(component);
                return NamesPicture(library, picture, sprite._spriteId, sprite._texturePath);
            }
            if (type == MeshRendererComponent::GetStaticTypeName()) {
                const auto& mesh = static_cast<const MeshRendererComponent&>(component);
                const auto names = [&](const MeshRendererMaterial& material) { return NamesPicture(library, picture, material.spriteId, material.texturePath); };
                // Only a box has a face of its own
                return names(mesh._material) || (mesh._shape == MeshShape::Box && mesh._faceMaterial && names(*mesh._faceMaterial));
            }
            if (type == ParticleEmitterComponent::GetStaticTypeName() || type == ParticleEmitter3DComponent::GetStaticTypeName()) {
                const auto& emitter = static_cast<const ParticleEmitterBaseComponent&>(component);
                return NamesPicture(library, picture, emitter._effect.spriteId, emitter._effect.texturePath);
            }
            return false;
        }

    }  // namespace

    void ForEachNodeDrawingPicture(SceneNode& root, const TextureLibrary& library, PoolString picture, FunctionRef<void(SceneNode& node)> visit) {
        for (const auto& component : root.GetComponents()) {
            if (component->IsEnabled() && DrawsPicture(*component, library, picture)) {
                visit(root);
                break;
            }
        }
        for (const auto& child : root.GetChildren()) {
            ForEachNodeDrawingPicture(*child, library, picture, visit);
        }
    }

}  // namespace BECore
