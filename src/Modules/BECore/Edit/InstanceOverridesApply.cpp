// The way of the items of InstanceOverrides into the node files of their instances: the fields by one write per node and component, the rest by a splice
// into the form of a node.

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/EditInternal.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileStructure.h>
#include <BECore/Scene/NodeFileWrites.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kElementsField = "elements";
        constexpr StringView kPartsField = "components";

        constexpr const char* kItemIsGone = "the node no longer differs from its node file there";
        constexpr const char* kNodeIsGone = "the node is no longer in the scene";
        constexpr const char* kNotInScene = "the thing is no longer in the scene";
        constexpr const char* kHoldsComponent = "the node file holds a component of that class: it was moved, so apply its removal first, or revert one of the two";
        constexpr const char* kGuessedPair = "the node differs from the node file in more than one of these scripts, so which of the file's is which cannot be told: undo the change of the one "
                                             "that stays, apply the removal, then make the change again";
        constexpr const char* kGuessedChild = "the children of this name that stay differ from the node file, so which of the file's is which cannot be told: change the node file itself";
        constexpr const char* kUntoldRemoval = "the node lacks more of these than were removed here, so which one was removed cannot be told: remove it in the node file";
        constexpr const char* kLacked = "the scene file already lacks one of these, so which of the file's this one is cannot be told: change it in the node file";
        constexpr const char* kTakenByAnother = "another instance of the node file removes or moves this script in the same apply, so the change of this one is not written";
        constexpr const char* kMoveNotAdded = "the move is not written, since the script cannot be added at its new place";
        constexpr const char* kMoveNotRemoved = "the move is not written, since the script cannot be taken from its old place";
        constexpr const char* kHoldsChild = "the node file holds a child of that name: it was moved, so apply its removal first, or revert one of the two";
        constexpr const char* kHoldsElement = "the node file holds an element of that name: it was moved, so apply its removal first, or revert one of the two";
        constexpr const char* kNoCanvas = "the node file has no such canvas";
        constexpr const char* kCanvasSource = "the elements of a canvas with a source belong to its screen file";
        constexpr const char* kOwnName = "the name of an instance stays its own";
        constexpr const char* kByCode = "written by code, not edited";
        constexpr const char* kNoNodeFile = "its node file cannot be read";
        constexpr const char* kNotInFile = "the node file has no such node";

        /// The component of @p node, a node of the node file, that stands where the file holds the one of a class that allows several; null when there is none
        IComponent* FindByIdentity(const SceneNode& node, StringView type, PoolString identity, uint32_t ordinal) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (component->GetTypeMeta().typeName == type && SeveralIdentityOf(*component) == identity && ordinal-- == 0) {
                    return component.Get();
                }
            }
            return nullptr;
        }

        String JoinNames(const Vector<PoolString>& names) {
            String text;
            for (const PoolString name : names) {
                if (!text.empty()) {
                    text += "/";
                }
                text += name.CStr();
            }
            return text;
        }

        /// Appends to @p path the way from @p root, which is no node's parent here, down to @p target; false, with @p path as it was, when @p target is not below
        bool AppendPathBelow(const SceneNode& root, const SceneNode& target, String& path) {
            const size_t start = path.size();
            for (const IntrusivePtr<SceneNode>& child : root.GetChildren()) {
                if (!path.empty()) {
                    path += '/';
                }
                AppendSceneNodeSegment(path, root, *child);
                if (child.Get() == &target || AppendPathBelow(*child, target, path)) {
                    return true;
                }
                path.resize(start);
            }
            return false;
        }

        /// The children of @p node that carry the name @p name in the node file
        size_t CountNamedIn(pugi::xml_node node, StringView name) {
            size_t count = 0;
            for (pugi::xml_node child = node.child(kChildrenElementName.data()).child(kNodeElementName.data()); child; child = child.next_sibling(kNodeElementName.data())) {
                count += StringView{child.attribute("name").value()} == name ? 1 : 0;
            }
            return count;
        }

        /// The authored children of @p node that carry the name @p name
        size_t CountAuthoredNamed(const SceneNode& node, PoolString name) {
            size_t count = 0;
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                count += !child->IsGenerated() && child->GetName() == name ? 1 : 0;
            }
            return count;
        }

        bool IsRemoval(InstanceOverrideKind kind) {
            return kind == InstanceOverrideKind::ComponentRemoved || kind == InstanceOverrideKind::ChildRemoved || kind == InstanceOverrideKind::ElementRemoved ||
                   kind == InstanceOverrideKind::PartRemoved;
        }

        StructureEdit Refused(StringView why) {
            return std::unexpected(String(why));
        }

        /// The UI component of @p element that has the class @p type, and its place in `components`
        UIComponent* FindPartOf(UIElement& element, StringView type, size_t& at) {
            for (size_t i = 0; i < element.components.size(); ++i) {
                if (element.components[i] && element.components[i]->GetTypeMeta().typeName == type) {
                    at = i;
                    return element.components[i].Get();
                }
            }
            return nullptr;
        }

        /// The element of @p canvas that the names @p names lead to, and the property path of it below the component
        UIElement* FindElementByNames(UICanvasComponent& canvas, const Vector<PoolString>& names, String& path) {
            const Vector<IntrusivePtr<UIElement>>* list = &canvas._elements;
            UIElement* element = nullptr;
            path.assign(kElementsField.data(), kElementsField.size());
            for (size_t depth = 0; depth < names.size(); ++depth) {
                const auto found = eastl::find_if(list->begin(), list->end(), [&names, depth](const IntrusivePtr<UIElement>& other) { return other && other->name == names[depth]; });
                if (found == list->end()) {
                    return nullptr;
                }
                element = found->Get();
                path += Format("{}[{}]", depth == 0 ? "" : ".children", found - list->begin());
                list = &element->children;
            }
            return element;
        }

        /// The node and component references that name nothing inside the node file as @p document holds it now. Their `node` is gone with the view
        Vector<ReferenceProblem> DanglingIn(const NodeFileDocument& document) {
            Vector<ReferenceProblem> problems;
            if (const IntrusivePtr<SceneNode> view = document.MakeView()) {
                view->LinkParents();
                FindReferenceProblems(*view, ReferenceCheck::Content, problems);
            }
            problems.erase(eastl::remove_if(problems.begin(), problems.end(), [](const ReferenceProblem& problem) { return problem.duplicateId; }), problems.end());
            return problems;
        }

        /**
         * @brief Makes @p write, one step of @p document, and takes it back when it put a reference into the file that names nothing there: the id a pick in an
         * instance needs may be an override of that instance, so the text would dangle in every other one
         *
         * A write that @p removes is not held to this, since what it takes away is gone from the instance too.
         *
         * @return The references that had the write taken back, none when it stands; or why it failed
         */
        std::expected<Vector<ReferenceProblem>, String> WriteResolved(NodeFileDocument& document, bool removes, FunctionRef<std::expected<void, ControlError>()> write) {
            Vector<ReferenceProblem> before = removes ? Vector<ReferenceProblem>() : DanglingIn(document);
            if (const std::expected<void, ControlError> written = write(); !written) {
                return std::unexpected(String(written.error().message));
            }
            Vector<ReferenceProblem> added;
            if (removes) {
                return added;
            }
            for (ReferenceProblem& problem : DanglingIn(document)) {
                const auto same = eastl::find_if(before.begin(), before.end(), [&problem](const ReferenceProblem& other) {
                    return other.component == problem.component && other.field == problem.field && other.text == problem.text;
                });
                if (same != before.end()) {
                    before.erase(same);
                } else {
                    added.push_back(eastl::move(problem));
                }
            }
            if (!added.empty()) {
                // One step back from where the write left the history: a full history drops its oldest step, which moves every position
                if (const auto back = document.JumpTo(document.PeekHistory().GetPosition() - 1); !back) {
                    return std::unexpected(String(back.error().message));
                }
            }
            return added;
        }

        String NamesNothing(PoolString text) {
            return Format("the reference '{}' names nothing inside the node file: its target, or the id that names it, is not there", text.ToStringView());
        }

        ContentAddress AddressOf(const String& path, StringView componentType, uint32_t ordinal) {
            ContentAddress address;
            if (!path.empty()) {
                address.node = SceneNodeRef{path, 0};
            }
            if (!componentType.empty()) {
                address.component = String(componentType);
                address.index = ordinal;
            }
            return address;
        }

    }  // namespace

    PrefabApplyRequest PrefabApplyRequest::OfItem(const InstanceOverride& item) {
        PrefabApplyRequest request;
        request._scope = PrefabApplyScope::Item;
        request._target = item;
        return request;
    }

    PrefabApplyRequest PrefabApplyRequest::OfComponent(const SceneNode& node, const IComponent& component) {
        PrefabApplyRequest request;
        request._scope = PrefabApplyScope::Component;
        request._target.node = node.GetRuntimeId();
        request._target.componentType = component.GetTypeMeta().typeName;
        request._target.componentOrdinal = ComponentOrdinalOf(node, component);
        return request;
    }

    PrefabApplyRequest PrefabApplyRequest::OfNode(const SceneNode& node) {
        PrefabApplyRequest request;
        request._scope = PrefabApplyScope::Node;
        request._target.node = node.GetRuntimeId();
        return request;
    }

    /// One call of ApplyToPrefab(): which items it takes, which node file each goes into, and what the files say
    class InstanceOverrides::PrefabApplication {
    public:
        PrefabApplication(InstanceOverrides& owner, Scene& scene, EditJournal& journal, ContentDocuments& documents, NodeFileSync& sync)
            : _owner(owner), _scene(scene), _journal(journal), _documents(documents), _sync(sync) {}

        PrefabApplyResult Run(const PrefabApplyRequest& request) {
            if (!CoreManager::GetPlaySession().IsEditing()) {
                _result.error = kNotWhilePlaying;
                return std::move(_result);
            }
            SceneNode* const asked = FindNodeByRuntimeId(_scene.GetRootNode(), request._target.node);
            if (asked == nullptr) {
                _result.error = kNodeIsGone;
                return std::move(_result);
            }
            if (!Take(request, *asked)) {
                return std::move(_result);
            }
            if (!_targets.empty()) {
                Write();
            }
            return std::move(_result);
        }

    private:
        /// One item that is to be written, and where
        struct Target {
            InstanceOverride item;
            PoolString ref;     // the node file of its base
            uint64_t base = 0;  // the runtime id of that base
            String path;        // of its node in that file, from the file's node
            bool done = false;
            // ComponentAdded of a class that allows several: its identity, and its number among the namesakes in the file where it went in
            Optional<PoolString> addedIdentity = {};
            uint32_t addedNth = 0;
            // A move of which both halves are in the call: the target of the other one
            Optional<size_t> otherHalf = {};
            String leftOut = {};  // why no further round takes it: its move could not be written whole
            String failure = {};  // why the last round could not splice it
        };

        /// What one SetMany writes: a node, or one component of it, of one node file
        struct Group {
            PoolString ref;
            uint64_t node = 0;
            String path;
            StringView componentType;
            uint32_t ordinal = 0;
            Vector<size_t> targets;
        };

        /// A structural item taken back because a reference it writes names nothing yet
        struct Unresolved {
            size_t target = 0;
            PoolString text;  // of the reference
        };

        /// Fills `_all` with the list of @p asked. The list of a node below its base compares neither it nor a node above it with their namesakes, so the guesses
        /// are those of the list of the base
        void ListItems(SceneNode& asked) {
            const Span<const InstanceOverride> own = _owner.Of(asked);
            _all.assign(own.begin(), own.end());
            SceneNode* const base = _owner.FindBase(asked);
            if (base == nullptr || base == &asked) {
                return;
            }
            const Span<const InstanceOverride> above = _owner.Of(*base);  // ends `own`
            for (InstanceOverride& item : _all) {
                const auto same = eastl::find_if(above.begin(), above.end(), [&item](const InstanceOverride& other) { return other.SameTarget(item); });
                if (same != above.end()) {
                    item._guessed = same->_guessed;
                }
            }
        }

        /// Fills `_targets` with what the scope asks for and that can be written; the rest is `skipped`
        bool Take(const PrefabApplyRequest& request, SceneNode& asked) {
            const InstanceOverride& anchor = request._target;
            ListItems(asked);
            Vector<InstanceOverride> scope;
            switch (request._scope) {
                case PrefabApplyScope::Item: {
                    const auto found = eastl::find_if(_all.begin(), _all.end(), [&anchor](const InstanceOverride& other) { return other.SameTarget(anchor); });
                    if (found == _all.end()) {
                        _result.error = kItemIsGone;
                        return false;
                    }
                    scope.push_back(*found);
                    break;
                }
                case PrefabApplyScope::Component:
                    for (const InstanceOverride& item : _all) {
                        if (item.IsOfComponent(anchor.node, anchor.componentType, anchor.componentOrdinal)) {
                            scope.push_back(item);
                        }
                    }
                    break;
                case PrefabApplyScope::Node:
                    scope.assign(_all.begin(), _all.end());
                    break;
            }
            for (InstanceOverride& item : scope) {
                const bool ownName = item.kind == InstanceOverrideKind::NodeField && item.node == anchor.node && item.field->name == kNameField;
                if (ownName && request._scope != PrefabApplyScope::Item) {
                    continue;  // an instance has a name of its own: that is no edit worth a line
                }
                if (const char* const why = WhyNot(item)) {
                    Skip(item, why);
                    continue;
                }
                Add(eastl::move(item));
            }
            PairMoves();
            return true;
        }

        /// Tells the two targets of each move of each other: the removal of a script that knows where it went, and the addition of it there
        void PairMoves() {
            for (size_t i = 0; i < _targets.size(); ++i) {
                const InstanceOverride& removal = _targets[i].item;
                if (removal.kind != InstanceOverrideKind::ComponentRemoved || !removal._movedTo) {
                    continue;
                }
                const auto isItsAddition = [&removal](const Target& target) {
                    return target.item.kind == InstanceOverrideKind::ComponentAdded && target.item.node == removal.node && target.item.componentType == removal.componentType &&
                           target.item.componentOrdinal == *removal._movedTo;
                };
                const auto found = eastl::find_if(_targets.begin(), _targets.end(), isItsAddition);
                if (found != _targets.end()) {
                    _targets[i].otherHalf = static_cast<size_t>(found - _targets.begin());
                    found->otherHalf = i;
                }
            }
        }

        /// Why @p item is left out, or null
        const char* WhyNot(const InstanceOverride& item) const {
            if (item.kind == InstanceOverrideKind::NodeField && item.field->name == kNameField) {
                return kOwnName;
            }
            if (const char* const refusal = item.ApplyRefusal()) {
                return refusal;
            }
            // Where a person removed or moved one of a guessed group, nothing of it is written
            for (const InstanceOverride::Guess& guess : item._guessed) {
                if (_journal.CountRemovals(guess.record) > 0) {
                    return guess.record.kind == EditKeyKind::ChildRemoved ? kGuessedChild : kGuessedPair;
                }
            }
            if (item.IsRecordedRemoval() && IsUntoldRemoval(item)) {
                return kUntoldRemoval;
            }
            if (!InstanceOverrides::IsEdited(item, _journal)) {
                return kByCode;
            }
            // Where nothing of it was removed here, the pairs are guessed all the same once the scene lacks one: only an addition overwrites nothing of the file.
            // What is added below a guessed child goes into one of the file's too
            for (const InstanceOverride::Guess& guess : item._guessed) {
                if (guess.lacks && (guess.record.kind == EditKeyKind::ChildRemoved || item.kind != InstanceOverrideKind::ComponentAdded)) {
                    return kLacked;
                }
            }
            return nullptr;
        }

        /// Whether the journal holds removals of the identity or name of @p item, but fewer than the node lacks of it: records say how many went, never which
        bool IsUntoldRemoval(const InstanceOverride& item) const {
            const auto ofItsGroup = [&item](const InstanceOverride& other) {
                return other.kind == item.kind && other.node == item.node && other.componentType == item.componentType && other._identity == item._identity && other.name == item.name;
            };
            const auto records = static_cast<ptrdiff_t>(_journal.CountRemovals(item.MakeEditKey()));
            return records > 0 && records < eastl::count_if(_all.begin(), _all.end(), ofItsGroup);
        }

        /// Finds the node file and the node in it for @p item, and adds the target and its group
        void Add(InstanceOverride&& item) {
            SceneNode* const node = FindNodeByRuntimeId(_scene.GetRootNode(), item.node);
            if (node == nullptr) {
                Skip(item, kNodeIsGone);
                return;
            }
            const InstanceOverrides::Place place = _owner.Locate(*node);
            if (place.kind != InstancePlaceKind::Paired || place.base == nullptr || place.prefab == nullptr) {
                Skip(item, kNoNodeFile);
                return;
            }
            Target target;
            target.ref = place.base->GetSourceRef();
            target.base = place.base->GetRuntimeId();
            // The prefab is a tree that was read and is in no scene: its nodes know no parent, so the way is searched from its root
            const SceneNode* const root = _owner.Prefab(target.ref);
            if (root == nullptr || (root != place.prefab && !AppendPathBelow(*root, *place.prefab, target.path))) {
                Skip(item, kNoNodeFile);
                return;
            }
            target.item = eastl::move(item);
            const size_t at = _targets.size();
            if (IsFieldKind(target.item.kind)) {
                const auto same = [&target](const Group& group) {
                    return group.ref == target.ref && group.node == target.item.node && group.componentType == target.item.componentType && group.ordinal == target.item.componentOrdinal;
                };
                auto group = eastl::find_if(_groups.begin(), _groups.end(), same);
                if (group == _groups.end()) {
                    _groups.push_back({target.ref, target.item.node, target.path, target.item.componentType, target.item.componentOrdinal, {}});
                    group = _groups.end() - 1;
                }
                group->targets.push_back(at);
            }
            _targets.push_back(eastl::move(target));
        }

        void Skip(const InstanceOverride& item, StringView why) {
            _result.skipped.push_back(Format("{}: {}", item.label, why));
        }

        void SkipGroup(const Group& group, StringView why) {
            for (const size_t at : group.targets) {
                Skip(_targets[at].item, why);
            }
        }

        void Write() {
            // What a draw wrote over authored values is not an edit: the live objects hold the authored values while the writes are made
            UniquePtr<AuthoredView> authored = MakeUnique<AuthoredView>(_scene);
            Vector<PrefabApplyUndo::Instance> instances = SnapshotBases();
            Vector<PrefabApplyUndo::Instance> others = SnapshotAllInstances();
            for (const PoolString ref : FilesNestedFirst()) {
                WriteFile(ref);
            }
            authored.reset();
            size_t applied = 0;
            Vector<uint64_t> appliedFrom;
            // The last first: a record leaves only while the journal holds more of its identity than the item's place among them
            for (auto target = _targets.rbegin(); target != _targets.rend(); ++target) {
                if (target->done) {
                    ++applied;
                    ForgetEdit(target->item);
                    if (eastl::find(appliedFrom.begin(), appliedFrom.end(), target->base) == appliedFrom.end()) {
                        appliedFrom.push_back(target->base);
                    }
                }
            }
            _result.applied = applied;
            if (applied > 0) {
                _result.replaced = _sync.Apply(&_result.notes);
                // The saved scene still holds the overrides that have left it
                CoreManager::GetSceneEditHistory().MarkChangedOutside(_scene);
                const AuthoredView left(_scene);
                PrefabApplyUndo& undo = _result.undo;
                undo._scene = _scene.GetRootNode().GetRuntimeId();
                undo._items = applied;
                for (auto& instance : instances) {
                    if (eastl::find(appliedFrom.begin(), appliedFrom.end(), instance.id) != appliedFrom.end()) {
                        if (const SceneNode* const base = FindNodeByRuntimeId(_scene.GetRootNode(), instance.id); base != nullptr && base->GetParent() != nullptr) {
                            instance.left = NodeSnapshot::Of(*base);
                        }
                        undo._instances.push_back(eastl::move(instance));
                    }
                }
                for (auto& other : others) {
                    if (eastl::find(appliedFrom.begin(), appliedFrom.end(), other.id) != appliedFrom.end()) {
                        continue;
                    }
                    Scene* const scene = FindLoadedScene(other.scene);
                    if (scene == nullptr) {
                        continue;
                    }
                    const AuthoredView authoredThere(*scene);
                    if (const SceneNode* const instance = FindNodeByRuntimeId(scene->GetRootNode(), other.id); instance != nullptr && instance->GetParent() != nullptr) {
                        other.left = NodeSnapshot::Of(*instance);
                        undo._others.push_back(eastl::move(other));
                    }
                }
                undo._forgotten = eastl::move(_forgotten);
            } else {
                _result.undo = PrefabApplyUndo();
            }
        }

        /// A snapshot of each instance that an item is written from, before anything is written
        Vector<PrefabApplyUndo::Instance> SnapshotBases() const {
            Vector<PrefabApplyUndo::Instance> instances;
            for (const Target& target : _targets) {
                const auto same = [&target](const PrefabApplyUndo::Instance& instance) { return instance.id == target.base; };
                if (eastl::find_if(instances.begin(), instances.end(), same) != instances.end()) {
                    continue;
                }
                const SceneNode* const base = FindNodeByRuntimeId(_scene.GetRootNode(), target.base);
                if (base != nullptr && base->GetParent() != nullptr) {
                    instances.push_back({target.base, NodeSnapshot::Of(*base), {}});
                }
            }
            return instances;
        }

        /// A snapshot of each outermost instance of a loaded scene that a file about to be written is part of, before anything is written
        Vector<PrefabApplyUndo::Instance> SnapshotAllInstances() const {
            Vector<PrefabApplyUndo::Instance> instances;
            if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
                for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                    if (scene) {
                        const AuthoredView authored(*scene);
                        SnapshotInstances(scene->GetRootNode(), scene->GetRootNode().GetRuntimeId(), instances);
                    }
                }
            }
            return instances;
        }

        void SnapshotInstances(const SceneNode& parent, uint64_t scene, Vector<PrefabApplyUndo::Instance>& out) const {
            for (const IntrusivePtr<SceneNode>& child : parent.GetChildren()) {
                if (child->IsGenerated()) {
                    continue;
                }
                if (child->GetSourceRef().Empty()) {
                    SnapshotInstances(*child, scene, out);
                } else if (HoldsWrittenInstance(*child)) {
                    out.push_back({child->GetRuntimeId(), NodeSnapshot::Of(*child), {}, scene});
                }
            }
        }

        /// Whether a file of a target is that of @p node or of an instance below it
        bool HoldsWrittenInstance(const SceneNode& node) const {
            const PoolString ref = node.GetSourceRef();
            return eastl::any_of(_targets.begin(), _targets.end(), [ref](const Target& target) { return target.ref == ref; }) ||
                   eastl::any_of(node.GetChildren().begin(), node.GetChildren().end(), [this](const IntrusivePtr<SceneNode>& child) { return !child->IsGenerated() && HoldsWrittenInstance(*child); });
        }

        /// The files to write, one ahead of whatever nests it or comes to: a nested file saved after the nesting one is another writer's change to that document,
        /// which drops the steps the way back needs
        Vector<PoolString> FilesNestedFirst() const {
            Vector<PoolString> pending;
            for (const Target& target : _targets) {
                if (eastl::find(pending.begin(), pending.end(), target.ref) == pending.end()) {
                    pending.push_back(target.ref);
                }
            }
            Vector<PoolString> ordered;
            while (!pending.empty()) {
                auto next = eastl::find_if(pending.begin(), pending.end(), [this, &pending](PoolString ref) {
                    return eastl::none_of(_targets.begin(), _targets.end(), [this, &pending, ref](const Target& target) {
                        const SceneNode* const base = target.ref == ref ? FindNodeByRuntimeId(_scene.GetRootNode(), target.base) : nullptr;
                        return base != nullptr && HoldsInstanceOfAnother(*base, ref, pending);
                    });
                });
                // Files that would nest each other: the writes refuse that themselves
                if (next == pending.end()) {
                    next = pending.begin();
                }
                ordered.push_back(*next);
                pending.erase(next);
            }
            return ordered;
        }

        /// Whether an instance below @p node is of one of @p files other than @p own
        static bool HoldsInstanceOfAnother(const SceneNode& node, PoolString own, const Vector<PoolString>& files) {
            return eastl::any_of(node.GetChildren().begin(), node.GetChildren().end(), [own, &files](const IntrusivePtr<SceneNode>& child) {
                const PoolString ref = child->GetSourceRef();
                return !child->IsGenerated() && ((ref != own && eastl::find(files.begin(), files.end(), ref) != files.end()) || HoldsInstanceOfAnother(*child, own, files));
            });
        }

        void Fail(PoolString ref, StringView why) {
            _result.error += Format("{}{}: {}", _result.error.empty() ? "" : "; ", ref.ToStringView(), why);
        }

        void WriteFile(PoolString ref) {
            String why;
            NodeFileDocument* const opened = OpenNodeFile(_documents, ref, why);
            if (opened == nullptr) {
                Fail(ref, why);
                return;
            }
            NodeFileDocument& document = *opened;
            const bool heldEdits = document.HasUnsavedEdits();
            const size_t before = document.PeekHistory().GetStepNumber();
            String text = document.GetFileText();
            const std::expected<bool, String> spliced = WriteStructure(document, ref);
            if (!spliced) {
                Fail(ref, Format("a move written by half could not be taken back: {}", spliced.error()));
                DropDone(ref);
                return;
            }
            bool changed = *spliced;
            for (const Group& group : _groups) {
                if (group.ref == ref) {
                    changed = WriteGroup(document, group) || changed;
                }
            }
            if (!changed) {
                return;
            }
            const std::expected<Vector<String>, ControlError> saved = document.Save();
            if (!saved) {
                // The document is shared: what this call wrote must not wait there for a save that nobody asked for
                const Optional<size_t> position = document.PeekHistory().FindPositionOf(before);
                const bool back = position && document.JumpTo(*position).has_value();
                Fail(ref, Format("it could not be saved: {}{}", saved.error().message, back ? "; what was written is taken back" : "; what was written could not be taken back"));
                DropDone(ref);
                return;
            }
            _result.files.push_back(String(ref.ToStringView()));
            _result.undo._files.push_back({ref, before, document.PeekHistory().GetStepNumber(), eastl::move(text)});
            if (heldEdits) {
                _result.notes.push_back(Format("{}: edits of its node file window that were not saved went into the file too", ref.ToStringView()));
            }
            for (const String& note : *saved) {
                _result.notes.push_back(Format("{}: {}", ref.ToStringView(), note));
            }
        }

        /// Nothing of @p ref went into a file that keeps it
        void DropDone(PoolString ref) {
            for (Target& target : _targets) {
                target.done = target.done && target.ref != ref;
            }
        }

        /**
         * @brief Splices the structural items of @p ref into the document and reports those left out. A move is written whole or not at all: when one of its
         * halves does not go in, every step is taken back, the move is left out and the rest is settled and written again, so each round leaves out one move more
         *
         * @return Whether the document was written to; or why what a round wrote could not be taken back
         */
        std::expected<bool, String> WriteStructure(NodeFileDocument& document, PoolString ref) {
            const size_t removed = _removed.size();
            const size_t added = _added.size();
            for (;;) {
                const Vector<bool> taken = TakenByAnother();
                const size_t steps = SpliceStructure(document, StructureOrder(ref, taken));
                if (!LeaveOutHalfMoves(ref)) {
                    for (size_t i = 0; i < _targets.size(); ++i) {
                        const Target& target = _targets[i];
                        if (target.ref != ref) {
                            continue;
                        }
                        if (!target.leftOut.empty()) {
                            Skip(target.item, target.leftOut);
                        } else if (taken[i]) {
                            Skip(target.item, kTakenByAnother);
                        } else if (!target.failure.empty()) {
                            Skip(target.item, target.failure);
                        }
                    }
                    return steps > 0;
                }
                if (steps > 0) {
                    // By count: a full history drops its oldest step, which moves every position
                    if (const auto back = document.JumpTo(document.PeekHistory().GetPosition() - steps); !back) {
                        return std::unexpected(String(back.error().message));
                    }
                }
                _removed.resize(removed);
                _added.resize(added);
                for (Target& target : _targets) {
                    if (target.ref == ref) {
                        target.done = false;
                        target.failure.clear();
                    }
                }
            }
        }

        /// The structural targets of @p ref that are to be spliced, but for those in @p taken and those left out: the removals first, from the last, so that a place or a number of a
        /// namesake of one instance still holds when its turn comes, and a moved thing is removed before it is added; the rest in the order of the list, so that a place is asked of
        /// a form that holds what came before
        Vector<size_t> StructureOrder(PoolString ref, const Vector<bool>& taken) const {
            const auto takesPart = [this, ref, &taken](size_t i) { return _targets[i].ref == ref && !IsFieldKind(_targets[i].item.kind) && !taken[i] && _targets[i].leftOut.empty(); };
            Vector<size_t> order;
            for (size_t i = _targets.size(); i-- > 0;) {
                if (takesPart(i) && IsRemoval(_targets[i].item.kind)) {
                    order.push_back(i);
                }
            }
            for (size_t i = 0; i < _targets.size(); ++i) {
                if (takesPart(i) && !IsRemoval(_targets[i].item.kind)) {
                    order.push_back(i);
                }
            }
            return order;
        }

        /// The targets another instance shuts out. A file holds one of a script that instances move or remove alike: the first move of it is written, and neither
        /// a later move nor a removal that is no move. Removals alone are not settled here: each of them counts as applied
        Vector<bool> TakenByAnother() const {
            Vector<bool> taken(_targets.size(), false);
            for (size_t i = 0; i < _targets.size(); ++i) {
                const Target& move = _targets[i];
                if (taken[i] || !move.otherHalf || move.item.kind != InstanceOverrideKind::ComponentRemoved || !move.leftOut.empty()) {
                    continue;
                }
                for (size_t j = 0; j < _targets.size(); ++j) {
                    const Target& other = _targets[j];
                    const bool alike = j != i && other.item.kind == InstanceOverrideKind::ComponentRemoved && other.leftOut.empty() && IsOfOneFileNode(move, other) &&
                                       move.item._identity == other.item._identity && move.item._identityOrdinal == other.item._identityOrdinal;
                    if (!alike) {
                        continue;
                    }
                    taken[j] = true;
                    if (other.otherHalf) {
                        taken[*other.otherHalf] = true;
                    }
                }
            }
            return taken;
        }

        /// Splices the targets of @p order into the document, one step each, and marks each done or failed. The number of steps the history got
        size_t SpliceStructure(NodeFileDocument& document, Vector<size_t>&& order) {
            size_t steps = 0;
            // An item may name what a later one brings in: those taken back for that are tried again, for as long as one more goes in
            Vector<Unresolved> waiting;
            for (bool progressed = true; progressed && !order.empty();) {
                progressed = false;
                waiting.clear();
                for (const size_t at : order) {
                    Target& target = _targets[at];
                    const InstanceOverride& item = target.item;
                    SceneNode* const node = FindNodeByRuntimeId(_scene.GetRootNode(), item.node);
                    if (node == nullptr) {
                        target.failure = kNodeIsGone;
                        continue;
                    }
                    const bool removesByIdentity = item.kind == InstanceOverrideKind::ComponentRemoved && item._identity;
                    // Another instance took it out in this call: the file holds what this one wants too
                    if (removesByIdentity && !OrdinalAfterRemovals(target)) {
                        target.done = true;
                        continue;
                    }
                    const auto splice = [this, &target, node](NodeFormEdit& edit) { return Splice(target, *node, edit); };
                    const auto change = [&] { return document.ChangeForm(AddressOf(target.path, {}, 0), splice, Format("Apply {}", item.label)); };
                    const uint64_t revision = document.GetRevision();
                    const auto written = WriteResolved(document, IsRemoval(item.kind), change);
                    if (!written) {
                        target.failure = written.error();
                        continue;
                    }
                    if (!written->empty()) {
                        waiting.push_back({at, written->front().text});
                        continue;
                    }
                    target.done = true;
                    if (removesByIdentity) {
                        _removed.push_back(at);
                    }
                    if (target.addedIdentity) {
                        _added.push_back(at);
                    }
                    progressed = true;
                    steps += document.GetRevision() != revision ? 1u : 0u;
                }
                order.clear();
                for (const Unresolved& left : waiting) {
                    order.push_back(left.target);
                }
            }
            for (const Unresolved& left : waiting) {
                _targets[left.target].failure = NamesNothing(left.text);
            }
            return steps;
        }

        /// Leaves out of the next rounds the moves of @p ref of which one half went in without the other; false when there is none
        bool LeaveOutHalfMoves(PoolString ref) {
            bool left = false;
            for (Target& removal : _targets) {
                if (removal.ref != ref || removal.item.kind != InstanceOverrideKind::ComponentRemoved || !removal.otherHalf) {
                    continue;
                }
                Target& addition = _targets[*removal.otherHalf];
                if (removal.done == addition.done) {
                    continue;
                }
                removal.leftOut = Format("{}: {}", removal.done ? kMoveNotAdded : kMoveNotRemoved, removal.done ? addition.failure : removal.failure);
                addition.leftOut = removal.leftOut;
                left = true;
            }
            return left;
        }

        /// Makes the change of the item of @p target, a thing of the live @p node, to the node of the node file that @p edit holds
        StructureEdit Splice(Target& target, SceneNode& node, NodeFormEdit& edit) {
            const InstanceOverride& item = target.item;
            switch (item.kind) {
                case InstanceOverrideKind::ComponentAdded: {
                    IComponent* const live = FindComponentByOrdinal(node, item.componentType, item.componentOrdinal);
                    if (live == nullptr) {
                        return Refused(kNotInScene);
                    }
                    const size_t others = target.otherHalf ? CountAddedByOthers(target, SeveralIdentityOf(*live)) : 0;
                    if (IsHeld(edit.node, node, *live, others)) {
                        return Refused(kHoldsComponent);
                    }
                    const size_t place = PlaceAfterPartner(edit.node, node, *live);
                    if (live->AllowsSeveral()) {
                        target.addedIdentity = SeveralIdentityOf(*live);
                        target.addedNth = static_cast<uint32_t>(CountIdentityAhead(edit.node, item.componentType, target.addedIdentity->ToStringView(), place));
                    }
                    return InsertComponent(edit.node, *live, place);
                }
                case InstanceOverrideKind::ComponentRemoved: {
                    if (!item._identity) {
                        return RemoveComponent(edit.node, item.componentType, item.componentOrdinal);
                    }
                    const Optional<uint32_t> nth = OrdinalAfterRemovals(target);
                    const Optional<size_t> held = nth ? FindIdentityOrdinal(edit.node, item.componentType, item._identity->ToStringView(), *nth) : Optional<size_t>();
                    return held ? RemoveComponent(edit.node, item.componentType, *held) : Refused(kNotInFile);
                }
                case InstanceOverrideKind::WholeComponent: {
                    IComponent* const live = FindComponentByOrdinal(node, item.componentType, item.componentOrdinal);
                    return live != nullptr ? ReplaceComponent(edit.node, *live, item.componentOrdinal) : Refused(kNotInScene);
                }
                case InstanceOverrideKind::ChildAdded: {
                    SceneNode* const child = FindNodeByRuntimeId(_scene.GetRootNode(), item.child);
                    if (child == nullptr) {
                        return Refused(kNotInScene);
                    }
                    // A namesake the file holds is the added child itself, which a move left in its old place, unless the node has more of that name than the file
                    const size_t held = CountNamedIn(edit.node, child->GetName().ToStringView());
                    const size_t live = CountAuthoredNamed(node, child->GetName());
                    return held >= live ? Refused(kHoldsChild) : InsertChild(edit.node, *child, PlaceAfterPartner(edit.node, node, *child), edit.loader, edit.chain);
                }
                case InstanceOverrideKind::ChildRemoved:
                    return RemoveChild(edit.node, item.name.ToStringView(), item.ordinal);
                default:
                    return SpliceCanvas(item, node, edit);
            }
        }

        /// Whether the node file holds @p live, added to @p node, already: a component of its class, or of a class that allows several as many of its identity
        /// as the node does, not counting @p others of them. Those are what other instances added in this call: they do not stand for the one a move took out
        static bool IsHeld(pugi::xml_node file, const SceneNode& node, const IComponent& live, size_t others) {
            const StringView type = live.GetTypeMeta().typeName;
            if (!live.AllowsSeveral()) {
                return static_cast<bool>(FindComponentElement(file, type, 0));
            }
            const PoolString identity = SeveralIdentityOf(live);
            const auto isSame = [&](const IntrusivePtr<IComponent>& other) { return other->GetTypeMeta().typeName == type && SeveralIdentityOf(*other) == identity; };
            const size_t count = static_cast<size_t>(eastl::count_if(node.GetComponents().begin(), node.GetComponents().end(), isSame));
            return FindIdentityOrdinal(file, type, identity.ToStringView(), count - 1 + others).has_value();
        }

        /// The components of @p identity that this call added, for other nodes of the scenes, to the file node of @p target
        size_t CountAddedByOthers(const Target& target, PoolString identity) const {
            const auto isOfAnother = [this, &target, identity](size_t at) {
                const Target& added = _targets[at];
                return added.item.node != target.item.node && IsOfOneFileNode(added, target) && added.addedIdentity == identity;
            };
            return static_cast<size_t>(eastl::count_if(_added.begin(), _added.end(), isOfAnother));
        }

        /// The lists of a canvas: its elements and the UI components of an element
        static StructureEdit SpliceCanvas(const InstanceOverride& item, SceneNode& node, NodeFormEdit& edit) {
            IComponent* const live = FindComponentByOrdinal(node, item.componentType, item.componentOrdinal);
            UICanvasComponent* const canvas = live != nullptr ? live->Cast<UICanvasComponent>() : nullptr;
            const pugi::xml_node file = FindComponentElement(edit.node, item.componentType, item.componentOrdinal);
            if (canvas == nullptr || !file) {
                return Refused(live == nullptr ? kNotInScene : kNoCanvas);
            }
            if (!canvas->_source.Empty()) {
                return Refused(kCanvasSource);
            }
            const Span<const PoolString> names(item.elements.data(), item.elements.size());
            UIElement* const owner = FindAuthoredElement(*canvas, item._indices);
            switch (item.kind) {
                case InstanceOverrideKind::ElementAdded: {
                    const Vector<IntrusivePtr<UIElement>>& siblings = owner != nullptr ? owner->children : canvas->_elements;
                    if (names.empty() || (owner == nullptr && !item._indices.empty()) || item._at >= siblings.size() || !siblings[item._at]) {
                        return Refused(kNotInScene);
                    }
                    if (FindCanvasElement(file, names)) {
                        return Refused(kHoldsElement);
                    }
                    const Span<const PoolString> ownerNames(names.data(), names.size() - 1);
                    return InsertElement(file, ownerNames, siblings[item._at], PlaceAfterPartner(file, ownerNames, siblings, *siblings[item._at]));
                }
                case InstanceOverrideKind::ElementRemoved:
                    return RemoveElement(file, names);
                case InstanceOverrideKind::PartAdded:
                    return owner != nullptr && item._at < owner->components.size() && owner->components[item._at] ? InsertPart(file, names, owner->components[item._at]) : Refused(kNotInScene);
                case InstanceOverrideKind::PartRemoved:
                    return RemovePart(file, names, item.part);
                default:
                    return Refused(kNotInScene);
            }
        }

        /// Takes the keys of an applied @p item out of the journal
        void ForgetEdit(const InstanceOverride& item) {
            const auto isApplied = [this](const InstanceOverride& other) {
                return eastl::any_of(_targets.begin(), _targets.end(), [&other](const Target& target) { return target.done && target.item.SameTarget(other); });
            };
            for (const EditKey& key : KeysLeavingWith(item, Span<const InstanceOverride>(_all.data(), _all.size()), isApplied)) {
                if (const Optional<EditKey> left = _journal.ForgetRecord(key)) {
                    _forgotten.push_back(*left);
                }
            }
        }

        /// Writes the group into the document; true when the document changed
        bool WriteGroup(NodeFileDocument& document, const Group& group) {
            const IntrusivePtr<SceneNode> view = document.MakeView();
            SceneNode* const liveNode = FindNodeByRuntimeId(_scene.GetRootNode(), group.node);
            if (!view || liveNode == nullptr) {
                SkipGroup(group, kNoNodeFile);
                return false;
            }
            // An empty path is a node with an empty name to FindSceneNodeByPath: the file's own node has none
            const std::expected<SceneNode*, StringView> fileNode = group.path.empty() ? std::expected<SceneNode*, StringView>(view.Get()) : FindSceneNodeByPath(*view, group.path);
            if (!fileNode || *fileNode == nullptr) {
                SkipGroup(group, fileNode ? StringView(kNotInFile) : fileNode.error());
                return false;
            }
            std::expected<Vector<ContentWrite>, String> writes;
            uint32_t fileOrdinal = 0;
            if (group.componentType.empty()) {
                writes = NodeFileWrites::CollectNodeWrites(**fileNode, *liveNode);
            } else {
                IComponent* const live = FindComponentByOrdinal(*liveNode, group.componentType, group.ordinal);
                const Target& lead = _targets[group.targets.front()];
                IComponent* file = nullptr;
                if (!lead.item._identity) {
                    file = FindComponentByOrdinal(**fileNode, group.componentType, group.ordinal);
                } else if (const Optional<uint32_t> nth = OrdinalAfterRemovals(lead)) {
                    file = FindByIdentity(**fileNode, group.componentType, *lead.item._identity, OrdinalAfterAdditions(lead, *nth));
                } else {
                    SkipGroup(group, kTakenByAnother);
                    return false;
                }
                if (live == nullptr || file == nullptr) {
                    SkipGroup(group, Format("the {} is not in {}", group.componentType, live == nullptr ? "the scene" : "the node file"));
                    return false;
                }
                fileOrdinal = ComponentOrdinalOf(**fileNode, *file);
                writes = CollectComponent(group, *file, *live);
            }
            if (!writes) {
                SkipGroup(group, writes.error());
                return false;
            }
            if (!writes->empty()) {
                const ContentAddress address = AddressOf(group.path, group.componentType, fileOrdinal);
                const auto set = [&] { return document.SetMany(address, Span<const ContentWrite>(writes->data(), writes->size())); };
                const auto written = WriteResolved(document, false, set);
                if (!written) {
                    SkipGroup(group, written.error());
                    return false;
                }
                if (!written->empty()) {
                    return WriteWithout(document, group, *written);
                }
            }
            for (const size_t at : group.targets) {
                _targets[at].done = true;
            }
            return !writes->empty();
        }

        /// Whether the two are about one class on one node of one node file, whichever instances they come from
        static bool IsOfOneFileNode(const Target& first, const Target& second) {
            return first.ref == second.ref && first.path == second.path && first.item.componentType == second.item.componentType;
        }

        /// The number of the component that the item of @p target names among those of its identity, once the removals written so far are out of the file; none when one
        /// of them took that component
        Optional<uint32_t> OrdinalAfterRemovals(const Target& target) const {
            const uint32_t before = target.item._identityOrdinal;
            uint32_t ahead = 0;
            for (const size_t at : _removed) {
                const Target& removed = _targets[at];
                if (IsOfOneFileNode(removed, target) && removed.item._identity == target.item._identity) {
                    if (removed.item._identityOrdinal == before) {
                        return {};
                    }
                    ahead += removed.item._identityOrdinal < before ? 1u : 0u;
                }
            }
            return before - ahead;
        }

        /// @p counted, what OrdinalAfterRemovals() gave for @p target, moved past the namesakes that were added
        uint32_t OrdinalAfterAdditions(const Target& target, uint32_t counted) const {
            // In the order they went in: each number holds for the file of that moment
            for (const size_t at : _added) {
                const Target& added = _targets[at];
                if (IsOfOneFileNode(added, target) && added.addedIdentity == target.item._identity && added.addedNth <= counted) {
                    ++counted;
                }
            }
            return counted;
        }

        /// Skips the fields of @p group that hold one of @p unresolved and writes the rest; the whole group when none can be told (a field of a canvas element)
        bool WriteWithout(NodeFileDocument& document, const Group& group, const Vector<ReferenceProblem>& unresolved) {
            Group rest = group;
            rest.targets.clear();
            for (const size_t at : group.targets) {
                const InstanceOverride& item = _targets[at].item;
                const auto held = eastl::find_if(unresolved.begin(), unresolved.end(), [&item](const ReferenceProblem& problem) {
                    const StringView path(problem.field.data(), problem.field.size());
                    return item.kind == InstanceOverrideKind::ComponentField && path.substr(0, path.find_first_of(".[")) == item.field->name;
                });
                if (held == unresolved.end()) {
                    rest.targets.push_back(at);
                } else {
                    Skip(item, NamesNothing(held->text));
                }
            }
            if (rest.targets.size() == group.targets.size()) {
                SkipGroup(group, NamesNothing(unresolved.front().text));
                return false;
            }
            return !rest.targets.empty() && WriteGroup(document, rest);
        }

        std::expected<Vector<ContentWrite>, String> CollectComponent(const Group& group, IComponent& file, IComponent& live) {
            Vector<StringView> fields;
            for (const size_t at : group.targets) {
                const InstanceOverride& item = _targets[at].item;
                if (item.kind == InstanceOverrideKind::ComponentField && eastl::find(fields.begin(), fields.end(), item.field->name) == fields.end()) {
                    fields.push_back(item.field->name);
                }
            }
            Vector<ContentWrite> writes;
            if (!fields.empty()) {
                auto own = NodeFileWrites::CollectWrites(file, live, Span<const StringView>(fields.data(), fields.size()));
                if (!own) {
                    return own;
                }
                writes = eastl::move(*own);
            }
            for (const size_t at : group.targets) {
                const InstanceOverride& item = _targets[at].item;
                if (item.kind != InstanceOverrideKind::ElementField) {
                    continue;
                }
                auto element = CollectElement(item, file, live);
                if (!element) {
                    return element;
                }
                for (ContentWrite& write : *element) {
                    writes.push_back(eastl::move(write));
                }
            }
            return writes;
        }

        /// The writes of the field of @p item, an element of a canvas or a UI component of one: the element of the node file is found by its names, since its place in the list may be another one
        static std::expected<Vector<ContentWrite>, String> CollectElement(const InstanceOverride& item, IComponent& file, IComponent& live) {
            UICanvasComponent* const fileCanvas = file.Cast<UICanvasComponent>();
            UICanvasComponent* const liveCanvas = live.Cast<UICanvasComponent>();
            UIElement* const liveElement = liveCanvas != nullptr ? FindElementAt(liveCanvas->GetRoot(), item._indices) : nullptr;
            String path;
            UIElement* const fileElement = fileCanvas != nullptr ? FindElementByNames(*fileCanvas, item.elements, path) : nullptr;
            if (liveElement == nullptr || fileElement == nullptr) {
                return std::unexpected(Format("the element {} is not in the node file", JoinNames(item.elements)));
            }
            TypedRef reference = TypedRef::Of(*fileElement);
            TypedRef edited = TypedRef::Of(*liveElement);
            if (!item.part.empty()) {
                size_t fileAt = 0;
                size_t liveAt = 0;
                UIComponent* const filePart = FindPartOf(*fileElement, item.part, fileAt);
                UIComponent* const livePart = FindPartOf(*liveElement, item.part, liveAt);
                if (filePart == nullptr || livePart == nullptr) {
                    return std::unexpected(Format("the element {} has no {} in the node file", JoinNames(item.elements), item.part));
                }
                path += Format(".{}[{}]", kPartsField, fileAt);
                reference = TypedRef::Of(*filePart);
                edited = TypedRef::Of(*livePart);
            }
            const StringView field = item.field->name;
            return NodeFileWrites::CollectObjectWrites(reference, edited, path, Span<const StringView>(&field, 1));
        }

        InstanceOverrides& _owner;
        Scene& _scene;
        EditJournal& _journal;
        ContentDocuments& _documents;
        NodeFileSync& _sync;
        PrefabApplyResult _result;
        Vector<Target> _targets;
        Vector<size_t> _removed;  // the targets whose removal took a component of a class that allows several out of its file
        Vector<size_t> _added;    // the targets of the added components of such a class, in the order they went into their files
        Vector<Group> _groups;
        Vector<InstanceOverride> _all;  // everything the asked node and below overrode, applied or not
        Vector<EditKey> _forgotten;     // the keys this call took out of the journal
    };

    NodeFileDocument* InstanceOverrides::OpenNodeFile(ContentDocuments& documents, PoolString ref, String& why) {
        const String virtualPath = Format("{}/{}{}", kNodeFilesMountPoint, ref.ToStringView(), kNodeFileExtension);
        const std::expected<ContentDocument*, ControlError> opened = documents.Open(virtualPath);
        if (!opened) {
            why = opened.error().message;
            return nullptr;
        }
        ContentDocument* const found = *opened;
        if (found == nullptr || found->GetInfo().kind != EditorDocumentKind::NodeFile) {
            why = "it is no node file that can be edited (a cooked file, or none on the disk)";
            return nullptr;
        }
        NodeFileDocument& document = static_cast<NodeFileDocument&>(*found);
        if (const auto read = document.Refresh(); !read) {
            why = read.error().message;
            return nullptr;
        }
        return &document;
    }

    PrefabApplyResult InstanceOverrides::ApplyToPrefab(Scene& scene, const PrefabApplyRequest& request, EditJournal& journal, ContentDocuments& documents, NodeFileSync& sync) {
        return PrefabApplication(*this, scene, journal, documents, sync).Run(request);
    }

}  // namespace BECore
