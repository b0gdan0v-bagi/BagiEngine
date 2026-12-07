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
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <BECore/UI/UIControl.h>
#include <Generated/SceneClickControl.gen.hpp>

namespace BECore {

    namespace {

        /// The words of `takenBy`: lower case, so not the names of a reflected enum
        struct TakenBy {
            static constexpr auto node = "node"_intern;
            static constexpr auto other = "other"_intern;
        };

        /// How far a corner point stands from the middle of its box: short of the corner, which a rounded box does not have
        constexpr float kCornerReach = 0.8f;

        // Points of a box in units of its half extents, tried in this order: the middle and the middles of the faces (+Y, the face, first)
        constexpr Array<Vec3, 7> kMiddlePoints{{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, -1.0f, 0.0f}}};

        constexpr Array<Vec3, 8> kCornerPoints{{{-kCornerReach, kCornerReach, -kCornerReach},
                                                {kCornerReach, kCornerReach, -kCornerReach},
                                                {-kCornerReach, kCornerReach, kCornerReach},
                                                {kCornerReach, kCornerReach, kCornerReach},
                                                {-kCornerReach, -kCornerReach, -kCornerReach},
                                                {kCornerReach, -kCornerReach, -kCornerReach},
                                                {-kCornerReach, -kCornerReach, kCornerReach},
                                                {kCornerReach, -kCornerReach, kCornerReach}}};

        struct ProjectedPoint {
            Vec2 output;
            float depth = 0.0f;  // the view depth, as SpatialHit has it
        };

        struct ClickPoint {
            Vec2 output;
            const IUIInputHandler* target = nullptr;  // the 3D target of the mesh there; compared only
        };

        bool IsAtOrBelow(const SceneNode& node, const SceneNode& top) {
            for (const SceneNode* at = &node; at != nullptr; at = at->GetParent()) {
                if (at == &top) {
                    return true;
                }
            }
            return false;
        }

        /// The mesh renderers a click on @p node may land on: those on it and below it, but for the ones a 3D target below it has as its own
        Vector<const MeshRendererComponent*> CollectMeshes(const SceneSpatialSystem& system, const SceneNode& node) {
            Vector<const MeshRendererComponent*> meshes;
            for (const MeshRendererComponent* mesh : system.GetRenderers()) {
                if (!IsAtOrBelow(mesh->GetNode(), node)) {
                    continue;
                }
                const PointerTarget3DComponent* const target = system.FindTargetOf(*mesh);
                if (target == nullptr || &target->GetNode() == &node || !IsAtOrBelow(target->GetNode(), node)) {
                    meshes.push_back(mesh);
                }
            }
            return meshes;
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

        /// A point of the output where one of the meshes of @p node is the nearest one, or why there is none
        std::expected<ClickPoint, String> FindClickPoint(const Scene& scene, const SceneNode& node) {
            const SceneSpatialSystem* const system = scene.FindSystem<SceneSpatialSystem>();
            Vector<const MeshRendererComponent*> meshes = system != nullptr ? CollectMeshes(*system, node) : Vector<const MeshRendererComponent*>();
            if (meshes.empty()) {
                return std::unexpected(String("it has no mesh of its own, on it or below (a node below with a 3D target keeps its meshes)"));
            }
            meshes.erase(std::remove_if(meshes.begin(), meshes.end(), [](const MeshRendererComponent* mesh) { return !SceneSpatialSystem::IsShown(*mesh) || !mesh->GetMeshKey().HasGeometry(); }),
                         meshes.end());
            if (meshes.empty()) {
                return std::unexpected(String("its meshes are hidden, disabled or of a size that draws nothing"));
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
            const MeshRendererComponent* cover = nullptr;
            bool isOnScreen = false;
            for (const Span<const Vec3> points : {Span<const Vec3>(kMiddlePoints), Span<const Vec3>(kCornerPoints)}) {
                for (const MeshRendererComponent* mesh : meshes) {
                    const Vec3 half = mesh->GetMeshKey().size * 0.5f;
                    const Mat4 world = GetSpatialWorld(mesh->GetNode());
                    for (const Vec3& unit : points) {
                        const Optional<ProjectedPoint> point = ProjectToOutput(viewProjection, output, world.TransformPoint({unit.x * half.x, unit.y * half.y, unit.z * half.z}));
                        if (!point) {
                            continue;
                        }
                        isOnScreen = true;
                        const Optional<SpatialHit> hit = system->PickAt(point->output);
                        if (!hit) {
                            continue;
                        }
                        if (std::find(meshes.begin(), meshes.end(), hit->mesh) != meshes.end()) {
                            return ClickPoint{point->output, system->FindTargetOf(*hit->mesh)};
                        }
                        // A mesh farther than the point is behind a side of this one that is not drawn, and covers nothing
                        if (hit->depth < point->depth) {
                            cover = hit->mesh;
                        }
                    }
                }
            }
            if (cover != nullptr) {
                String path;
                AppendSceneNodePath(path, cover->GetNode());
                return std::unexpected(Format("it is covered: the mesh of node '{}' is the nearest one where it was tried", ShownClientText(path)));
            }
            if (isOnScreen) {
                return std::unexpected(String("it cannot be hit: it faces away from the camera or lies outside the near and far planes"));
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
        service.DescribeMethod("scene_click", {"Clicks a 3D node of the active scene by name, as a person does, at a point where one of its meshes is the nearest; a screen point is click_at",
                                               {{"node", "any", true, "The node: its path (a string) or its id (an integer, as scene_tree lists it)"},
                                                {"button", "string", false, "\"left\" (default), \"right\" or \"middle\""},
                                                {"which", "number", false, "The pointer id, default 0"}}});
    }

}  // namespace BECore
