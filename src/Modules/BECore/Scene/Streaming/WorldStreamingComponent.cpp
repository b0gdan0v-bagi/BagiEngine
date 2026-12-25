#include "WorldStreamingComponent.h"

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <BECore/Time/FrameDemand.h>
#include <EASTL/algorithm.h>
#include <Events/SceneEvents.h>
#include <Generated/WorldStreamingComponent.gen.hpp>

namespace BECore {

    namespace {

        // More reads would only queue on the pool, ahead of pieces that turn out nearer a moment later
        constexpr size_t kMaxReads = 4;

        // Of the unload margin: how far the focus moves before the pieces are selected again, so a piece is selected at most that much late
        constexpr double kReselectShare = 0.25;

        bool IsSamePiece(const WorldPiece& left, const WorldPiece& right) {
            return left.node == right.node && left.place == right.place && left.radius == right.radius;
        }

        void RemoveFromScene(SceneNode& node) {
            if (Scene* const scene = node.TryGetScene()) {
                scene->RemoveNodeLater(node);
            }
        }

        /// What a node read from the file of @p piece becomes before it goes into @p scene
        void PreparePieceNode(SceneNode& node, const Scene& scene, const WorldPiece& piece, size_t index) {
            node.SetName(PoolString::Intern(Format("{} {}", node.GetName().ToStringView(), index)));
            node.SetGenerated(true);
            const Vec3 position = scene.ToScene(piece.place);
            if (TransformComponent* const transform = node.FindTransform()) {
                transform->SetPosition(position);
                return;
            }
            IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
            transform->Initialize();
            transform->SetPosition(position);
            node.AppendLoadedComponent(eastl::move(transform));
        }

    }  // namespace

    void WorldStreamingComponent::OnAttached() {
        _dirty = true;
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &WorldStreamingComponent::OnUpdate>(this);
    }

    void WorldStreamingComponent::OnDetached() {
        DropAll();
    }

    void WorldStreamingComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        // A replay on the manual clock must not depend on how fast the machine reads
        Stream(CoreManager::GetControlService().IsManualClock());
    }

    void WorldStreamingComponent::AddPiece(PoolString node, const Vec3d& place, float radius) {
        WorldPiece piece;
        piece.node = node;
        piece.place = place;
        piece.radius = radius;
        _pieces.push_back(piece);
        _dirty = true;
    }

    void WorldStreamingComponent::ClearPieces() {
        _pieces.clear();
        DropAll();
        _dirty = true;
    }

    void WorldStreamingComponent::AddPathPoint(const Vec3d& place) {
        _path.push_back(place);
        _dirty = true;
    }

    void WorldStreamingComponent::ClearPath() {
        _path.clear();
        _dirty = true;
    }

    void WorldStreamingComponent::SetPieces(Span<const WorldPiece> pieces) {
        _pieces.assign(pieces.begin(), pieces.end());
        _dirty = true;
    }

    void WorldStreamingComponent::SetPath(Span<const Vec3d> path) {
        _path.assign(path.begin(), path.end());
        _dirty = true;
    }

    void WorldStreamingComponent::LoadNow() {
        if (TryGetNode() == nullptr || GetNode().TryGetScene() == nullptr) {
            return;
        }
        _reselect = true;
        Stream(true);
    }

    int32_t WorldStreamingComponent::GetLoadedCount() const {
        return static_cast<int32_t>(eastl::count_if(_runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Shown; }));
    }

    int32_t WorldStreamingComponent::GetPendingCount() const {
        return static_cast<int32_t>(eastl::count_if(
            _runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Waiting || run.state == WorldPieceState::Reading || run.state == WorldPieceState::Removing; }));
    }

    bool WorldStreamingComponent::IsSettled() const {
        return !_dirty && !_reselect && GetPendingCount() == 0;
    }

    void WorldStreamingComponent::Stream(bool now) {
        if (_dirty) {
            TakeInChanges();
        }
        FinishRemovals();
        // Without a focus what is loaded stays
        if (const Optional<Vec3d> focus = FindFocus()) {
            const double threshold = _unloadMargin * kReselectShare;
            if (_reselect || (*focus - _selectedFocus).LengthSquared() > threshold * threshold) {
                Select(*focus);
            }
            Advance(*focus, now);
            if (GetPendingCount() > 0) {
                CoreManager::GetFrameDemand().Need(AnimationFrameClass::FiniteEffect);
            }
        }
    }

    void WorldStreamingComponent::TakeInChanges() {
        const bool appended =
            _pieces.size() >= _runs.size() && eastl::equal(_runs.begin(), _runs.end(), _pieces.begin(), [](const PieceRun& run, const WorldPiece& piece) { return IsSamePiece(run.source, piece); });
        if (!appended) {
            DropAll();
        }
        _runs.reserve(_pieces.size());
        for (size_t i = _runs.size(); i < _pieces.size(); ++i) {
            _runs.push_back({.source = _pieces[i]});
        }
        _plan.SetPath(_path);
        _dirty = false;
        _reselect = true;
    }

    void WorldStreamingComponent::FinishRemovals() {
        for (PieceRun& run : _runs) {
            if (run.state == WorldPieceState::Removing && run.node->TryGetScene() == nullptr) {
                run.node.Reset();
                run.state = WorldPieceState::Absent;
                _reselect = true;
            }
        }
    }

    Optional<Vec3d> WorldStreamingComponent::FindFocus() const {
        const Scene& scene = GetScene();
        if (!_focus.IsEmpty()) {
            const SceneNode* const node = _focus.Get(GetNode());
            return node != nullptr ? Optional<Vec3d>(scene.ToPlace(GetSpatialWorld(*node).TransformPoint({}))) : std::nullopt;
        }
        const SceneSpatialSystem* const spatial = scene.FindSystem<SceneSpatialSystem>();
        const Optional<Camera3D> camera = spatial != nullptr ? spatial->FindViewCamera() : std::nullopt;
        return camera ? Optional<Vec3d>(scene.ToPlace(camera->position)) : std::nullopt;
    }

    void WorldStreamingComponent::Select(const Vec3d& focus) {
        const StreamingDistances distances{.loadDistance = _loadDistance, .unloadMargin = _unloadMargin, .pathAhead = _pathAhead, .pathBehind = _pathBehind};
        const auto isHeld = [this](size_t piece) {
            const WorldPieceState state = _runs[piece].state;
            return state == WorldPieceState::Waiting || state == WorldPieceState::Reading || state == WorldPieceState::Shown;
        };
        _plan.Select(_pieces, focus, distances, isHeld, _selection);

        for (const size_t piece : _selection.dropped) {
            Drop(_runs[piece]);
        }
        for (const StreamingWanted& wanted : _selection.wanted) {
            if (_runs[wanted.piece].state == WorldPieceState::Absent) {
                _runs[wanted.piece].state = WorldPieceState::Waiting;
            }
        }
        _selectedFocus = focus;
        _reselect = false;
    }

    void WorldStreamingComponent::Advance(const Vec3d& focus, bool now) {
        auto reads = static_cast<size_t>(eastl::count_if(_runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Reading; }));
        const FileSystem& files = CoreManager::GetFileSystem();

        // By index, asked anew after Show(): what a piece runs as it attaches may clear the pieces
        for (size_t i = 0; i < _selection.wanted.size(); ++i) {
            const size_t piece = _selection.wanted[i].piece;
            PieceRun& run = _runs[piece];
            if (run.state == WorldPieceState::Waiting && (now || reads < kMaxReads)) {
                run.read = now ? NodeFileRead::ReadNow(files, run.source.node.ToStringView()) : NodeFileRead::Start(files, run.source.node.ToStringView());
                run.state = WorldPieceState::Reading;
                ++reads;
            } else if (run.state == WorldPieceState::Reading && now && !run.read->IsDone()) {
                run.read = NodeFileRead::ReadNow(files, run.source.node.ToStringView());
            }
            if (run.state == WorldPieceState::Reading && run.read->IsDone()) {
                --reads;
                Show(piece);
            }
            if (piece < _runs.size()) {
                WarnWhenLate(piece, focus);
            }
        }
    }

    void WorldStreamingComponent::Show(size_t piece) {
        const IntrusivePtr<NodeFileRead> read = eastl::move(_runs[piece].read);
        IntrusivePtr<SceneNode> node = read->MakeNode(Format("World piece {} of '{}'", piece, GetNode().GetName().ToStringView()));
        PieceRun& run = _runs[piece];
        if (!node) {
            run.state = WorldPieceState::Failed;
            return;
        }
        PreparePieceNode(*node, GetScene(), run.source, piece);
        run.node = node;
        run.state = WorldPieceState::Shown;
        GetScene().InsertNode(eastl::move(node), &GetNode());
    }

    void WorldStreamingComponent::WarnWhenLate(size_t piece, const Vec3d& focus) {
        PieceRun& run = _runs[piece];
        if (run.warnedLate || run.state == WorldPieceState::Shown || run.state == WorldPieceState::Failed) {
            return;
        }
        const double radius = run.source.radius;
        if ((run.source.place - focus).LengthSquared() > radius * radius) {
            return;
        }
        run.warnedLate = true;
        LOG_WARNING("World '{}': the focus has reached piece {} ('{}'), which is not shown yet", GetNode().GetName().ToStringView(), piece, run.source.node.ToStringView());
    }

    void WorldStreamingComponent::Drop(PieceRun& run) {
        run.warnedLate = false;
        if (run.state == WorldPieceState::Shown) {
            RemoveFromScene(*run.node);
            run.state = WorldPieceState::Removing;
            return;
        }
        run.read.Reset();
        run.state = WorldPieceState::Absent;
    }

    void WorldStreamingComponent::DropAll() {
        for (const PieceRun& run : _runs) {
            if (run.state == WorldPieceState::Shown) {
                RemoveFromScene(*run.node);
            }
        }
        _runs.clear();
        _selection.wanted.clear();
        _selection.dropped.clear();
    }

    void WorldStreamingComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        const FileSystem* const files = problems.GetFiles();
        for (size_t i = 0; i < _pieces.size(); ++i) {
            const WorldPiece& piece = _pieces[i];
            if (piece.node.Empty()) {
                problems.Add(ContentSeverity::Error, "pieces", Format("piece {} names no node file", i));
            } else if (files != nullptr) {
                const std::expected<NodeFileLocation, String> found = FindNodeFile(*files, piece.node.ToStringView());
                if (!found || found->file.Empty()) {
                    const StringView reason = found ? StringView("the node file does not exist") : StringView(found.error());
                    problems.Add(ContentSeverity::Error, "pieces", Format("piece {}, '{}': {}", i, piece.node.ToStringView(), reason));
                }
            }
            if (piece.radius < 0.0f) {
                problems.Add(ContentSeverity::Error, "pieces", Format("piece {} has a negative radius", i));
            }
        }

        const auto checkDistance = [&problems](StringView field, float distance) {
            if (distance < 0.0f) {
                problems.Add(ContentSeverity::Error, field, Format("{} is negative", field));
            }
        };
        checkDistance("loadDistance", _loadDistance);
        checkDistance("unloadMargin", _unloadMargin);
        checkDistance("pathAhead", _pathAhead);
        checkDistance("pathBehind", _pathBehind);

        for (const SceneNode* above = &node; above != nullptr; above = above->GetParent()) {
            if (above->FindTransform() != nullptr) {
                problems.Add(
                    ContentSeverity::Error, {},
                    Format("the node '{}' has a transform: the pieces stand at places of the world, so neither the world node nor a node above it may have one", above->GetName().ToStringView()));
                break;
            }
        }
    }

}  // namespace BECore
