#include "NodePreparation.h"

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    namespace {

        bool PrepareComponents(Scene& scene, const SceneNode& node, const Mat4& above) {
            // All are asked every time, so that they are made side by side
            bool prepared = true;
            const Mat4 world = PlaceBelow(above, node);
            for (const auto& component : node.GetComponents()) {
                prepared = component->PrepareAttach(scene, node, world) && prepared;
            }
            for (const auto& child : node.GetChildren()) {
                prepared = PrepareComponents(scene, *child, world) && prepared;
            }
            return prepared;
        }

    }  // namespace

    Mat4 PlaceBelow(const Mat4& above, const SceneNode& node) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return above;
        }
        return above * Mat4::Translation(transform->GetPosition()) * transform->GetRotation().Normalized().ToMat4() * Mat4::Scale(transform->GetScale());
    }

    bool PrepareSubtree(Scene& scene, const SceneNode& node, const Mat4& above) {
        return CoreManager::GetControlService().IsManualClock() || PrepareComponents(scene, node, above);
    }

}  // namespace BECore
