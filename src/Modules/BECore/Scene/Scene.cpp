#include "Scene.h"

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneCamera2DSystem.h>
#include <BECore/Scene/SceneDrawSystem.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Time/Time.h>
#include <Events/SceneEvents.h>
#include <Generated/Scene.gen.hpp>

namespace BECore {

    Scene::~Scene() {
        if (_rootNode) {
            ++_removingSubtrees;
            _rootNode->NotifyDetachedSubtree();
            --_removingSubtrees;
        }
        // One at a time from the end: a system made later may use an earlier one
        while (!_systems.empty()) {
            _systems.pop_back();
        }
        const auto forget = [](auto&& self, SceneNode& node) -> void {
            // A node without a scene has no cached place
            if (TransformComponent* const transform = node.FindTransform()) {
                transform->InvalidateWorld();
            }
            node._scene = nullptr;
            for (const auto& child : node._children) {
                self(self, *child);
            }
        };
        if (_rootNode) {
            forget(forget, *_rootNode);
        }
    }

    void Scene::Initialize() {
        InvalidateDrawOrder();
        _rootNode = BECore::New<SceneNode>();
        _rootNode->_name = "Root"_intern;
        _rootNode->_scene = this;
        _ids.Invalidate();

        // A copy: an OnAttached() that removes a node takes it out of _nodes under these loops
        const Vector<IntrusivePtr<SceneNode>> loaded = _nodes;

        // The whole tree stands while it is checked, so a reference reaches a node that stands after its owner
        for (auto& node : loaded) {
            node->_parent = _rootNode.Get();
            node->LinkSubtree();
            _rootNode->_children.push_back(node);
            _rootNode->MarkChildrenChanged();
        }
        CheckReferences(*_rootNode);
        // Then the nodes join one at a time, which is how their components see the children of the root; references find all of them
        _rootNode->_children.clear();
        _rootNode->MarkChildrenChanged();
        for (auto& node : loaded) {
            _ids.Join(*node);
        }
        for (auto& node : loaded) {
            node->AttachSubtree(this, _rootNode.Get());
            _rootNode->_children.push_back(node);
            _rootNode->MarkChildrenChanged();
            _ids.Joined(*node);
        }
    }

    void Scene::AttachChild(const IntrusivePtr<SceneNode>& node, SceneNode& parent, size_t index) {
        InvalidateDrawOrder();
        node->_parent = &parent;
        node->LinkSubtree();
        if (_referenceCheckHolds != 0) {
            _uncheckedNodes.push_back(node);
        } else {
            // Among the children for the check, so the paths it reports are those the nodes are about to have
            const auto at = parent._children.begin() + static_cast<ptrdiff_t>(eastl::min(index, parent._children.size()));
            const auto checked = parent._children.insert(at, node);
            parent.MarkChildrenChanged();
            _ids.Attached(*node);
            CheckReferences(*node);
            parent._children.erase(checked);
            parent.MarkChildrenChanged();
        }

        _ids.Join(*node);
        node->AttachSubtree(this, &parent);
        // Counted after the wiring: a component may have made children of the parent meanwhile
        const size_t place = eastl::min(index, parent._children.size());
        parent._children.insert(parent._children.begin() + static_cast<ptrdiff_t>(place), node);
        parent.MarkChildrenChanged();
        _ids.Joined(*node);
        // With what the wiring gave the subtree
        _ids.Attached(*node);
        // A write above it during the wiring did not find it among the children
        node->InvalidateWorlds();
    }

    Scene::ReferenceCheckHold::ReferenceCheckHold(Scene& scene) : _scene(&scene) {
        ++scene._referenceCheckHolds;
    }

    Scene::ReferenceCheckHold::ReferenceCheckHold(ReferenceCheckHold&& other) noexcept : _scene(eastl::exchange(other._scene, nullptr)) {}

    Scene::ReferenceCheckHold::~ReferenceCheckHold() {
        if (_scene != nullptr && --_scene->_referenceCheckHolds == 0) {
            _scene->CheckHeldReferences();
        }
    }

    void Scene::CheckHeldReferences() {
        // Taken first: loading an asset may run code that inserts
        const Vector<IntrusivePtr<SceneNode>> unchecked = eastl::move(_uncheckedNodes);
        _uncheckedNodes.clear();
        for (const IntrusivePtr<SceneNode>& node : unchecked) {
            // One below another of them is checked with that one
            const bool covered = eastl::any_of(unchecked.begin(), unchecked.end(), [&node](const IntrusivePtr<SceneNode>& other) { return node->IsDescendantOf(*other); });
            if (!covered && IsInTree(*node) && !node->IsPendingRemoval()) {
                CheckReferences(*node);
            }
        }
    }

    void Scene::CheckReferences(SceneNode& subtree) const {
        Vector<ReferenceProblem> problems;
        FindReferenceProblems(subtree, ReferenceCheck::Load, problems);
        for (const ReferenceProblem& problem : problems) {
            LOG_ERROR("Scene '{}': node '{}', {}{}{}: {}", _name.CStr(), problem.nodePath, problem.component, problem.component.empty() ? "" : ".", problem.field, problem.message);
        }
    }

    SceneNode* Scene::FindNodeByReferenceId(const SceneNode& scope, StringView id) const {
        return _rootNode ? _ids.Find(*_rootNode, scope, id) : nullptr;
    }

    uint32_t* Scene::GetFirstFreeIdNumber(const SceneNode& scope, StringView base) {
        return _rootNode ? &_ids.FirstFreeNumber(*_rootNode, scope, base) : nullptr;
    }

    void Scene::ForEachDuplicateReferenceId(FunctionRef<void(SceneNode& first, SceneNode& later, PoolString id)> report) const {
        if (_rootNode) {
            _ids.ForEachDuplicate(*_rootNode, report);
        }
    }

    void Scene::Update() {
        BE_PROFILE_SCOPE("Scene::Update");
        BE_MEM_TAG(Scene);
        ++_updateDepth;
        FlushRemovals();
        if (_viewVersion != _announcedViewVersion) {
            _announcedViewVersion = _viewVersion;
            SceneEvents::SceneViewChangedEvent::Emit(this, GetActiveView());
        }
        const Time& time = CoreManager::GetTime();
        // Read once: a handler that switches the active scene does not cut the pass in progress
        const bool active = IsActive();
        // Never inside a nested call: a pass under way may hold positions
        if (active && _updateDepth == 1 && !_originFocuses.empty()) {
            ShiftOriginWhenFar();
        }
        const SceneEvents::SceneFixedUpdateEvent fixedEvent(time.GetFixedDeltaTime());
        const SceneEvents::SceneSimulationEvent simulationEvent(time.GetFixedDeltaTime());
        for (uint32_t step = 0; step < time.GetFixedStepCount(); ++step) {
            {
                BE_PROFILE_SCOPE("SceneFixedUpdateEvent");
                if (active) {
                    _fixedUpdaters.Run(&fixedEvent);
                }
                SceneEvents::SceneFixedUpdateEvent::Emit(time.GetFixedDeltaTime());
            }
            // A body that a fixed handler removed is gone before the simulation steps
            FlushRemovals();
            {
                BE_PROFILE_SCOPE("SceneSimulationEvent");
                if (active) {
                    _simulationUpdaters.Run(&simulationEvent);
                }
                SceneEvents::SceneSimulationEvent::Emit(time.GetFixedDeltaTime());
            }
            FlushRemovals();
        }
        {
            BE_PROFILE_SCOPE("SceneUpdateEvent");
            if (active) {
                const SceneEvents::SceneUpdateEvent frameEvent(time.GetDeltaTime());
                _frameUpdaters.Run(&frameEvent);
            }
            SceneEvents::SceneUpdateEvent::Emit(time.GetDeltaTime());
        }
        FlushRemovals();
        --_updateDepth;
    }

    void Scene::RemoveNodeLater(SceneNode& node) {
        if (&node == _rootNode.Get() || !IsLiveNode(node) || node.IsPendingRemoval()) {
            return;
        }
        node._pendingRemoval = true;
        node.SetVisible(false);
        _pendingRemovals.emplace_back(&node);
    }

    void Scene::FlushRemovals() {
        if (_updateDepth != 1 || _pendingRemovals.empty()) {
            return;
        }
        for (SceneUpdateList* const list : {&_frameUpdaters, &_fixedUpdaters, &_simulationUpdaters}) {
            list->HoldCompaction();
        }
        // By index: an OnDetached() may ask for more, which grows the queue
        for (size_t i = 0; i < _pendingRemovals.size(); ++i) {
            const IntrusivePtr<SceneNode> node = eastl::move(_pendingRemovals[i]);
            // Somebody else may have taken it out meanwhile
            if (IsLiveNode(*node)) {
                node->GetParent()->RemoveChild(node.Get());
            }
        }
        _pendingRemovals.clear();
        for (SceneUpdateList* const list : {&_frameUpdaters, &_fixedUpdaters, &_simulationUpdaters}) {
            list->ReleaseCompaction();
        }
    }

    void Scene::Draw() {
        BE_PROFILE_SCOPE("Scene::Draw");
        const FrameStatsCollector::StageScope stage(CoreManager::GetFrameStats(), FrameStage::SceneDraw);
        if (!_rootNode) {
            return;
        }

        ++_drawPass;

        // The view, its fit and the camera follow the output size of every frame, so a resized window or viewport needs no event. The pick comes first:
        // everything drawn below (and every canvas that lays out) reads the active view.
        IRenderer* renderer = CoreManager::GetRenderer().Get();
        _drawOutputSize = renderer ? Vec2{renderer->GetOutputWidth(), renderer->GetOutputHeight()} : Vec2{};
        PickView(_drawOutputSize.x, _drawOutputSize.y);
        const ActiveSceneView view = GetActiveView();
        _viewTransform = {};
        _cameraTransform = {};
        if (renderer) {
            _cameraTransform = FindCameraTransform(view);
            _viewTransform = ViewTransform::Fit(view.width, view.height, _drawOutputSize.x, _drawOutputSize.y).Compose(_cameraTransform);
            renderer->SetViewTransform(_viewTransform);
        }

        // The 3D pass comes first: every 2D draw of the scene, whatever its layer, is over it
        if (SceneSpatialSystem* const spatial = FindSystem<SceneSpatialSystem>()) {
            spatial->Draw();
        }
        // While the scenes are edited, what a component writes in this pass is noted: a save leaves it out
        DrawWriteLedger& drawn = CoreManager::GetDrawWriteLedger();
        drawn.BeginDraw(*this);
        SceneDrawSystem::Run(*this);
        drawn.EndDraw(*this);

        if (renderer) {
            for (const SystemEntry& entry : _systems) {
                entry.system->DrawOverlay(*renderer);
            }
            // Widgets and ImGui draw in output pixels, so the scene's transform must not leak out of its pass.
            renderer->SetViewTransform({});
        }
    }

    TypedRef SceneSystem::GetScriptObject() {
        return {};
    }

    TypedRef Scene::FindScriptObject(StringView typeName) const {
        for (const SystemEntry& entry : _systems) {
            const TypedRef object = entry.system->GetScriptObject();
            if (object && object.type->Name() == typeName) {
                return object;
            }
        }
        return {};
    }

    void Scene::VisitPickShapes(FunctionRef<void(const IComponent&)> visit) const {
        for (const SystemEntry& entry : _systems) {
            entry.system->VisitPickShapes(visit);
        }
    }

    Optional<ScenePickShape> Scene::FindPickShape(const IComponent& component, const Ray3& ray, float reach) const {
        for (const SystemEntry& entry : _systems) {
            if (const Optional<ScenePickShape> shape = entry.system->FindPickShape(component, ray, reach)) {
                return shape;
            }
        }
        return {};
    }

    namespace {

        constexpr float kFrameMargin = 1.1f;  // of a framed rect, so that it does not touch the edges

        // A node is drawn before the target when its layer is lower, or when it has the target's layer and the walk (scene order) reaches it first.
        // A draw group moves whole subtrees, so a walk that meets one gives up.
        struct RankWalk {
            const SceneNode* target = nullptr;
            int32_t targetLayer = 0;
            int32_t rank = 0;
            bool found = false;
            bool grouped = false;

            void Visit(const SceneNode& node) {
                grouped = grouped || node.IsDrawGroup();
                if (grouped) {
                    return;
                }
                if (&node == target) {
                    found = true;
                } else if (node.GetLayer() < targetLayer || (node.GetLayer() == targetLayer && !found)) {
                    ++rank;
                }
                for (const auto& child : node.GetChildren()) {
                    Visit(*child);
                }
            }
        };

    }  // namespace

    int32_t Scene::GetDrawRank(const SceneNode& node) const {
        if (!_rootNode) {
            return 0;
        }
        if (_drawRanksValid && node._scene == this) {
            // The layer is the one thing a node's item could hold that differs from the node itself (a field written without SetLayer())
            const int32_t rank = node._drawRank;
            if (rank >= 0 && static_cast<size_t>(rank) < _drawList.items.size()) {
                const SceneDrawItem& item = _drawList.items[static_cast<size_t>(rank)];
                if (item.node == &node && item.layer == node.GetLayer()) {
                    return rank;
                }
            }
        }
        RankWalk walk;
        walk.target = &node;
        walk.targetLayer = node.GetLayer();
        walk.Visit(*_rootNode);
        if (!walk.grouped) {
            return walk.found ? walk.rank : 0;
        }
        SceneDrawSystem::BuildItems(*_rootNode, _rankList);
        const auto at = eastl::find_if(_rankList.items.begin(), _rankList.items.end(), [&node](const SceneDrawItem& item) { return item.node == &node; });
        return at == _rankList.items.end() ? 0 : static_cast<int32_t>(at - _rankList.items.begin());
    }

    int32_t Scene::GetInputOrder(const IComponent& component) const {
        const SceneNode& node = component.GetNode();
        const auto& components = node.GetComponents();
        const auto at = eastl::find_if(components.begin(), components.end(), [&component](const IntrusivePtr<IComponent>& other) { return other.Get() == &component; });
        const int32_t index = at == components.end() ? 0 : static_cast<int32_t>(at - components.begin());
        return GetDrawRank(node) * kMaxComponentsPerNode + eastl::min(index, kMaxComponentsPerNode - 1);
    }

    uint32_t Scene::GetDrawPass() const {
        return _drawPass;
    }

    void Scene::NodeIdsChanged(PassKey<SceneNode>) {
        _ids.Invalidate();
    }

    void Scene::NodeOrderChanged(PassKey<SceneNode>) {
        InvalidateDrawOrder();
    }

    void Scene::ComponentsChanged(const IComponent& component, PassKey<SceneNode>) {
        ASSERT(!_drawing, "A component was added or removed while the scene was drawing");
        if (component.IsDrawGroup()) {
            InvalidateDrawOrder();
        } else {
            _drawListValid = false;
        }
    }

    void Scene::NodeVisibilityChanged(PassKey<SceneNode>) {
        ASSERT(!_drawing, "The visibility or the editor flags of a node were changed while the scene was drawing");
        _drawListValid = false;
    }

    bool Scene::IsDrawListValid() const {
        return _drawListValid;
    }

    void Scene::InvalidateDrawOrder() {
        ASSERT(!_drawing, "The draw order of the nodes was changed while the scene was drawing");
        _drawRanksValid = false;
        _drawListValid = false;
    }

    void Scene::DrawRanksWritten(PassKey<SceneDrawSystem>) {
        for (size_t rank = 0; rank < _drawList.items.size(); ++rank) {
            _drawList.items[rank].node->_drawRank = static_cast<int32_t>(rank);
        }
        _drawRanksValid = true;
    }

    void Scene::WorldResolved(PassKey<TransformComponent>) {
        ++_worldResolves;
    }

    uint64_t Scene::GetWorldResolves() const {
        return _worldResolves;
    }

    uint32_t Scene::GetDrawListBuilds() const {
        return _drawListBuilds;
    }

    SceneDrawList& Scene::GetDrawList(PassKey<SceneDrawSystem>) {
        return _drawList;
    }

    const SceneDrawList& Scene::GetDrawList() const {
        return _drawList;
    }

    void Scene::DrawListBuilt(PassKey<SceneDrawSystem>) {
        _drawListValid = true;
        ++_drawListBuilds;
    }

    void Scene::SetDrawing(bool drawing, PassKey<SceneDrawSystem>) {
        _drawing = drawing;
    }

    void Scene::PickView(float outputWidth, float outputHeight) {
        int32_t index = 0;
        if (_viewOverride && *_viewOverride >= -1 && *_viewOverride < static_cast<int32_t>(_viewVariants.size())) {
            index = *_viewOverride;
        } else {
            index = SceneViewSelector::Pick(_viewWidth, _viewHeight, _viewVariants, outputWidth, outputHeight).index;
        }
        if (index != _activeViewIndex) {
            _activeViewIndex = index;
            ++_viewVersion;
        }
    }

    ActiveSceneView Scene::GetActiveView() const {
        if (_activeViewIndex >= 0 && static_cast<size_t>(_activeViewIndex) < _viewVariants.size()) {
            const SceneViewVariant& variant = _viewVariants[static_cast<size_t>(_activeViewIndex)];
            return {variant.name, variant.width, variant.height, _activeViewIndex};
        }
        return {PoolString{}, _viewWidth, _viewHeight, -1};
    }

    uint32_t Scene::GetViewVersion() const {
        return _viewVersion;
    }

    Span<const SceneViewVariant> Scene::GetViewVariants() const {
        return {_viewVariants.data(), _viewVariants.size()};
    }

    void Scene::TakeViewFields(const Scene& from) {
        if (_viewWidth == from._viewWidth && _viewHeight == from._viewHeight && _viewVariants == from._viewVariants) {
            return;
        }
        _viewWidth = from._viewWidth;
        _viewHeight = from._viewHeight;
        _viewVariants = from._viewVariants;
        // The next Draw() picks among the new variants; listeners hear of the change even when the picked index stays
        ++_viewVersion;
    }

    void Scene::SetViewOverride(Optional<int32_t> index) {
        _viewOverride = index;
    }

    void Scene::SetCamera2DIgnored(bool ignored) {
        _camera2DIgnored = ignored;
    }

    ViewTransform Scene::FindCameraTransform(const ActiveSceneView& view) const {
        // As ViewTransform::Fit(): a view with one side only is no view size
        const bool sized = view.width > 0.0f && view.height > 0.0f;
        const Vec2 size = sized ? Vec2{view.width, view.height} : _drawOutputSize;
        if (const Optional<Rect>& frame = _shot.frame2D; frame && frame->w > 0.0f && frame->h > 0.0f) {
            const float zoom = std::min(size.x / frame->w, size.y / frame->h) / kFrameMargin;
            return ViewTransform::Camera(frame->x + frame->w * 0.5f, frame->y + frame->h * 0.5f, zoom, size.x, size.y);
        }
        const SceneCamera2DSystem* const cameras = _camera2DIgnored ? nullptr : FindSystem<SceneCamera2DSystem>();
        return cameras != nullptr ? cameras->FindViewTransform(size) : ViewTransform{};
    }

    float Scene::GetViewWidth() const {
        return GetActiveView().width;
    }

    float Scene::GetViewHeight() const {
        return GetActiveView().height;
    }

    float Scene::ScreenToSceneX(float outputX) const {
        return _viewTransform.ToViewX(outputX);
    }

    float Scene::ScreenToSceneY(float outputY) const {
        return _viewTransform.ToViewY(outputY);
    }

    const ViewTransform& Scene::GetViewTransform() const {
        return _viewTransform;
    }

    const ViewTransform& Scene::GetCameraTransform() const {
        return _cameraTransform;
    }

    bool Scene::IsActive() const {
        return _active;
    }

    void Scene::SetActive(bool active, PassKey<SceneManager>) {
        _active = active;
    }

    SceneNode& Scene::GetRootNode() {
        return *_rootNode;
    }

    PoolString Scene::GetName() const {
        return _name;
    }

    void Scene::PrepareForSave() {
        if (_rootNode) {
            _nodes.clear();
            for (const auto& child : _rootNode->_children) {
                if (!child->IsGenerated()) {
                    _nodes.push_back(child);
                }
            }
        }
    }

    IntrusivePtr<SceneNode> Scene::CreateNode(PoolString name, SceneNode* parent) {
        InvalidateDrawOrder();
        auto node = BECore::New<SceneNode>();
        node->_name = name;
        node->_scene = this;
        node->_generated = true;

        SceneNode* targetParent = parent ? parent : _rootNode.Get();
        if (targetParent) {
            node->_parent = targetParent;
            targetParent->_children.push_back(node);
            targetParent->MarkChildrenChanged();
        }

        return node;
    }

    IntrusivePtr<SceneNode> Scene::InstantiateNode(pugi::xml_node reference, NodeFileLoaderRef loader, SceneNode* parent, size_t index) {
        const String ref = reference.attribute(kNodeRefAttribute.data()).as_string();
        const auto fail = [&](StringView reason) {
            LOG_ERROR("Scene '{}': cannot instantiate '{}': {}", _name.CStr(), ref, reason);
            return IntrusivePtr<SceneNode>{};
        };

        if (!_rootNode) {
            return fail("the scene is not initialized");
        }
        SceneNode* const target = parent ? parent : _rootNode.Get();
        if (!IsLiveNode(*target)) {
            return fail("the parent is not a node of this scene");
        }
        // Before the node file is read; InsertNode() below would refuse too
        if (_removingSubtrees != 0) {
            return fail("a subtree is being removed");
        }

        pugi::xml_document expanded;
        String error;
        Vector<String> warnings;
        NestedNodeFindings nested;
        if (!ExpandNodeReference(reference, loader, true, expanded, error, &warnings, &nested)) {
            return fail(error);
        }
        for (const String& dropped : nested.errors) {
            LOG_ERROR("Scene '{}': instance of '{}': {}", _name.CStr(), ref, dropped);
        }
        for (const auto* skipped : {&warnings, &nested.warnings}) {
            for (const String& warning : *skipped) {
                LOG_WARNING("Scene '{}': instance of '{}': {}", _name.CStr(), ref, warning);
            }
        }

        auto node = DeserializeNode(expanded.document_element(), Format("{} instance of {}", _name.CStr(), ref));
        node->_generated = true;
        // The caller may make the node authored, and a save must not write what was left out as removed
        if (InsertNode(node, target, index)) {
            _cutByLimit = _cutByLimit || nested.cutByLimit;
            AddUnloadedReferences(eastl::move(nested.unloaded));
        }
        return node;
    }

    void Scene::AddUnloadedReferences(Vector<UnloadedReference> references) {
        for (UnloadedReference& dropped : references) {
            // None of them stands in the text of the scene, and instances made again and again add nothing new
            dropped.scene = _name.CStr();
            dropped.inText = false;
            const bool known = eastl::any_of(_unloadedReferences.begin(), _unloadedReferences.end(),
                                             [&dropped](const UnloadedReference& held) { return held.element == dropped.element && held.chain == dropped.chain; });
            if (!known) {
                _unloadedReferences.push_back(eastl::move(dropped));
            }
        }
    }

    IntrusivePtr<SceneNode> Scene::InstantiateNode(StringView ref, SceneNode* parent, size_t index) {
        pugi::xml_document document;
        document.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(String(ref).c_str());
        return InstantiateNode(document.document_element(), MakeFileSystemNodeLoader(CoreManager::GetFileSystem()), parent, index);
    }

    IntrusivePtr<SceneNode> Scene::InstantiateNode(const XmlNode& reference, SceneNode* parent, size_t index) {
        return InstantiateNode(reference.GetPugiNode(), MakeFileSystemNodeLoader(CoreManager::GetFileSystem()), parent, index);
    }

    bool Scene::IsLiveNode(const SceneNode& node) const {
        return node._scene == this && IsInTree(node);
    }

    bool Scene::IsInTree(const SceneNode& node) const {
        const SceneNode* top = &node;
        while (top->_parent != nullptr) {
            top = top->_parent;
        }
        return top == _rootNode.Get();
    }

    bool Scene::InsertNode(IntrusivePtr<SceneNode> node, SceneNode* parent, size_t index) {
        SceneNode* const target = parent ? parent : _rootNode.Get();
        if (!_rootNode || !node || node->_scene != nullptr || node->_parent != nullptr || !IsLiveNode(*target)) {
            return false;
        }
        if (RefusesWhileRemoving("an insert")) {
            return false;
        }

        AttachChild(node, *target, index);
        return true;
    }

    bool Scene::MoveNode(SceneNode& node, SceneNode* newParent, size_t index) {
        SceneNode* const target = newParent ? newParent : _rootNode.Get();
        if (!_rootNode || &node == _rootNode.Get() || !IsLiveNode(node) || node._parent == nullptr || !IsLiveNode(*target)) {
            return false;
        }
        if (target == &node || target->IsDescendantOf(node) || RefusesWhileRemoving("a move")) {
            return false;
        }

        InvalidateDrawOrder();
        auto& oldSiblings = node._parent->_children;
        const auto it = eastl::find_if(oldSiblings.begin(), oldSiblings.end(), [&node](const IntrusivePtr<SceneNode>& child) { return child.Get() == &node; });
        if (it == oldSiblings.end()) {
            return false;
        }
        IntrusivePtr<SceneNode> held = *it;  // keeps the node alive between the two lists
        oldSiblings.erase(it);
        node._parent->MarkChildrenChanged();

        const size_t place = eastl::min(index, target->_children.size());
        target->_children.insert(target->_children.begin() + static_cast<ptrdiff_t>(place), held);
        target->MarkChildrenChanged();
        node._parent = target;
        node.InvalidateWorlds();
        _ids.SubtreeChanged(node);
        ++_moveCount;
        return true;
    }

    namespace {

        /// The first of `<prefix><postfix>`, `<prefix> 2<postfix>`, `<prefix> 3<postfix>`, ... that no child of @p parent is called
        PoolString FreeSiblingName(const SceneNode& parent, const String& prefix, const char* postfix) {
            const auto taken = [&parent](PoolString name) {
                return eastl::any_of(parent.GetChildren().begin(), parent.GetChildren().end(), [name](const IntrusivePtr<SceneNode>& child) { return child->GetName() == name; });
            };
            PoolString name = PoolString::Intern(Format("{}{}", prefix.c_str(), postfix).c_str());
            for (uint32_t number = 2; taken(name); ++number) {
                name = PoolString::Intern(Format("{} {}{}", prefix.c_str(), number, postfix).c_str());
            }
            return name;
        }

        /// A detached copy of @p node read from its inline XML: without what kNodeCopyOptions leaves out, its instances still instances
        IntrusivePtr<SceneNode> ReadNodeCopy(const SceneNode& node, PoolString scene) {
            pugi::xml_document document;
            AppendNodeElement(document, node, kNodeCopyOptions);
            return DeserializeNode(document.document_element(), Format("{} copy of {}", scene.CStr(), node.GetName().CStr()));
        }

    }  // namespace

    PoolString Scene::MakeUniqueSiblingName(const SceneNode& parent, StringView base) const {
        return FreeSiblingName(parent, String(base.data(), base.size()), "");
    }

    IntrusivePtr<SceneNode> Scene::DuplicateNode(const SceneNode& node) {
        SceneNode* const parent = node.GetParent();
        if (!_rootNode || &node == _rootNode.Get() || parent == nullptr || !IsLiveNode(node) || !IsLiveNode(*parent)) {
            return {};
        }
        if (RefusesWhileRemoving("a copy of a node")) {
            return {};
        }

        auto copy = ReadNodeCopy(node, _name);
        copy->SetName(FreeSiblingName(*parent, Format("{} (copy", node.GetName().CStr()), ")"));
        (void)RenameCopiedIds(node, *copy);

        const auto at = eastl::find_if(parent->_children.begin(), parent->_children.end(), [&node](const IntrusivePtr<SceneNode>& child) { return child.Get() == &node; });
        AttachChild(copy, *parent, at == parent->_children.end() ? kAppend : static_cast<size_t>(at - parent->_children.begin()) + 1);
        return copy;
    }

    IntrusivePtr<SceneNode> Scene::CopyNode(const SceneNode& source, SceneNode& parent, size_t index, PoolString name, CopiedTextIntern intern) {
        if (!_rootNode || &source == _rootNode.Get() || !IsLiveNode(source) || !IsLiveNode(parent)) {
            return {};
        }
        if (RefusesWhileRemoving("a copy of a node")) {
            return {};
        }

        auto copy = ReadNodeCopy(source, _name);
        copy->_generated = true;
        if (!name.Empty()) {
            copy->SetName(name);
        }
        if (!RenameCopiedIds(source, *copy, &parent, CopiedIdBase::Unnumbered, intern)) {
            return {};
        }
        AttachChild(copy, parent, index);
        return copy;
    }

    void Scene::ClearEditorFlags() {
        if (!_rootNode) {
            return;
        }
        const auto clear = [](auto&& self, SceneNode& node) -> void {
            node.SetEditorFlags(EditorFlags::None);
            for (const auto& child : node.GetChildren()) {
                self(self, *child);
            }
        };
        clear(clear, *_rootNode);
    }

    void Scene::BeginSubtreeRemoval(PassKey<SceneNode>) {
        ++_removingSubtrees;
    }

    void Scene::EndSubtreeRemoval(PassKey<SceneNode>) {
        --_removingSubtrees;
    }

    bool Scene::RefusesWhileRemoving(StringView edit) const {
        if (_removingSubtrees == 0) {
            return false;
        }
        LOG_ERROR("Scene '{}': {} is refused while a subtree is being removed", _name.CStr(), edit);
        return true;
    }

    void Scene::NodeRemoved(SceneNode& node, PassKey<SceneNode>) {
        InvalidateDrawOrder();
        _ids.SubtreeChanged(node);
        ReleaseSubtree(node);
        const auto leaves = [&node](const IntrusivePtr<SceneNode>& held) { return held.Get() == &node || held->IsDescendantOf(node); };
        eastl::erase_if(_nodes, leaves);
        // Nothing removed is checked, and a hold that lasts would keep it alive
        eastl::erase_if(_uncheckedNodes, leaves);
    }

    void Scene::AddUpdater(SceneUpdateKind kind, IComponent& component, SceneUpdateInvoker invoke, PassKey<IComponent>) {
        // A node that RemoveChild() took out keeps its scene (and so does a child made under it), but no exit of the list would ever reach its components
        if (!IsInTree(component.GetNode())) {
            return;
        }
        GetUpdateList(kind).Add(component, invoke);
    }

    void Scene::RemoveUpdaters(IComponent& component, PassKey<SceneNode>) {
        DropUpdaters(component);
    }

    void Scene::MoveUpdatersToEnd(const IComponent& component, PassKey<SceneNode>) {
        _frameUpdaters.MoveToEnd(component);
        _fixedUpdaters.MoveToEnd(component);
        _simulationUpdaters.MoveToEnd(component);
    }

    void Scene::DropUpdaters(IComponent& component) {
        // The lists scan every entry: a scene with no updating component pays nothing for an edit
        if (_frameUpdaters.IsEmpty() && _fixedUpdaters.IsEmpty() && _simulationUpdaters.IsEmpty()) {
            return;
        }
        _frameUpdaters.Remove(component);
        _fixedUpdaters.Remove(component);
        _simulationUpdaters.Remove(component);
    }

    size_t Scene::GetUpdaterCount(SceneUpdateKind kind) const {
        switch (kind) {
            case SceneUpdateKind::Frame:
                return _frameUpdaters.GetCount();
            case SceneUpdateKind::Fixed:
                return _fixedUpdaters.GetCount();
            case SceneUpdateKind::Simulation:
                return _simulationUpdaters.GetCount();
        }
        return 0;
    }

    SceneUpdateList& Scene::GetUpdateList(SceneUpdateKind kind) {
        switch (kind) {
            case SceneUpdateKind::Frame:
                return _frameUpdaters;
            case SceneUpdateKind::Fixed:
                return _fixedUpdaters;
            case SceneUpdateKind::Simulation:
                break;
        }
        return _simulationUpdaters;
    }

    void Scene::ReleaseSubtree(SceneNode& node) {
        for (const auto& child : node.GetChildren()) {
            ReleaseSubtree(*child);
        }
        for (const auto& component : node.GetComponents()) {
            DropUpdaters(*component);
        }
    }

}  // namespace BECore
