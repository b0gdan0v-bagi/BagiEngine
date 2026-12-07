#include "SpatialBoxes.h"

#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>

namespace BECore {

    void VisitSpatialBoxes(const MeshRendererComponent& component, FunctionRef<void(const SpatialBox&)> visit) {
        const SpatialMeshKey key = component.GetMeshKey();
        if (key.HasGeometry()) {
            visit({GetSpatialWorld(component.GetNode()), {}, key.size * 0.5f, key.shape == MeshShape::Plane});
        }
    }

    void VisitSpatialBoxes(const ModelRendererComponent& component, FunctionRef<void(const SpatialBox&)> visit) {
        const IntrusivePtr<ModelResource>& model = component.GetModel();
        if (!model) {
            return;
        }
        const Mat4 world = GetSpatialWorld(component.GetNode());
        VisitPosedBounds(model->GetData(), model->GetMeshBounds(), component.GetNodeMatrices(), component.GetSkinPalettes(),
                         [&world, visit](const Mat4& pose, const ModelBounds& bounds) { visit({world * pose, (bounds.min + bounds.max) * 0.5f, (bounds.max - bounds.min) * 0.5f}); });
    }

    Optional<float> EnterSpatialBox(const SpatialBox& box, const Ray3& ray) {
        const Optional<Mat4> toBox = box.world.Inverse();
        if (!toBox) {
            return std::nullopt;
        }
        const Ray3 local{toBox->TransformPoint(ray.origin) - box.center, toBox->TransformDirection(ray.direction)};
        if (box.isOneSided) {
            // A mirroring matrix turns the winding over, so the renderer then draws the -Y side instead
            const bool isMirrored = Dot(Cross(box.world.Column(0).XYZ(), box.world.Column(1).XYZ()), box.world.Column(2).XYZ()) < 0.0f;
            const float towardFront = isMirrored ? local.direction.y : -local.direction.y;
            if (!(towardFront > 0.0f)) {
                return std::nullopt;
            }
        }
        return local.EnterBox(box.halfExtents);
    }

}  // namespace BECore
