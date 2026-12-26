#include "WorldPieceEdit.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>

namespace BECore {

    namespace {

        Vec3d FindViewPlace(const Scene& scene) {
            const SceneSpatialSystem* const spatial = scene.FindSystem<SceneSpatialSystem>();
            const Optional<Camera3D> camera = spatial != nullptr ? spatial->FindViewCamera() : std::nullopt;
            // While the scenes are edited the viewport draws without the 2D camera
            return scene.ToPlace(camera ? camera->position : Vec3{scene.GetViewWidth() * 0.5f, scene.GetViewHeight() * 0.5f, 0.0f});
        }

    }  // namespace

    std::expected<SceneNode*, String> OpenWorldPiece(SceneEditHistory& history, const WorldStreamingComponent& world, size_t piece, NodeFileLoaderRef loader) {
        SceneNode* const parent = world.TryGetNode();
        Scene* const scene = world.TryGetScene();
        const Span<const WorldPiece> pieces = world.GetPieces();
        if (parent == nullptr || scene == nullptr || piece >= pieces.size()) {
            return std::unexpected(Format("the world has no piece {}", piece));
        }
        if (world.FindOpened(piece) != nullptr) {
            return std::unexpected(Format("piece {} is open already", piece));
        }
        const std::expected<SceneNode*, String> added = AddNodeFileInstance(*scene, pieces[piece].node.ToStringView(), parent, loader);
        if (!added) {
            return added;
        }
        SceneNode& node = **added;
        if (node.FindTransform() == nullptr) {
            node.AddComponent(New<TransformComponent>());
        }
        node.FindTransform()->SetPosition(scene->ToScene(pieces[piece].place));
        history.RecordAddedNode(*scene, node);
        return &node;
    }

    bool CloseWorldPiece(SceneEditHistory& history, const WorldStreamingComponent& world, size_t piece) {
        SceneNode* const node = world.FindOpened(piece);
        return node != nullptr && history.RemoveNode(*world.TryGetScene(), *node);
    }

    Optional<size_t> FindNearestClosedPiece(const WorldStreamingComponent& world) {
        const Scene* const scene = world.TryGetScene();
        if (scene == nullptr) {
            return std::nullopt;
        }
        const Vec3d view = FindViewPlace(*scene);
        const Span<const WorldPiece> pieces = world.GetPieces();
        Optional<size_t> nearest;
        double best = 0.0;
        for (size_t i = 0; i < pieces.size(); ++i) {
            const double distance = (pieces[i].place - view).Length() - pieces[i].radius;
            if ((!nearest || distance < best) && world.FindOpened(i) == nullptr) {
                nearest = i;
                best = distance;
            }
        }
        return nearest;
    }

}  // namespace BECore
