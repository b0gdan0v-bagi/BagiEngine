#include "RopeHandles.h"

#include <BECore/Math/Vec4.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/Rope/PhysicsRopes3D.h>
#include <cmath>

namespace BECore {

    namespace {

        /// The camera of the 3D pass of a scene and where its picture lands on the last draw
        struct RopeView {
            SceneNode* root = nullptr;
            Camera3D camera;
            Vec2 output;  // in pixels
            ViewTransform view;
        };

        /// The point an end is held at, in the space the `offset` of its pin is given in
        struct RopePinPlace {
            PhysicsRopeSpace3D space;
            Vec3 point;          // in scene units
            float depth = 0.0f;  // along the view
        };

        Optional<RopeView> FindRopeView(const RopeComponent& component) {
            Scene* const scene = component.GetNode().TryGetScene();
            if (scene == nullptr || FindWorldKind(scene) == PhysicsWorldKind::TwoD) {
                return {};
            }
            const SceneSpatialSystem* const spatial = scene->FindSystem<SceneSpatialSystem>();
            const Optional<Camera3D> camera = spatial != nullptr ? spatial->FindViewCamera() : Optional<Camera3D>{};
            const Vec2 output = scene->GetDrawOutputSize();
            if (!camera || !(output.x > 0.0f && output.y > 0.0f)) {
                return {};
            }
            return RopeView{&scene->GetRootNode(), *camera, output, scene->GetViewTransform()};
        }

        /// Where the pin of @p end holds with @p offset in place of its own; empty for a free end and a point the camera does not draw
        Optional<RopePinPlace> FindPinPlace(const RopeView& view, const RopeComponent& component, RopeEnd end, const Vec3& offset, String& pathBuffer) {
            const RopePin& pin = end == RopeEnd::Start ? component.GetStart() : component.GetEnd();
            if (pin.node.empty()) {
                return {};
            }
            PhysicsRopeJoint3D joint;
            const auto space = ResolveRopeSpace3D(*view.root, pin, static_cast<size_t>(end), joint, pathBuffer);
            if (!space) {
                return {};
            }
            const Vec3 local = space->joint != nullptr ? space->joint->TransformPoint(offset) : offset;
            const Vec3 point = ToVec3(space->frame.Apply(ToJolt(local)));
            const float depth = Dot(point - view.camera.position, (view.camera.target - view.camera.position).Normalized());
            if (!(depth >= view.camera.nearPlane && depth <= view.camera.farPlane)) {
                return {};
            }
            return RopePinPlace{*space, point, depth};
        }

    }  // namespace

    FixedVector<RopeHandle, kMaxRopeHandles> FindRopeHandles(const RopeComponent& component, String& pathBuffer) {
        FixedVector<RopeHandle, kMaxRopeHandles> handles;
        const Optional<RopeView> view = FindRopeView(component);
        if (!view) {
            return handles;
        }
        const Mat4 viewProjection = view->camera.ProjectionMatrix(view->output.x / view->output.y) * view->camera.ViewMatrix();
        for (const RopeEnd end : {RopeEnd::Start, RopeEnd::End}) {
            const RopePin& pin = end == RopeEnd::Start ? component.GetStart() : component.GetEnd();
            const Optional<RopePinPlace> place = FindPinPlace(*view, component, end, pin.offset, pathBuffer);
            if (!place) {
                continue;
            }
            const Vec4 clip = viewProjection * Vec4(place->point, 1.0f);
            const float x = (clip.x / clip.w + 1.0f) * 0.5f * view->output.x;
            const float y = (1.0f - clip.y / clip.w) * 0.5f * view->output.y;
            if (std::isfinite(x) && std::isfinite(y)) {
                handles.push_back({end, {view->view.ToViewX(x), view->view.ToViewY(y)}});
            }
        }
        return handles;
    }

    Optional<Vec3> DragRopeHandle(const RopeComponent& component, RopeEnd end, const Vec3& from, Vec2 point, String& pathBuffer) {
        const Optional<RopeView> view = FindRopeView(component);
        if (!view) {
            return {};
        }
        const Optional<RopePinPlace> start = FindPinPlace(*view, component, end, from, pathBuffer);
        if (!start) {
            return {};
        }
        const Vec2 pixel{point.x * view->view.scale + view->view.offsetX, point.y * view->view.scale + view->view.offsetY};
        const Vec2 ndc{2.0f * pixel.x / view->output.x - 1.0f, 1.0f - 2.0f * pixel.y / view->output.y};
        // The parameter of the ray is the view depth, so this stays in the plane of the start
        const Vec3 target = view->camera.MakeRay(ndc, view->output.x / view->output.y).PointAt(start->depth);
        Vec3 offset = ToVec3(start->space.frame.Invert(ToJolt(target)));
        if (start->space.joint != nullptr) {
            const Optional<Mat4> inverse = start->space.joint->Inverse();
            if (!inverse) {
                return {};
            }
            offset = inverse->TransformPoint(offset);
        }
        if (!(std::isfinite(offset.x) && std::isfinite(offset.y) && std::isfinite(offset.z))) {
            return {};
        }
        return offset;
    }

}  // namespace BECore
