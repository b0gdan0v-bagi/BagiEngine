#include "ViewportShot.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialBoxes.h>
#include <BECore/UI/UIEnvironment.h>
#include <Physics/PhysicsDebugDraw.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportToolbarState.h>

namespace BECore {

    namespace {

        constexpr uint32_t kCorners = 8;
        constexpr float kNearShareOfLook = 0.01f;  // of the distance to the target, so that a close look is not clipped
        constexpr float kFarShareOfLook = 2.0f;

        /// The wire names of FramingView
        struct ViewName {
            StringView name;
            FramingView view;
        };

        constexpr ViewName kViewNames[] = {{"corner", FramingView::Corner}, {"front", FramingView::Front}, {"back", FramingView::Back},
                                           {"left", FramingView::Left},     {"right", FramingView::Right}, {"top", FramingView::Top}};

        std::unexpected<ControlError> Invalid(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        std::expected<Vec3, ControlError> ReadPoint(JsonView value, StringView key) {
            Vec3 point;
            float* const axes[] = {&point.x, &point.y, &point.z};
            size_t count = 0;
            if (value.IsArray() && value.Size() == std::size(axes)) {
                for (const JsonView item : value.Items()) {
                    const Optional<double> number = item.AsDouble();
                    if (!number || !std::isfinite(static_cast<float>(*number))) {
                        break;
                    }
                    *axes[count++] = static_cast<float>(*number);
                }
            }
            if (count != std::size(axes)) {
                return Invalid("'{}' has to be [x, y, z]"_format(key));
            }
            return point;
        }

        bool IsBelow(const IComponent& component, const SceneNode& node) {
            const SceneNode* const own = component.TryGetNode();
            return own != nullptr && (own == &node || own->IsDescendantOf(node));
        }

        template <typename TComponent>
        void AddBounds(const Vector<const TComponent*>& components, const SceneNode& node, FramingBounds& bounds) {
            for (const TComponent* component : components) {
                if (!IsBelow(*component, node) || !SceneSpatialSystem::IsShown(*component)) {
                    continue;
                }
                VisitSpatialBoxes(*component, [&bounds](const SpatialBox& box) {
                    for (uint32_t corner = 0; corner < kCorners; ++corner) {
                        const Vec3 offset{(corner & 1) != 0 ? box.halfExtents.x : -box.halfExtents.x, (corner & 2) != 0 ? box.halfExtents.y : -box.halfExtents.y,
                                          (corner & 4) != 0 ? box.halfExtents.z : -box.halfExtents.z};
                        bounds.Add(box.world.TransformPoint(box.center + offset));
                    }
                });
            }
        }

        std::expected<void, ControlError> ReadFramedNode(JsonView params, Scene& scene, ViewportShot& shot) {
            const std::expected<SceneNodeRef, ControlError> ref = RequireParamNode(params);
            if (!ref) {
                return std::unexpected(ref.error());
            }
            const std::expected<NamedSceneNode, ControlError> named = RequireSceneNode(scene, *ref);
            if (!named) {
                return std::unexpected(named.error());
            }
            const SceneNode& node = *named->node;
            const Optional<JsonView> view = FindParam(params, "view");
            if (view) {
                const Optional<String> name = GetParamString(params, "view");
                const auto found = std::find_if(std::begin(kViewNames), std::end(kViewNames), [&name](const ViewName& entry) { return name && entry.name == StringView(*name); });
                if (found == std::end(kViewNames)) {
                    return Invalid("'view' has to be corner, front, back, left, right or top");
                }
                shot.view = found->view;
            }
            if (const SceneSpatialSystem* const spatial = scene.FindSystem<SceneSpatialSystem>()) {
                AddBounds(spatial->GetRenderers(), node, shot.bounds);
                AddBounds(spatial->GetModelRenderers(), node, shot.bounds);
            }
            if (!shot.bounds.IsEmpty()) {
                return {};
            }
            if (const Optional<NodeBox> box = FindNodeBox(node)) {
                if (const Rect bounds = box->GetBounds(); bounds.w > 0.0f && bounds.h > 0.0f) {
                    if (view) {
                        return Invalid("'view' is a direction in 3D, and this node is framed by its 2D box");
                    }
                    shot.frame2D = bounds;
                    return {};
                }
            }
            return Invalid("the node has nothing to frame: no shown mesh or model below it, and no box");
        }

    }  // namespace

    std::expected<Optional<ViewportShot>, ControlError> ReadViewportShot(JsonView params) {
        const Optional<JsonView> position = FindParam(params, "position");
        const Optional<JsonView> target = FindParam(params, "target");
        const bool hasNode = FindParam(params, "node").has_value();
        ViewportShot shot;
        if (FindParam(params, "ui")) {
            const Optional<bool> ui = GetParamBool(params, "ui");
            if (!ui) {
                return Invalid("'ui' has to be true or false");
            }
            shot.hideUI = !*ui;
        }
        if (position.has_value() != target.has_value()) {
            return Invalid("'position' and 'target' go together");
        }
        if (position && hasNode) {
            return Invalid("give 'node' or 'position' with 'target', not both");
        }
        if (FindParam(params, "view") && !hasNode) {
            return Invalid("'view' is only for 'node'");
        }
        if (!position && !hasNode) {
            return shot.hideUI ? Optional<ViewportShot>(std::move(shot)) : Optional<ViewportShot>();
        }
        SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        if (scene == nullptr) {
            return std::unexpected(MakeControlError(SceneControlErrors::kNoScene, "there is no active scene"));
        }
        if (position) {
            const std::expected<Vec3, ControlError> from = ReadPoint(*position, "position");
            const std::expected<Vec3, ControlError> at = ReadPoint(*target, "target");
            if (!from || !at) {
                return std::unexpected(!from ? from.error() : at.error());
            }
            if (!((*at - *from).Length() > 0.0f)) {
                return Invalid("'position' and 'target' are the same point");
            }
            const SceneSpatialSystem* const spatial = scene->FindSystem<SceneSpatialSystem>();
            if (spatial == nullptr || !spatial->ShowsDrawable()) {
                return Invalid("the scene shows nothing 3D, so there is nothing for a 3D camera to see");
            }
            shot.look = ViewportShot::Look{*from, *at};
        } else if (const std::expected<void, ControlError> framed = ReadFramedNode(params, *scene, shot); !framed) {
            return std::unexpected(framed.error());
        }
        return Optional<ViewportShot>(std::move(shot));
    }

    Camera3D MakeShotCamera(const ViewportShot& shot, const Camera3D& base, float aspect) {
        if (!shot.look) {
            return FrameBounds(shot.bounds, FramingDirection(shot.view), base.fovYRadians, aspect, base.farPlane);
        }
        Camera3D camera = base;
        camera.position = shot.look->position;
        camera.target = shot.look->target;
        const Vec3 away = camera.position - camera.target;
        const float distance = away.Length();
        camera.up = FramingUp(away.Normalized());
        camera.nearPlane = std::min(base.nearPlane, distance * kNearShareOfLook);
        camera.farPlane = std::max(base.farPlane, distance * kFarShareOfLook);
        return camera;
    }

    void DrawViewportShot(IRenderer& renderer, ViewportCaptureSlot& slot, const IViewportToolbar& toolbar, const ViewportShotPass& pass) {
        if (!slot.GetShot()) {
            return;
        }
        const ViewportShot shot = *slot.GetShot();
        const IntrusivePtr<IRenderTarget> target = renderer.CreateRenderTarget(pass.width, pass.height);
        if (!target) {
            slot.Refuse("the renderer could not make a render target");
            return;
        }
        SceneManager& scenes = CoreManager::GetSceneManager();
        Scene* const scene = scenes.GetActiveScene();
        if (scene != nullptr) {
            Scene::ShotOverride override;
            override.frame2D = shot.frame2D;
            override.hideScreenUI = shot.hideUI;
            if (shot.Is3D()) {
                const SceneSpatialSystem* const spatial = scene->FindSystem<SceneSpatialSystem>();
                const Camera3D base = spatial != nullptr ? spatial->FindViewCamera().value_or(Camera3D{}) : Camera3D{};
                override.eye = MakeShotCamera(shot, base, static_cast<float>(pass.width) / static_cast<float>(pass.height));
                if (shot.outcome) {
                    shot.outcome->camera = override.eye;
                }
            }
            scene->SetViewOverride(toolbar.GetForcedView(scene));
            scene->SetCamera2DIgnored(pass.editingScenes);
            scene->SetShotOverride(std::move(override));
        }
        UIEnvironment& environment = CoreManager::GetUIEnvironment();
        environment.SetSafeAreaOverride(pass.safeArea);
        environment.SetTouchDeviceOverride(pass.touchDevice);
        environment.SetPixelDensityOverride(1.0f);
        bool& physicsDebugDraw = PhysicsDebugDraw::GetInstance().GetOptions().enabled;
        const bool physicsDebugDrawWanted = physicsDebugDraw;
        physicsDebugDraw = false;

        renderer.Clear(pass.clearColor);
        renderer.SetRenderTarget(target.Get());
        scenes.DrawAll();
        renderer.UnsetRenderTarget();

        physicsDebugDraw = physicsDebugDrawWanted;
        environment.SetSafeAreaOverride(std::nullopt);
        environment.SetTouchDeviceOverride(std::nullopt);
        environment.SetPixelDensityOverride(std::nullopt);
        if (scene != nullptr) {
            scene->SetShotOverride({});
            scene->SetViewOverride(std::nullopt);
            scene->SetCamera2DIgnored(false);
        }
        if (CaptureCallback onImage = slot.Take()) {
            renderer.RequestTargetCapture(target, std::move(onImage));
        }
    }

}  // namespace BECore
