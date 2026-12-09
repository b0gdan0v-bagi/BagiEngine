// The way of the field items of InstanceOverrides into the node files of their instances.

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileWrites.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kNameField = "name";
        constexpr StringView kElementsField = "elements";
        constexpr StringView kPartsField = "components";

        constexpr const char* kNotWhilePlaying = "the game runs: a node file is changed while the scenes are edited";
        constexpr const char* kItemIsGone = "the node no longer differs from its node file there";
        constexpr const char* kNodeIsGone = "the node is no longer in the scene";
        constexpr const char* kStructural = "adding or removing a component, a child or an element cannot be applied to a node file yet";
        constexpr const char* kOwnName = "the name of an instance stays its own";
        constexpr const char* kByCode = "written by code, not edited: its own row applies it";
        constexpr const char* kNoNodeFile = "its node file cannot be read";
        constexpr const char* kNotInFile = "the node file has no such node";

        bool IsFieldKind(InstanceOverrideKind kind) {
            return kind == InstanceOverrideKind::NodeField || kind == InstanceOverrideKind::ComponentField || kind == InstanceOverrideKind::ElementField;
        }

        IComponent* FindComponentOf(const SceneNode& node, StringView type, uint32_t ordinal) {
            for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                if (component->GetTypeMeta().typeName == type && ordinal-- == 0) {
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

        EditKey KeyOf(const InstanceOverride& item) {
            EditKey key{item.node, item.componentType, item.componentOrdinal, {}, item.part, item.field->name};
            for (const PoolString name : item.elements) {
                key.elements.push_back(name);
            }
            return key;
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
        for (const IntrusivePtr<IComponent>& other : node.GetComponents()) {
            if (other.Get() == &component) {
                break;
            }
            request._target.componentOrdinal += other->GetTypeMeta().typeName == request._target.componentType ? 1u : 0u;
        }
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
            PoolString ref;  // the node file of its base
            String path;     // of its node in that file, from the file's node
            bool done = false;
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

        /// Fills `_targets` with what the scope asks for and that can be written; the rest is `skipped`
        bool Take(const PrefabApplyRequest& request, SceneNode& asked) {
            const InstanceOverride& anchor = request._target;
            const Span<const InstanceOverride> items = _owner.Of(asked);
            Vector<InstanceOverride> scope;
            switch (request._scope) {
                case PrefabApplyScope::Item: {
                    const auto found = eastl::find_if(items.begin(), items.end(), [&anchor](const InstanceOverride& other) { return other.SameTarget(anchor); });
                    if (found == items.end()) {
                        _result.error = kItemIsGone;
                        return false;
                    }
                    scope.push_back(*found);
                    break;
                }
                case PrefabApplyScope::Component:
                    for (const InstanceOverride& item : items) {
                        if (item.node == anchor.node && item.componentType == anchor.componentType && item.componentOrdinal == anchor.componentOrdinal) {
                            scope.push_back(item);
                        }
                    }
                    break;
                case PrefabApplyScope::Node:
                    scope.assign(items.begin(), items.end());
                    break;
            }
            for (InstanceOverride& item : scope) {
                const bool ownName = item.kind == InstanceOverrideKind::NodeField && item.node == anchor.node && item.field->name == kNameField;
                if (ownName && request._scope != PrefabApplyScope::Item) {
                    continue;  // an instance has a name of its own: that is no edit worth a line
                }
                if (const char* const why = WhyNot(item, request._scope)) {
                    Skip(item, why);
                    continue;
                }
                Add(eastl::move(item));
            }
            return true;
        }

        /// Why @p item is left out, or null
        const char* WhyNot(const InstanceOverride& item, PrefabApplyScope scope) const {
            if (!IsFieldKind(item.kind)) {
                return kStructural;
            }
            if (item.kind == InstanceOverrideKind::NodeField && item.field->name == kNameField) {
                return kOwnName;
            }
            if (!item.refusal.empty()) {
                return item.refusal.c_str();
            }
            if (scope != PrefabApplyScope::Item && !_journal.Has(KeyOf(item))) {
                return kByCode;
            }
            return nullptr;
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
            // The prefab is a tree that was read and is in no scene: its nodes know no parent, so the way is searched from its root
            const SceneNode* const root = _owner.Prefab(target.ref);
            if (root == nullptr || (root != place.prefab && !AppendPathBelow(*root, *place.prefab, target.path))) {
                Skip(item, kNoNodeFile);
                return;
            }
            target.item = eastl::move(item);
            const size_t at = _targets.size();
            const auto same = [&target](const Group& group) {
                return group.ref == target.ref && group.node == target.item.node && group.componentType == target.item.componentType && group.ordinal == target.item.componentOrdinal;
            };
            auto group = eastl::find_if(_groups.begin(), _groups.end(), same);
            if (group == _groups.end()) {
                _groups.push_back({target.ref, target.item.node, target.path, target.item.componentType, target.item.componentOrdinal, {}});
                group = _groups.end() - 1;
            }
            group->targets.push_back(at);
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
            Vector<PoolString> done;
            for (size_t i = 0; i < _groups.size(); ++i) {
                const PoolString ref = _groups[i].ref;
                if (eastl::find(done.begin(), done.end(), ref) == done.end()) {
                    done.push_back(ref);
                    WriteFile(ref);
                }
            }
            authored.reset();
            size_t applied = 0;
            for (const Target& target : _targets) {
                if (target.done) {
                    ++applied;
                    _journal.Forget(KeyOf(target.item));
                }
            }
            _result.applied = applied;
            if (applied > 0) {
                _result.replaced = _sync.Apply();
            }
        }

        void Fail(PoolString ref, StringView why) {
            _result.error += Format("{}{}: {}", _result.error.empty() ? "" : "; ", ref.ToStringView(), why);
        }

        void WriteFile(PoolString ref) {
            const String virtualPath = Format("{}/{}{}", kNodeFilesMountPoint, ref.ToStringView(), kNodeFileExtension);
            const std::expected<ContentDocument*, ControlError> opened = _documents.Open(virtualPath);
            if (!opened) {
                Fail(ref, opened.error().message);
                return;
            }
            ContentDocument* const found = *opened;
            if (found == nullptr || found->GetInfo().kind != EditorDocumentKind::NodeFile) {
                Fail(ref, "it is no node file that can be edited (a cooked file, or none on the disk)");
                return;
            }
            NodeFileDocument& document = static_cast<NodeFileDocument&>(*found);
            if (const auto read = document.Refresh(); !read) {
                Fail(ref, read.error().message);
                return;
            }
            const bool heldEdits = document.HasUnsavedEdits();
            bool changed = false;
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
                Fail(ref, Format("it could not be saved: {}", saved.error().message));
                for (const Group& group : _groups) {
                    for (const size_t at : group.targets) {
                        _targets[at].done = _targets[at].done && group.ref != ref;
                    }
                }
                return;
            }
            _result.files.push_back(String(ref.ToStringView()));
            if (heldEdits) {
                _result.notes.push_back(Format("{}: edits of its node file window that were not saved went into the file too", ref.ToStringView()));
            }
            for (const String& note : *saved) {
                _result.notes.push_back(Format("{}: {}", ref.ToStringView(), note));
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
            if (group.componentType.empty()) {
                writes = NodeFileWrites::CollectNodeWrites(**fileNode, *liveNode);
            } else {
                IComponent* const live = FindComponentOf(*liveNode, group.componentType, group.ordinal);
                IComponent* const file = FindComponentOf(**fileNode, group.componentType, group.ordinal);
                if (live == nullptr || file == nullptr) {
                    SkipGroup(group, Format("the {} is not in {}", group.componentType, live == nullptr ? "the scene" : "the node file"));
                    return false;
                }
                writes = CollectComponent(group, *file, *live);
            }
            if (!writes) {
                SkipGroup(group, writes.error());
                return false;
            }
            if (!writes->empty()) {
                const ContentAddress address = AddressOf(group.path, group.componentType, group.ordinal);
                if (const auto written = document.SetMany(address, Span<const ContentWrite>(writes->data(), writes->size())); !written) {
                    SkipGroup(group, written.error().message);
                    return false;
                }
            }
            for (const size_t at : group.targets) {
                _targets[at].done = true;
            }
            return !writes->empty();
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
        Vector<Group> _groups;
    };

    bool InstanceOverrides::IsEdited(const InstanceOverride& item, const EditJournal& journal) {
        return item.field != nullptr && IsFieldKind(item.kind) && journal.Has(KeyOf(item));
    }

    PrefabApplyResult InstanceOverrides::ApplyToPrefab(Scene& scene, const PrefabApplyRequest& request, EditJournal& journal, ContentDocuments& documents, NodeFileSync& sync) {
        return PrefabApplication(*this, scene, journal, documents, sync).Run(request);
    }

}  // namespace BECore
