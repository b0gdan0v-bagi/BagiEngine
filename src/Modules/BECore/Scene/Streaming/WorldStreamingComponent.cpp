#include "WorldStreamingComponent.h"

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneReferences.h>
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

        constexpr double kBytesPerMB = 1024.0 * 1024.0;

        // Far above any machine, and what the bytes of it still fit into
        constexpr double kMostBudgetMB = 1.0e9;

        bool IsSamePiece(const WorldPiece& left, const WorldPiece& right) {
            return left.node == right.node && left.place == right.place && left.radius == right.radius;
        }

        void RemoveFromScene(SceneNode& node) {
            if (Scene* const scene = node.TryGetScene()) {
                scene->RemoveNodeLater(node);
            }
        }

        /// What a node read from the file of piece @p index is before its place is set
        void PreparePieceNode(SceneNode& node, size_t index) {
            node.SetName(PoolString::Intern(Format("{} {}", node.GetName().ToStringView(), index)));
            node.SetGenerated(true);
            if (node.FindTransform() == nullptr) {
                IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
                transform->Initialize();
                node.AppendLoadedComponent(eastl::move(transform));
            }
        }

        /// What the components of @p node and of the nodes below it load as they attach
        void CollectComponentAssets(const SceneNode& node, Vector<PoolString>& assets) {
            for (const auto& component : node.GetComponents()) {
                component->CollectAssets(assets);
            }
            for (const auto& child : node.GetChildren()) {
                CollectComponentAssets(*child, assets);
            }
        }

    }  // namespace

    void WorldStreamingComponent::OnAttached() {
        _dirty = true;
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &WorldStreamingComponent::OnUpdate>(this);
    }

    void WorldStreamingComponent::OnDetached() {
        DropAll();
        // Nothing updates a removed component, so what its pieces hold is let go at once
        for (Leaving& leaving : _leaving) {
            Release(leaving.group);
        }
        _leaving.clear();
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
        const auto pending = eastl::count_if(_runs.begin(), _runs.end(),
                                             [](const PieceRun& run) { return run.state != WorldPieceState::Absent && run.state != WorldPieceState::Shown && run.state != WorldPieceState::Failed; });
        return static_cast<int32_t>(pending + static_cast<ptrdiff_t>(_leaving.size()));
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
            bool weighed = Advance(now);
            // What a piece takes is known once its assets are there, so the budget is asked again before it is shown
            while (weighed && _budgetMB > 0.0f) {
                Select(*focus);
                // Without holes: what the budget lets in instead is not left to a later update
                weighed = now && Advance(now);
            }
            // By index, asked anew after Show(): what a piece runs as it attaches may clear the pieces
            for (size_t i = 0; i < _selection.wanted.size(); ++i) {
                if (const size_t piece = _selection.wanted[i].piece; _runs[piece].state == WorldPieceState::Ready) {
                    Show(piece);
                }
            }
            for (const StreamingWanted& wanted : _selection.wanted) {
                WarnWhenLate(wanted.piece, *focus);
            }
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
                Release(run.group);
            }
        }
        for (Leaving& leaving : _leaving) {
            if (leaving.node->TryGetScene() == nullptr) {
                leaving.node.Reset();
                Release(leaving.group);
            }
        }
        eastl::erase_if(_leaving, [](const Leaving& leaving) { return !leaving.node; });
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
            return state != WorldPieceState::Absent && state != WorldPieceState::Removing && state != WorldPieceState::Failed;
        };
        _plan.Select(_pieces, focus, distances, isHeld, _selection);
        // A negative value and one that is no number are no limit
        const auto budget = _budgetMB > 0.0f ? static_cast<uint64_t>(eastl::min(static_cast<double>(_budgetMB), kMostBudgetMB) * kBytesPerMB) : uint64_t{0};
        const auto assetsOf = [this](size_t piece) { return Span<const uint32_t>(_runs[piece].assets.data(), _runs[piece].assets.size()); };
        _plan.Admit(_selection, budget, _unloadMargin, Span<const uint64_t>(_assetBytes.data(), _assetBytes.size()), assetsOf);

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

    bool WorldStreamingComponent::Advance(bool now) {
        auto reads = static_cast<size_t>(eastl::count_if(_runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Reading; }));
        const FileSystem& files = CoreManager::GetFileSystem();

        bool weighed = false;
        for (const StreamingWanted& wanted : _selection.wanted) {
            PieceRun& run = _runs[wanted.piece];
            if (run.state == WorldPieceState::Waiting && (now || reads < kMaxReads)) {
                run.read = now ? NodeFileRead::ReadNow(files, run.source.node.ToStringView()) : NodeFileRead::Start(files, run.source.node.ToStringView());
                run.state = WorldPieceState::Reading;
                ++reads;
            } else if (run.state == WorldPieceState::Reading && now && !run.read->IsDone()) {
                run.read = NodeFileRead::ReadNow(files, run.source.node.ToStringView());
            }
            if (run.state == WorldPieceState::Reading && run.read->IsDone()) {
                --reads;
                Build(wanted.piece);
            }
            if (run.state == WorldPieceState::Preparing && LoadAssets(run, now)) {
                run.state = WorldPieceState::Ready;
                weighed = true;
            }
        }
        return weighed;
    }

    void WorldStreamingComponent::Build(size_t piece) {
        PieceRun& run = _runs[piece];
        const IntrusivePtr<NodeFileRead> read = eastl::move(run.read);
        IntrusivePtr<SceneNode> node = read->MakeNode(Format("World piece {} of '{}'", piece, GetNode().GetName().ToStringView()));
        if (!node) {
            run.state = WorldPieceState::Failed;
            return;
        }
        PreparePieceNode(*node, piece);
        _named.clear();
        CollectComponentAssets(*node, _named);
        CollectHardAssets(*node, _named);
        run.paths.clear();
        AppendNamed(run);
        run.node = eastl::move(node);
        run.state = WorldPieceState::Preparing;
        if (!run.paths.empty()) {
            run.group = TakeGroup();
            CoreManager::GetResourceManager().GetGroup(run.group).Add(Span<const PoolString>(run.paths.data(), run.paths.size()));
        }
    }

    bool WorldStreamingComponent::LoadAssets(PieceRun& run, bool now) {
        if (run.group.Empty()) {
            run.assets.clear();
            return true;
        }
        if (now) {
            LoadAssetsNow(run);
            return true;
        }
        AssetGroup& group = CoreManager::GetResourceManager().GetGroup(run.group);
        // One round, and one more for every level of what a loaded resource names (the textures of a material)
        while (group.IsDone()) {
            const size_t asked = run.paths.size();
            _named.clear();
            group.ForEachLoaded([this](PoolString /*path*/, const IResource& resource) { resource.CollectAssets(_named); });
            AppendNamed(run);
            if (run.paths.size() == asked) {
                run.assets.clear();
                group.ForEachLoaded([this, &run](PoolString path, const IResource& resource) { Weigh(run, path, resource); });
                return true;
            }
            group.Add(Span<const PoolString>(run.paths.data() + asked, run.paths.size() - asked));
        }
        return false;
    }

    void WorldStreamingComponent::LoadAssetsNow(PieceRun& run) {
        ResourceManager& resources = CoreManager::GetResourceManager();
        // What is on the way is not waited for: the group lets go of it and takes what the blocking load has cached
        resources.ReleaseGroup(run.group);
        AssetGroup& group = resources.GetGroup(run.group);
        run.assets.clear();
        // By index: the list grows with what the loaded resources name
        for (size_t i = 0; i < run.paths.size(); ++i) {
            const PoolString path = run.paths[i];
            const ResourceHandle<IResource> resource = resources.Load<IResource>(path.ToStringView());
            if (resource && resource->GetState() == ResourceState::Loaded) {
                group.Add(path.ToStringView());
                Weigh(run, path, *resource.Get());
                _named.clear();
                resource->CollectAssets(_named);
                AppendNamed(run);
            }
        }
    }

    void WorldStreamingComponent::AppendNamed(PieceRun& run) const {
        for (const PoolString path : _named) {
            if (!path.Empty() && eastl::find(run.paths.begin(), run.paths.end(), path) == run.paths.end()) {
                run.paths.push_back(path);
            }
        }
    }

    void WorldStreamingComponent::Weigh(PieceRun& run, PoolString path, const IResource& resource) {
        uint32_t& entry = _assetNumbers[path];
        if (entry == 0) {
            _assetBytes.push_back(0);
            entry = static_cast<uint32_t>(_assetBytes.size());
        }
        _assetBytes[entry - 1] = resource.GetMemoryUsage();
        run.assets.push_back(entry - 1);
    }

    void WorldStreamingComponent::Show(size_t piece) {
        PieceRun& run = _runs[piece];
        const IntrusivePtr<SceneNode> node = run.node;
        // Placed now, since the origin of the scene may have moved since the node was built
        node->FindTransform()->SetPosition(GetScene().ToScene(run.source.place));
        run.state = WorldPieceState::Shown;
        GetScene().InsertNode(node, &GetNode());
        // A node that attaches is not yet one the scene can take out, so a piece that was dropped by what ran in it is taken out now
        if (piece >= _runs.size() || _runs[piece].node != node) {
            RemoveFromScene(*node);
        }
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
        run.node.Reset();
        Release(run.group);
        run.state = WorldPieceState::Absent;
    }

    void WorldStreamingComponent::DropAll() {
        for (PieceRun& run : _runs) {
            if (run.state == WorldPieceState::Shown || run.state == WorldPieceState::Removing) {
                RemoveFromScene(*run.node);
                _leaving.push_back({eastl::move(run.node), run.group});
            } else {
                Release(run.group);
            }
        }
        _runs.clear();
        _selection.wanted.clear();
        _selection.dropped.clear();
    }

    PoolString WorldStreamingComponent::TakeGroup() {
        if (_freeGroups.empty()) {
            return PoolString::Intern(Format("world {} piece group {}", GetNode().GetRuntimeId(), _groupCount++));
        }
        const PoolString group = _freeGroups.back();
        _freeGroups.pop_back();
        return group;
    }

    void WorldStreamingComponent::Release(PoolString& group) {
        if (!group.Empty()) {
            CoreManager::GetResourceManager().ReleaseGroup(group);
            _freeGroups.push_back(group);
            group = {};
        }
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

        const auto checkNotNegative = [&problems](StringView field, float distance) {
            if (distance < 0.0f) {
                problems.Add(ContentSeverity::Error, field, Format("{} is negative", field));
            }
        };
        checkNotNegative("loadDistance", _loadDistance);
        checkNotNegative("unloadMargin", _unloadMargin);
        checkNotNegative("pathAhead", _pathAhead);
        checkNotNegative("pathBehind", _pathBehind);
        checkNotNegative("budgetMB", _budgetMB);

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
