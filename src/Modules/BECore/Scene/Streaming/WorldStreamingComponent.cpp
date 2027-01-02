#include "WorldStreamingComponent.h"

#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodePreparation.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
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

        // The same of the pieces whose node files a web page downloads
        constexpr size_t kMaxDownloads = 4;

        // Of the unload margin: how far the focus moves before the pieces are selected again, so a piece is selected at most that much late
        constexpr double kReselectShare = 0.25;

        constexpr double kBytesPerMB = 1024.0 * 1024.0;

        // Far above any machine, and what the bytes of it still fit into
        constexpr double kMostBudgetMB = 1.0e9;

        // How far from the place of a piece an authored instance still is that piece: above what a position loses in float tens of kilometres out
        constexpr float kOpenedTolerance = 0.1f;

        constexpr StringView kRunPiecesElement = "shown";
        constexpr StringView kRunPieceElement = "piece";
        constexpr StringView kRunIndexAttribute = "index";
        constexpr StringView kRunNodesElement = "nodes";
        constexpr StringView kRunNodeElement = "node";
        constexpr StringView kRunNameAttribute = "name";

        bool IsSamePiece(const WorldPiece& left, const WorldPiece& right) {
            return left.node == right.node && left.place == right.place && left.radius == right.radius;
        }

        void RemoveFromScene(SceneNode& node) {
            if (Scene* const scene = node.TryGetScene()) {
                scene->RemoveNodeLater(node);
            }
        }

        /// The authored child of @p world that is @p piece
        SceneNode* FindOpenedBelow(const SceneNode& world, const WorldPiece& piece) {
            if (piece.node.Empty()) {
                return nullptr;
            }
            // A node in no scene is content, whose places are positions: no origin of it was shifted
            const Scene* const scene = world.TryGetScene();
            const Vec3 at = scene != nullptr ? scene->ToScene(piece.place) : piece.place.ToFloat();
            for (const auto& child : world.GetChildren()) {
                if (child->IsGenerated() || child->IsPendingRemoval() || child->GetSourceRef() != piece.node) {
                    continue;
                }
                const TransformComponent* const transform = child->FindTransform();
                if (transform != nullptr && (transform->GetPosition() - at).LengthSquared() <= kOpenedTolerance * kOpenedTolerance) {
                    return child.Get();
                }
            }
            return nullptr;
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

        /// What the components of @p node and of the nodes below it load as they attach, and in @p drawn what those that draw models do
        void CollectComponentAssets(const SceneNode& node, Vector<PoolString>& assets, Vector<PoolString>& drawn) {
            for (const auto& component : node.GetComponents()) {
                component->CollectAssets(assets);
                if (component->Is<ModelRendererComponent>() || component->Is<ModelScatterComponent>()) {
                    component->CollectAssets(drawn);
                }
            }
            for (const auto& child : node.GetChildren()) {
                CollectComponentAssets(*child, assets, drawn);
            }
        }

    }  // namespace

    void WorldStreamingComponent::OnAttached() {
        _detached = false;
        _dirty = true;
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &WorldStreamingComponent::OnUpdate>(this);
    }

    void WorldStreamingComponent::OnDetached() {
        // Set first: what a leaving child runs from here on may ask for LoadNow()
        _detached = true;
        DropAll();
        // Nothing updates a removed component, so its pieces leave at once and what they hold is let go
        for (Leaving& leaving : _leaving) {
            RemoveFromScene(*leaving.node);
            Release(leaving.group);
        }
        _leaving.clear();
        _halfRemoved.clear();
        _hold.reset();  // after the removals: the check leaves out what is on its way out
    }

    void WorldStreamingComponent::OnEnabledChanged() {
        // A step under way walks the runs: its end does this
        if (_streaming) {
            _disabledInStep = _disabledInStep || !IsEnabled();
        } else {
            EndStep();
        }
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
        if (_detached || TryGetNode() == nullptr || GetNode().TryGetScene() == nullptr) {
            return;
        }
        _reselect = true;
        Stream(true);
    }

    int32_t WorldStreamingComponent::GetLoadedCount() const {
        return static_cast<int32_t>(eastl::count_if(_runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Shown; }));
    }

    int32_t WorldStreamingComponent::GetPendingCount() const {
        const auto pending = eastl::count_if(_runs.begin(), _runs.end(), [](const PieceRun& run) {
            return run.state != WorldPieceState::Absent && run.state != WorldPieceState::Shown && run.state != WorldPieceState::Failed && run.state != WorldPieceState::Opened;
        });
        return static_cast<int32_t>(pending + static_cast<ptrdiff_t>(_leaving.size()));
    }

    bool WorldStreamingComponent::IsSettled() const {
        return !_dirty && !_reselect && GetPendingCount() == 0;
    }

    void WorldStreamingComponent::Stream(bool now) {
        // What a piece runs as it attaches may ask for LoadNow(), and one step of the streaming must not run inside another
        if (_streaming) {
            return;
        }
        // What it runs may take this component off its node too
        const IntrusivePtr<WorldStreamingComponent> self(this);
        _streaming = true;
        _disabledInStep = false;

        if (_dirty) {
            TakeInChanges();
        }
        FinishRemovals();
        NodeBudget budget{.limit = now || _nodesPerFrame <= 0 ? SIZE_MAX : static_cast<size_t>(_nodesPerFrame)};
        // Without a focus what is loaded stays
        const Optional<Vec3d> focus = FindFocus();
        if (focus) {
            const double threshold = _unloadMargin * kReselectShare;
            if (_reselect || (*focus - _selectedFocus).LengthSquared() > threshold * threshold) {
                Select(*focus);
            }
        }
        // Before anything goes in, so that what was left behind cannot wait for ever behind what is ahead
        RemoveDropped(budget);
        if (focus) {
            // What is ready goes in before anything more is made, so that a near piece does not wait for the nodes of farther ones
            AttachPieces(budget);
            bool weighed = Advance(now, budget);
            // What a piece takes is known once its assets are there, so the budget is asked again before it is shown. A list that an attaching piece
            // changed waits: the runs are those of the list before it until the next update takes it in
            while (weighed && !_dirty && _budgetMB > 0.0f) {
                Select(*focus);
                // Without holes: what the budget lets in instead is not left to a later update
                weighed = now && Advance(now, budget);
            }
            AttachPieces(budget);
            // What the budget of memory has dropped since
            RemoveDropped(budget);
            for (const StreamingWanted& wanted : _selection.wanted) {
                WarnWhenLate(wanted.piece, *focus);
            }
        } else {
            // The piece that is half in goes on all the same, or the hold of the reference checks would last as long as there is no focus
            FinishAdding(budget);
        }
        EndStep();
        const auto isHalfWay = [](const PieceRun& run) { return run.state == WorldPieceState::Adding || run.state == WorldPieceState::Removing; };
        if ((focus && GetPendingCount() > 0) || !_leaving.empty() || eastl::any_of(_runs.begin(), _runs.end(), isHalfWay)) {
            CoreManager::GetFrameDemand().Need(AnimationFrameClass::FiniteEffect);
        }
        _streaming = false;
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
                run.files.Reset();
            } else if (run.state == WorldPieceState::Opened && run.node->TryGetScene() == nullptr) {
                // The author closed it: from here on it streams
                run.node.Reset();
                run.state = WorldPieceState::Absent;
                _reselect = true;
            }
        }
        for (Leaving& leaving : _leaving) {
            if (leaving.node->TryGetScene() == nullptr) {
                leaving.node.Reset();
                Release(leaving.group);
                leaving.files.Reset();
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
        ASSERT(_runs.size() == _pieces.size(), "a selection over pieces that were not taken in");
        const StreamingDistances distances{.loadDistance = _loadDistance, .unloadMargin = _unloadMargin, .pathAhead = _pathAhead, .pathBehind = _pathBehind};
        const auto isHeld = [this](size_t piece) {
            const WorldPieceState state = _runs[piece].state;
            // A lost one too: it is tried again only after it was dropped, so not while the focus moves to and fro at the load distance
            return _runs[piece].lost || (state != WorldPieceState::Absent && state != WorldPieceState::Removing && state != WorldPieceState::Failed);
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
            if (PieceRun& run = _runs[wanted.piece]; run.state == WorldPieceState::Absent) {
                run.node = FindOpened(wanted.piece);
                run.state = run.node ? WorldPieceState::Opened : WorldPieceState::Waiting;
            }
        }
        _selectedFocus = focus;
        _reselect = false;
    }

    bool WorldStreamingComponent::Advance(bool now, NodeBudget& budget) {
        auto reads = static_cast<size_t>(eastl::count_if(_runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Reading; }));
        auto downloads = static_cast<size_t>(eastl::count_if(_runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Downloading; }));
        const FileSystem& files = CoreManager::GetFileSystem();

        bool weighed = false;
        for (const StreamingWanted& wanted : _selection.wanted) {
            PieceRun& run = _runs[wanted.piece];
            if ((run.state == WorldPieceState::Waiting || run.state == WorldPieceState::Downloading) && !FetchNodeFiles(wanted.piece, now, downloads)) {
                continue;
            }
            if (run.state == WorldPieceState::Waiting && (now || reads < kMaxReads)) {
                run.read = now ? NodeFileRead::ReadNow(files, run.source.node.ToStringView()) : NodeFileRead::Start(files, run.source.node.ToStringView());
                run.state = WorldPieceState::Reading;
                ++reads;
            } else if (run.state == WorldPieceState::Reading && now && !run.read->IsDone()) {
                run.read = NodeFileRead::ReadNow(files, run.source.node.ToStringView());
            }
            if (run.state == WorldPieceState::Reading && run.read->IsDone()) {
                Make(wanted.piece, budget);
                reads -= run.state != WorldPieceState::Reading ? 1 : 0;
            } else if (run.state == WorldPieceState::Making) {
                Make(wanted.piece, budget);
            }
            if (run.state == WorldPieceState::Preparing && LoadAssets(wanted.piece, now)) {
                run.state = WorldPieceState::Uploading;
                weighed = true;
            }
            // A replay and LoadNow() show the piece in this step: its attach and its first draw make what was not prepared
            if (run.state == WorldPieceState::Uploading) {
                // Both are asked every time, so that they go on side by side
                const bool hasModels = now || PrepareModels(run);
                if (const bool hasNodes = now || PrepareNodes(run); hasModels && hasNodes) {
                    run.state = WorldPieceState::Ready;
                }
            }
        }
        return weighed;
    }

    void WorldStreamingComponent::Make(size_t piece, NodeBudget& budget) {
        PieceRun& run = _runs[piece];
        const bool rootMade = run.state == WorldPieceState::Making;
        if (!budget.Allows(rootMade ? run.read->GetNextChildSize() : 1)) {
            return;
        }
        const String what = Format("World piece {} of '{}'", piece, GetNode().GetName().ToStringView());
        if (!rootMade) {
            run.node = run.read->MakeRoot(what, budget.used);
            if (!run.node) {
                run.read.Reset();
                run.state = WorldPieceState::Failed;
                return;
            }
            PreparePieceNode(*run.node, piece);
            // A cooked file comes whole: its children go into the scene one at a time all the same
            for (auto& child : run.node->TakeLoadedChildren()) {
                run.parts.push_back(eastl::move(child));
            }
            run.state = WorldPieceState::Making;
        }
        for (size_t nodes = run.read->GetNextChildSize(); nodes != 0; nodes = run.read->GetNextChildSize()) {
            if (!budget.Allows(nodes)) {
                return;
            }
            budget.used += nodes;
            run.parts.push_back(run.read->MakeChild(what));
        }
        run.read.Reset();
        AskAssets(run);
    }

    void WorldStreamingComponent::AskAssets(PieceRun& run) {
        _named.clear();
        run.drawn.clear();
        CollectComponentAssets(*run.node, _named, run.drawn);
        for (const auto& part : run.parts) {
            CollectComponentAssets(*part, _named, run.drawn);
        }
        CollectHardAssets(*run.node, _named);
        for (const auto& part : run.parts) {
            CollectHardAssets(*part, _named);
        }
        run.paths.clear();
        AppendNamed(run);
        run.requested = 0;
        run.state = WorldPieceState::Preparing;
        if (!run.paths.empty()) {
            run.group = TakeGroup();
        }
    }

    bool WorldStreamingComponent::FetchNodeFiles(size_t piece, bool now, size_t& downloads) {
        PieceRun& run = _runs[piece];
        if (!run.files) {
            RemoteContent& remote = CoreManager::GetRemoteContent();
            if (!remote.ListsNode(run.source.node)) {
                return true;
            }
            // LoadNow() asks for every wanted piece at once
            if (!now && downloads >= kMaxDownloads && !remote.IsNodeThere(run.source.node)) {
                return false;
            }
            run.files = remote.MakeHold();
            run.files->AddNode(run.source.node);
        }
        if (run.state == WorldPieceState::Downloading) {
            --downloads;
        }
        const RemoteState state = run.files->GetState();
        if (state == RemoteState::Failed) {
            MakeHole(piece);
            return false;
        }
        if (state == RemoteState::Coming) {
            run.state = WorldPieceState::Downloading;
            ++downloads;
            return false;
        }
        run.state = WorldPieceState::Waiting;
        return true;
    }

    bool WorldStreamingComponent::FetchAssetFiles(size_t piece) {
        PieceRun& run = _runs[piece];
        RemoteContent& remote = CoreManager::GetRemoteContent();
        if (!remote.HasIndex()) {
            return true;
        }
        if (!run.files) {
            run.files = remote.MakeHold();
        }
        for (size_t i = run.requested; i < run.paths.size(); ++i) {
            run.files->Add(run.paths[i]);
        }
        return AreFilesThere(piece);
    }

    bool WorldStreamingComponent::AreFilesThere(size_t piece) {
        const RemoteState state = _runs[piece].files->GetState();
        if (state == RemoteState::Failed) {
            MakeHole(piece);
        }
        return state == RemoteState::Ready;
    }

    void WorldStreamingComponent::MakeHole(size_t piece) {
        PieceRun& run = _runs[piece];
        LOG_ERROR("World '{}': piece {} ('{}') is a hole, since '{}' was not downloaded", GetNode().GetName().ToStringView(), piece, run.source.node.ToStringView(),
                  run.files->FindFailed().ToStringView());
        // It has no node in the scene, so nothing of it stays; its files are let go, so that they can be asked for again
        Drop(run);
        run.state = WorldPieceState::Failed;
        run.lost = true;
    }

    bool WorldStreamingComponent::LoadAssets(size_t piece, bool now) {
        PieceRun& run = _runs[piece];
        if (run.group.Empty()) {
            run.assets.clear();
            return true;
        }
        // Nothing moves while a file of the piece is on the way
        if (run.files && !AreFilesThere(piece)) {
            return false;
        }
        if (now) {
            return LoadAssetsNow(piece);
        }
        AssetGroup& group = CoreManager::GetResourceManager().GetGroup(run.group);
        // One round, and one more for every level of what a loaded resource names (the textures of a material)
        while (true) {
            if (run.requested < run.paths.size()) {
                if (!FetchAssetFiles(piece)) {
                    return false;
                }
                group.Add(Span<const PoolString>(run.paths.data() + run.requested, run.paths.size() - run.requested));
                run.requested = run.paths.size();
            }
            if (!group.IsDone()) {
                return false;
            }
            _named.clear();
            group.ForEachLoaded([this](PoolString /*path*/, const IResource& resource) { resource.CollectAssets(_named); });
            AppendNamed(run);
            if (run.paths.size() == run.requested) {
                run.assets.clear();
                group.ForEachLoaded([this, &run](PoolString path, const IResource& resource) { Weigh(run, path, resource); });
                return true;
            }
        }
    }

    bool WorldStreamingComponent::LoadAssetsNow(size_t piece) {
        PieceRun& run = _runs[piece];
        ResourceManager& resources = CoreManager::GetResourceManager();
        // What is on the way is not waited for: the group lets go of it and takes what the blocking load has cached
        resources.ReleaseGroup(run.group);
        AssetGroup& group = resources.GetGroup(run.group);
        run.assets.clear();
        // By index: the list grows with what the loaded resources name
        for (size_t i = 0; i < run.paths.size(); ++i) {
            if (i == run.requested) {
                if (!FetchAssetFiles(piece)) {
                    return false;
                }
                run.requested = run.paths.size();
            }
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
        return true;
    }

    bool WorldStreamingComponent::PrepareModels(PieceRun& run) {
        if (run.drawn.empty()) {
            return true;
        }
        SceneSpatialSystem& spatial = GetScene().GetOrMakeSystem<SceneSpatialSystem>();
        const ResourceCache& cache = CoreManager::GetResourceManager().GetCache();
        run.preparations.resize(run.drawn.size());
        bool prepared = true;
        for (size_t i = 0; i < run.drawn.size(); ++i) {
            // Not a model (the material of a renderer) or not cached (a model that failed): nothing to prepare
            const IntrusivePtr<IResource> resource = cache.Get(run.drawn[i]);
            if (ModelResource* const model = resource ? resource->Cast<ModelResource>() : nullptr) {
                // Every model is asked for, so that their images are decoded side by side
                prepared = spatial.PrepareModel(IntrusivePtr<ModelResource>(model), run.preparations[i]) && prepared;
            }
        }
        return prepared;
    }

    bool WorldStreamingComponent::PrepareNodes(PieceRun& run) {
        Scene& scene = GetScene();
        // Where Attach() would put it now
        run.node->FindTransform()->SetPosition(scene.ToScene(run.source.place));
        const Mat4 above = GetSpatialWorld(GetNode());
        const Mat4 piece = PlaceBelow(above, *run.node);
        bool prepared = PrepareSubtree(scene, *run.node, above);
        for (const IntrusivePtr<SceneNode>& part : run.parts) {
            prepared = PrepareSubtree(scene, *part, piece) && prepared;
        }
        return prepared;
    }

    void WorldStreamingComponent::GiveUpModels(PieceRun& run) {
        if (run.preparations.empty()) {
            return;
        }
        if (SceneSpatialSystem* const spatial = GetScene().FindSystem<SceneSpatialSystem>()) {
            for (auto& preparation : run.preparations) {
                spatial->GiveUp(preparation);
            }
        }
        run.preparations.clear();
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

    bool WorldStreamingComponent::FinishAdding(NodeBudget& budget) {
        // A disabled component takes the piece back at the end of the step, so nothing more goes in
        if (_disabledInStep) {
            return false;
        }
        for (size_t piece = 0; piece < _runs.size(); ++piece) {
            if (_runs[piece].state == WorldPieceState::Adding) {
                Attach(piece, budget);
                if (piece < _runs.size() && _runs[piece].state == WorldPieceState::Adding) {
                    return false;
                }
            }
        }
        return true;
    }

    void WorldStreamingComponent::AttachPieces(NodeBudget& budget) {
        // The one that is half in first, wherever it stands in the order by now: one at a time, so that the hold of the reference checks ends
        if (!FinishAdding(budget)) {
            return;
        }
        // By index, asked anew after Attach(): what a piece runs as it attaches may clear the pieces
        for (size_t i = 0; i < _selection.wanted.size(); ++i) {
            if (const size_t piece = _selection.wanted[i].piece; _runs[piece].state == WorldPieceState::Ready) {
                Attach(piece, budget);
                if (piece < _runs.size() && _runs[piece].state != WorldPieceState::Shown) {
                    return;
                }
            }
        }
    }

    void WorldStreamingComponent::Attach(size_t piece, NodeBudget& budget) {
        const IntrusivePtr<SceneNode> node = _runs[piece].node;
        if (_runs[piece].state == WorldPieceState::Ready) {
            if (!budget.Allows(1)) {
                return;
            }
            ++budget.used;
            // Placed now, since the origin of the scene may have moved since the node was made
            node->FindTransform()->SetPosition(GetScene().ToScene(_runs[piece].source.place));
            node->SetWithheld(true, {});
            if (!_hold) {
                _hold.emplace(GetScene());
            }
            _runs[piece].state = WorldPieceState::Adding;
            // Refused while a subtree leaves (a LoadNow() from what runs in it): the piece is not in, so it goes in at a later update
            if (!GetScene().InsertNode(node, &GetNode())) {
                _runs[piece].state = WorldPieceState::Ready;
                return;
            }
            if (!IsStillAdding(piece, *node)) {
                // A node that attaches is not yet one the scene can take out, so a component that was removed or disabled by what ran in it could not
                if (TryGetNode() == nullptr || !IsEnabled()) {
                    RemoveFromScene(*node);
                }
                return;
            }
        }
        // Somebody else may have taken the node out, and then nothing more goes into it
        while (node->TryGetScene() != nullptr && _runs[piece].nextPart < _runs[piece].parts.size()) {
            PieceRun& run = _runs[piece];
            const size_t nodes = CountSubtreeNodes(*run.parts[run.nextPart]);
            if (!budget.Allows(nodes)) {
                return;
            }
            budget.used += nodes;
            const size_t index = run.nextPart++;
            const IntrusivePtr<SceneNode> part = eastl::move(run.parts[index]);
            if (!GetScene().InsertNode(part, node.Get(), index)) {
                run.parts[index] = part;
                run.nextPart = index;
                return;
            }
            if (!IsStillAdding(piece, *node)) {
                return;
            }
        }
        PieceRun& run = _runs[piece];
        run.parts.clear();
        run.nextPart = 0;
        run.preparations.clear();  // the components of the piece hold its models from here on
        run.state = WorldPieceState::Shown;
        node->SetWithheld(false, {});
    }

    bool WorldStreamingComponent::IsStillAdding(size_t piece, const SceneNode& node) const {
        return !_disabledInStep && TryGetNode() != nullptr && piece < _runs.size() && _runs[piece].node.Get() == &node && _runs[piece].state == WorldPieceState::Adding;
    }

    void WorldStreamingComponent::RemoveDropped(NodeBudget& budget) {
        for (const Leaving& leaving : _leaving) {
            RemoveStep(*leaving.node, budget);
        }
        for (const PieceRun& run : _runs) {
            if (run.state == WorldPieceState::Removing) {
                RemoveStep(*run.node, budget);
            }
        }
    }

    void WorldStreamingComponent::RemoveStep(SceneNode& node, NodeBudget& budget) {
        Scene* const scene = node.TryGetScene();
        if (scene == nullptr || node.IsPendingRemoval()) {
            return;
        }
        node.SetWithheld(true, {});
        const auto& children = node.GetChildren();
        for (size_t i = children.size(); i-- > 0;) {
            SceneNode& child = *children[i];
            if (child.IsPendingRemoval()) {
                continue;
            }
            const size_t nodes = CountSubtreeNodes(child);
            if (!budget.Allows(nodes)) {
                return;
            }
            budget.used += nodes;
            scene->RemoveNodeLater(child);
        }
        if (budget.Allows(1)) {
            ++budget.used;
            scene->RemoveNodeLater(node);
        }
    }

    void WorldStreamingComponent::EndStep() {
        // Nothing updates a disabled component, so what is half in or half out leaves at once: a removal over several updates would never end. Nor
        // would it see the nodes gone, so their assets are let go now
        if (!IsEnabled()) {
            for (PieceRun& run : _runs) {
                if (run.state == WorldPieceState::Adding) {
                    Drop(run);
                }
                if (run.state == WorldPieceState::Removing) {
                    RemoveFromScene(*run.node);
                    Release(run.group);
                    run.files.Reset();
                }
            }
            for (Leaving& leaving : _leaving) {
                RemoveFromScene(*leaving.node);
                Release(leaving.group);
                leaving.files.Reset();
            }
        }
        ReleaseHold();
    }

    void WorldStreamingComponent::ReleaseHold() {
        // One marked for removal counts as gone: the check leaves it out, and a disabled component has no later update to see it leave
        eastl::erase_if(_halfRemoved, [](const IntrusivePtr<SceneNode>& node) { return node->TryGetScene() == nullptr || node->IsPendingRemoval(); });
        const bool adding = eastl::any_of(_runs.begin(), _runs.end(), [](const PieceRun& run) { return run.state == WorldPieceState::Adding; });
        if (!adding && _halfRemoved.empty()) {
            _hold.reset();
        }
    }

    void WorldStreamingComponent::WarnWhenLate(size_t piece, const Vec3d& focus) {
        PieceRun& run = _runs[piece];
        if (run.warnedLate || run.state == WorldPieceState::Shown || run.state == WorldPieceState::Failed || run.state == WorldPieceState::Opened) {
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
        run.lost = false;
        if (run.state == WorldPieceState::Adding) {
            _halfRemoved.push_back(run.node);
        }
        const bool inScene = run.state == WorldPieceState::Shown || run.state == WorldPieceState::Adding;
        run.parts.clear();
        run.nextPart = 0;
        // Before the group goes, so that the cache is the only holder of its models when the release is taken
        GiveUpModels(run);
        if (inScene) {
            run.state = WorldPieceState::Removing;
            return;
        }
        run.read.Reset();
        run.node.Reset();
        Release(run.group);
        run.files.Reset();
        run.state = WorldPieceState::Absent;
    }

    void WorldStreamingComponent::DropAll() {
        for (PieceRun& run : _runs) {
            GiveUpModels(run);
            if (run.state == WorldPieceState::Adding) {
                _halfRemoved.push_back(run.node);
            }
            if (run.state == WorldPieceState::Shown || run.state == WorldPieceState::Adding || run.state == WorldPieceState::Removing) {
                _leaving.push_back({eastl::move(run.node), run.group, eastl::move(run.files)});
            } else {
                Release(run.group);
            }
        }
        _runs.clear();
        _selection.wanted.clear();
        _selection.dropped.clear();
        _dirty = true;  // the runs are by piece index, so nothing selects before the pieces are taken in again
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

    void WorldStreamingComponent::WriteLiveMember(JsonWriter& writer) const {
        const auto writeIndices = [this, &writer](StringView key, WorldPieceState state) {
            writer.Key(key);
            writer.BeginArray();
            for (size_t i = 0; i < _runs.size(); ++i) {
                if (_runs[i].state == state) {
                    writer.Value(static_cast<uint64_t>(i));
                }
            }
            writer.EndArray();
        };
        // What the pieces whose assets are there hold, a shared asset once
        Vector<uint8_t> counted(_assetBytes.size(), 0);
        uint64_t heldBytes = 0;
        for (const PieceRun& run : _runs) {
            if (run.state != WorldPieceState::Uploading && run.state != WorldPieceState::Ready && run.state != WorldPieceState::Adding && run.state != WorldPieceState::Shown &&
                run.state != WorldPieceState::Removing) {
                continue;
            }
            for (const uint32_t asset : run.assets) {
                heldBytes += counted[asset] != 0 ? 0 : _assetBytes[asset];
                counted[asset] = 1;
            }
        }

        writer.Key("live");
        writer.BeginObject();
        writeIndices("failed", WorldPieceState::Failed);
        writer.Member("heldBytes", heldBytes);
        writeIndices("loaded", WorldPieceState::Shown);
        writer.Member("pending", GetPendingCount());
        writer.EndObject();
    }

    SceneNode* WorldStreamingComponent::FindOpened(size_t piece) const {
        const SceneNode* const node = TryGetNode();
        return node != nullptr && piece < _pieces.size() ? FindOpenedBelow(*node, _pieces[piece]) : nullptr;
    }

    bool WorldStreamingComponent::IsPieceNode(const SceneNode& node) const {
        return eastl::any_of(_runs.begin(), _runs.end(), [&node](const PieceRun& run) { return run.node.Get() == &node; }) ||
               eastl::any_of(_leaving.begin(), _leaving.end(), [&node](const Leaving& leaving) { return leaving.node.Get() == &node; });
    }

    void WorldStreamingComponent::SaveRunState(ISerializer& serializer, RunStateNotes& /*notes*/) {
        // What is marked for removal is in no dump
        const auto isDumped = [](const SceneNode* node) { return node != nullptr && node->TryGetScene() != nullptr && !node->IsPendingRemoval(); };
        Vector<StringView> names;
        Vector<uint32_t> shown;
        for (size_t i = 0; i < _runs.size(); ++i) {
            const PieceRun& run = _runs[i];
            if (run.state == WorldPieceState::Opened || !isDumped(run.node.Get())) {
                continue;
            }
            const PoolString name = run.node->GetName();
            names.push_back(name.ToStringView());
            // A node of a replaced list on its way out may have the name, and the two dumped ones could not be told apart
            const bool namesake = eastl::any_of(_leaving.begin(), _leaving.end(), [name](const Leaving& leaving) { return leaving.node->GetName() == name; });
            if (run.state == WorldPieceState::Shown && !namesake) {
                shown.push_back(static_cast<uint32_t>(i));
            }
        }
        for (const Leaving& leaving : _leaving) {
            if (isDumped(leaving.node.Get())) {
                names.push_back(leaving.node->GetName().ToStringView());
            }
        }
        if (names.empty()) {
            return;
        }

        size_t count = shown.size();
        if (serializer.BeginArray(kRunPiecesElement, kRunPieceElement, count)) {
            for (const uint32_t piece : shown) {
                if (serializer.BeginArrayElement()) {
                    serializer.WriteAttribute(kRunIndexAttribute, piece);
                    serializer.EndArrayElement();
                }
            }
            serializer.EndArray();
        }
        count = names.size();
        if (serializer.BeginArray(kRunNodesElement, kRunNodeElement, count)) {
            for (const StringView name : names) {
                if (serializer.BeginArrayElement()) {
                    serializer.WriteAttribute(kRunNameAttribute, name);
                    serializer.EndArrayElement();
                }
            }
            serializer.EndArray();
        }
    }

    bool WorldStreamingComponent::ReadRunState(IDeserializer& deserializer) {
        _keptPieces.clear();
        _keptNodes.clear();
        size_t count = 0;
        if (!deserializer.BeginArray(kRunPiecesElement, kRunPieceElement, count)) {
            return false;
        }
        bool valid = count <= _pieces.size();
        for (size_t i = 0; valid && i < count && deserializer.BeginArrayElement(); ++i) {
            uint32_t piece = 0;
            valid = deserializer.ReadAttribute(kRunIndexAttribute, piece) && piece < _pieces.size();
            _keptPieces.push_back(piece);
            deserializer.EndArrayElement();
        }
        deserializer.EndArray();
        if (!valid || !deserializer.BeginArray(kRunNodesElement, kRunNodeElement, count)) {
            return false;
        }
        for (size_t i = 0; valid && i < count && deserializer.BeginArrayElement(); ++i) {
            String name;
            valid = deserializer.ReadAttribute(kRunNameAttribute, name);
            _keptNodes.push_back(eastl::move(name));
            deserializer.EndArrayElement();
        }
        deserializer.EndArray();
        return valid;
    }

    void WorldStreamingComponent::StartRunState(const IComponent& dumped) {
        if (_streaming) {
            return;
        }
        const IntrusivePtr<WorldStreamingComponent> self(this);
        _streaming = true;
        _disabledInStep = false;
        if (_dirty) {
            TakeInChanges();
        }
        _selection.wanted.clear();
        for (const uint32_t piece : static_cast<const WorldStreamingComponent&>(dumped)._keptPieces) {
            if (piece < _runs.size() && _runs[piece].state == WorldPieceState::Absent) {
                _runs[piece].state = WorldPieceState::Waiting;
                _selection.wanted.push_back({.piece = piece});
            }
        }
        NodeBudget budget{.limit = SIZE_MAX};
        Advance(true, budget);
        AttachPieces(budget);
        EndStep();
        // The list above was no selection
        _reselect = true;
        _streaming = false;
    }

    void WorldStreamingComponent::ApplyRunState(const IComponent& dumped) {
        // A piece whose dumped node is not what its file gives now has lost its own to the load
        for (PieceRun& run : _runs) {
            if (run.state == WorldPieceState::Shown && run.node->TryGetScene() == nullptr) {
                run.node.Reset();
                Release(run.group);
                run.files.Reset();
                run.state = WorldPieceState::Absent;
                _reselect = true;
            }
        }
        Scene& scene = GetScene();
        const Vector<String>& names = static_cast<const WorldStreamingComponent&>(dumped)._keptNodes;
        for (const auto& child : GetNode().GetChildren()) {
            const StringView name = child->GetName().ToStringView();
            if (child->IsGenerated() && !IsPieceNode(*child) && eastl::any_of(names.begin(), names.end(), [name](const String& kept) { return StringView(kept.data(), kept.size()) == name; })) {
                scene.RemoveNodeLater(*child);
            }
        }
    }

    void WorldStreamingComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        const FileSystem* const files = problems.GetFiles();
        for (size_t i = 0; i < _pieces.size(); ++i) {
            const WorldPiece& piece = _pieces[i];
            if (piece.node.Empty()) {
                problems.Add(ContentSeverity::Error, "pieces", Format("piece {} names no node file", i));
            } else if (files != nullptr && !CoreManager::GetRemoteContent().ListsNode(piece.node)) {
                // What a web page has not downloaded yet is not looked for
                const std::expected<NodeFileLocation, String> found = FindNodeFile(*files, piece.node.ToStringView());
                if (!found || found->file.Empty()) {
                    const StringView reason = found ? StringView("the node file does not exist") : StringView(found.error());
                    problems.Add(ContentSeverity::Error, "pieces", Format("piece {}, '{}': {}", i, piece.node.ToStringView(), reason));
                }
            }
            if (!IsFiniteAndNotNegative(piece.radius)) {
                problems.Add(ContentSeverity::Error, "pieces", Format("the radius of piece {} must be a number from 0 up", i));
            }
            if (FindOpenedBelow(node, piece) != nullptr) {
                problems.Add(ContentSeverity::Warning, "pieces", Format("piece {}, '{}', is opened: the scene keeps it in memory, and streaming does not drop it", i, piece.node.ToStringView()));
            }
        }

        problems.RequireNotNegative(_loadDistance, "loadDistance", "loadDistance");
        problems.RequireNotNegative(_unloadMargin, "unloadMargin", "unloadMargin");
        problems.RequireNotNegative(_pathAhead, "pathAhead", "pathAhead");
        problems.RequireNotNegative(_pathBehind, "pathBehind", "pathBehind");
        problems.RequireNotNegative(_budgetMB, "budgetMB", "budgetMB");
        if (_nodesPerFrame < 0) {
            problems.Add(ContentSeverity::Error, "nodesPerFrame", "nodesPerFrame is negative");
        }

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
