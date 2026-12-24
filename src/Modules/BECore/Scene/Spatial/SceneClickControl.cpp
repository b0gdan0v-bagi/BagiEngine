#include "SceneClickControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialBoxes.h>
#include <BECore/UI/UIControl.h>
#include <Generated/SceneClickControl.gen.hpp>

namespace BECore {

    namespace {

        /// The words of `takenBy`: lower case, so not the names of a reflected enum
        struct TakenBy {
            static constexpr auto node = "node"_intern;
            static constexpr auto other = "other"_intern;
        };

        /// How far a corner point stands from the middle of its box, in half extents: short of the corner
        constexpr float kCornerReach = 0.8f;

        /// How far into its radius a corner point may stand past the flat part of a rounded box: on the shape up to 1 / sqrt(3)
        constexpr float kRoundedCornerReach = 0.5f;

        // Points of a box in units of its half extents, tried in this order: the middle and the middles of the faces (+Y, the face, first)
        constexpr Array<Vec3, 7> kMiddlePoints{{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, -1.0f, 0.0f}}};

        // Then the corners, in units of GetCornerReach()
        constexpr Array<Vec3, 8> kCornerPoints{
            {{-1.0f, 1.0f, -1.0f}, {1.0f, 1.0f, -1.0f}, {-1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f}, {-1.0f, -1.0f, 1.0f}, {1.0f, -1.0f, 1.0f}}};

        /// Where the corner points of @p box stand: drawn in from its corners, and further where a round shape takes more of them off
        Vec3 GetCornerReach(const SpatialBox& box) {
            const auto reach = [&box](float half) {
                // An ellipsoid is rounded by the whole of each half extent
                const float rounding = box.isEllipsoid ? half : box.rounding;
                return std::min(half * kCornerReach, half - rounding * (1.0f - kRoundedCornerReach));
            };
            return {reach(box.halfExtents.x), reach(box.halfExtents.y), reach(box.halfExtents.z)};
        }

        struct ProjectedPoint {
            Vec2 output;
            float depth = 0.0f;  // the view depth, as SpatialHit has it
        };

        struct ClickPoint {
            Vec2 output;
            const IUIInputHandler* target = nullptr;  // the 3D target of what is there; compared only
        };

        bool IsAtOrBelow(const SceneNode& node, const SceneNode& top) {
            for (const SceneNode* at = &node; at != nullptr; at = at->GetParent()) {
                if (at == &top) {
                    return true;
                }
            }
            return false;
        }

        /// A box of a mesh or model renderer that a click on the node may land on
        struct ClickBox {
            const IComponent* component = nullptr;
            SpatialBox box;
        };

        struct ClickBoxes {
            size_t ownCount = 0;  // the renderers the node has as its own, shown or not
            Vector<ClickBox> boxes;
        };

        /**
         * Adds the renderers of @p components that a click on @p node may land on: those on it and below it, but for the ones a 3D target below
         * it has as its own; of the shown ones their boxes
         */
        template <typename TRenderer>
        void CollectBoxes(const SceneSpatialSystem& system, const SceneNode& node, const Vector<const TRenderer*>& components, ClickBoxes& out) {
            for (const TRenderer* component : components) {
                if (!IsAtOrBelow(component->GetNode(), node)) {
                    continue;
                }
                const PointerTarget3DComponent* const target = system.FindTargetOf(*component);
                if (target != nullptr && &target->GetNode() != &node && IsAtOrBelow(target->GetNode(), node)) {
                    continue;
                }
                ++out.ownCount;
                if (SceneSpatialSystem::IsShown(*component)) {
                    VisitSpatialBoxes(*component, [component, &out](const SpatialBox& box) { out.boxes.push_back({component, box}); });
                }
            }
        }

        /// Where the output of the size @p output shows @p world; empty behind the camera and off the output
        Optional<ProjectedPoint> ProjectToOutput(const Mat4& viewProjection, const Vec2& output, const Vec3& world) {
            const Vec4 clip = viewProjection * Vec4(world, 1.0f);
            if (!(clip.w > 0.0f)) {
                return std::nullopt;
            }
            const Vec2 point{(clip.x / clip.w + 1.0f) * 0.5f * output.x, (1.0f - clip.y / clip.w) * 0.5f * output.y};
            if (!(point.x >= 0.0f && point.y >= 0.0f && point.x <= output.x && point.y <= output.y)) {
                return std::nullopt;
            }
            return ProjectedPoint{point, clip.w};
        }

        /// A point of the output where a mesh or model of @p node is the nearest one, or why there is none
        std::expected<ClickPoint, String> FindClickPoint(const Scene& scene, const SceneNode& node) {
            const SceneSpatialSystem* const system = scene.FindSystem<SceneSpatialSystem>();
            ClickBoxes own;
            if (system != nullptr) {
                CollectBoxes(*system, node, system->GetRenderers(), own);
                CollectBoxes(*system, node, system->GetModelRenderers(), own);
            }
            if (own.ownCount == 0) {
                return std::unexpected(String("it has no mesh or model of its own, on it or below (a node below with a 3D target keeps its own)"));
            }
            if (own.boxes.empty()) {
                return std::unexpected(String("its meshes and models are hidden or disabled, or what is left draws nothing"));
            }
            const Optional<Camera3D> eye = system->FindViewCamera();
            if (!eye) {
                return std::unexpected(String("the scene has no camera that is enabled and visible"));
            }
            const Vec2 output = scene.GetDrawOutputSize();
            if (!(output.x > 0.0f && output.y > 0.0f)) {
                return std::unexpected(String("the scene never drew: `step` a frame first"));
            }

            const Mat4 viewProjection = eye->ProjectionMatrix(output.x / output.y) * eye->ViewMatrix();
            const IComponent* cover = nullptr;
            bool isOnScreen = false;
            for (const bool areCorners : {false, true}) {
                const Span<const Vec3> points = areCorners ? Span<const Vec3>(kCornerPoints) : Span<const Vec3>(kMiddlePoints);
                for (const auto& [component, box] : own.boxes) {
                    const Vec3 reach = areCorners ? GetCornerReach(box) : box.halfExtents;
                    for (const Vec3& unit : points) {
                        const Vec3 world = box.world.TransformPoint(box.center + Vec3{unit.x * reach.x, unit.y * reach.y, unit.z * reach.z});
                        const Optional<ProjectedPoint> point = ProjectToOutput(viewProjection, output, world);
                        if (!point) {
                            continue;
                        }
                        isOnScreen = true;
                        const Optional<SpatialHit> hit = system->PickAt(point->output);
                        if (!hit) {
                            continue;
                        }
                        if (std::any_of(own.boxes.begin(), own.boxes.end(), [&hit](const ClickBox& mine) { return mine.component == hit->component; })) {
                            return ClickPoint{point->output, system->FindTargetOf(*hit->component)};
                        }
                        // What is farther than the point is behind a side of this box that is not drawn, and covers nothing
                        if (hit->depth < point->depth) {
                            cover = hit->component;
                        }
                    }
                }
            }
            if (cover != nullptr) {
                String path;
                AppendSceneNodePath(path, cover->GetNode());
                const StringView kind = cover->Is<ModelRendererComponent>() ? "model" : cover->Is<MeshRendererComponent>() ? "mesh" : "click zone";
                return std::unexpected(Format("it is covered: the {} of node '{}' is the nearest one where it was tried", kind, ShownClientText(path)));
            }
            if (isOnScreen) {
                return std::unexpected(String("it cannot be hit: it faces away from the camera, lies outside the near and far planes, or its collider is elsewhere"));
            }
            return std::unexpected(String("it is off the screen or behind the camera"));
        }

        void HandleSceneClick(ControlCall& call, ControlService& service, SceneProvider& activeScene) {
            const JsonView params = call.Params();
            auto ref = RequireParamNode(params);
            if (!ref) {
                call.Fail(ref.error());
                return;
            }
            const auto button = RequireParamButton(params);
            if (!button) {
                call.Fail(button.error());
                return;
            }
            const auto which = RequireParamPointer(params);
            if (!which) {
                call.Fail(which.error());
                return;
            }
            const auto scene = RequireActiveScene(activeScene);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            auto named = RequireSceneNode(**scene, std::move(*ref));
            if (!named) {
                call.Fail(named.error());
                return;
            }
            const auto point = FindClickPoint(**scene, *named->node);
            if (!point) {
                call.Fail(UIControlErrors::kNotClickable, Format("node '{}' cannot be clicked: {}", ShownClientText(named->path), point.error()));
                return;
            }

            // Reported before the press: the click may remove the node or switch the scene, and neither is read after it
            ReportNodeTouched(service, *named->node);
            const PointClick click = ClickOutputPoint(CoreManager::GetUIInput(), point->output.x, point->output.y, *button, *which);

            SceneClickAnswer answer;
            answer.consumed = click.consumed;
            answer.id = named->id;
            answer.node = std::move(named->path);
            answer.outputX = static_cast<double>(point->output.x);
            answer.outputY = static_cast<double>(point->output.y);
            answer.takenBy = !click.consumed ? PoolString(ClickNames::takenByNone) : click.taker == point->target ? PoolString(TakenBy::node) : PoolString(TakenBy::other);
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterSceneClickControl(ControlService& service, SceneProvider activeScene) {
        service.RegisterHandler("scene_click", [&service, scene = std::move(activeScene)](ControlCall& call) mutable { HandleSceneClick(call, service, scene); });
        service.DescribeMethod("scene_click",
                               {"Clicks a 3D node of the active scene by name, as a person does, at a point where one of its meshes or models is the nearest; a screen point is click_at",
                                {{"node", "any", true, "The node: its path (a string) or its id (an integer, as scene_tree lists it)"},
                                 {"button", "string", false, "\"left\" (default), \"right\" or \"middle\""},
                                 {"which", "number", false, "The pointer id, default 0"}},
                                /*quiet=*/false,
                                /*movesApp=*/true});
    }

}  // namespace BECore
