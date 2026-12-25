#include "SceneReferences.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/sort.h>
#include <random>

namespace BECore {

    namespace {

        constexpr char kSegmentSeparator = '/';

        /// An instance, or the top of the tree: the ids below it are its own
        bool IsScopeRoot(const SceneNode& node) {
            return !node.GetSourceRef().Empty() || node.GetParent() == nullptr;
        }

        /// The nearest scope at or above @p node
        template <typename TNode>
        TNode& ScopeOf(TNode& node) {
            TNode* scope = &node;
            while (!IsScopeRoot(*scope)) {
                scope = scope->GetParent();
            }
            return *scope;
        }

        /// The scope outside @p scope, null for the outermost one
        SceneNode* OuterScope(const SceneNode& scope) {
            return scope.GetParent() != nullptr ? &ScopeOf(*scope.GetParent()) : nullptr;
        }

        template <typename TNode>
        TNode& TopOf(TNode& node) {
            TNode* top = &node;
            while (top->GetParent() != nullptr) {
                top = top->GetParent();
            }
            return *top;
        }

        /// The id that names @p node in the scope around it: an instance is named there by its `instanceId`, its `refId` is inner
        PoolString OuterId(const SceneNode& node) {
            return node.GetSourceRef().Empty() ? node.GetRefId() : node.GetInstanceId();
        }

        SceneNode* FindBelow(const SceneNode& node, StringView id) {
            for (const auto& child : node.GetChildren()) {
                if (OuterId(*child).ToStringView() == id) {
                    return child.Get();
                }
                if (child->GetSourceRef().Empty()) {
                    if (SceneNode* const found = FindBelow(*child, id)) {
                        return found;
                    }
                }
            }
            return nullptr;
        }

        /// The node @p id names in the scope @p scope: from the index of the scene of @p from, else by a walk of the scope
        SceneNode* FindInScope(const SceneNode& from, const SceneNode& scope, StringView id) {
            if (id.empty()) {
                return nullptr;
            }
            // Of the top: a node that is not attached yet has no scene of its own, and what it names may stand outside its subtree
            if (const Scene* const scene = TopOf(from).TryGetScene()) {
                return scene->FindNodeByReferenceId(scope, id);
            }
            if (scope.GetRefId().ToStringView() == id) {
                // The tree gives out mutable nodes from a const one (GetChildren), and the scope itself is one of them
                return const_cast<SceneNode*>(&scope);
            }
            return FindBelow(scope, id);
        }

        PoolString MakeFreeId(const SceneNode& from, const SceneNode& scope) {
            std::random_device random;
            char text[9];
            StringView id;
            do {
                const auto written = FormatToN(text, sizeof(text), "{:08x}", static_cast<uint32_t>(random()));
                id = StringView(text, written.size);
            } while (FindInScope(from, scope, id) != nullptr);
            return PoolString::Intern(id);
        }

        /// One id MakeReferenceText() reads or gives: of @p node, in the scope @p scope
        struct Step {
            SceneNode* node = nullptr;
            const SceneNode* scope = nullptr;
            bool isInstanceId = false;
            bool given = false;

            [[nodiscard]] PoolString GetId() const {
                return isInstanceId ? node->GetInstanceId() : node->GetRefId();
            }

            void SetId(PoolString id) const {
                if (isInstanceId) {
                    node->SetInstanceId(id);
                } else {
                    node->SetRefId(id);
                }
            }
        };

        bool IsVisibleScope(const SceneNode& from, const SceneNode& scope) {
            for (const SceneNode* visible = &ScopeOf(from); visible != nullptr; visible = OuterScope(*visible)) {
                if (visible == &scope) {
                    return true;
                }
            }
            return false;
        }

        /// The steps from a scope @p from sees down to @p target, the target's first
        bool CollectSteps(const SceneNode& from, SceneNode& target, Vector<Step>& steps) {
            if (&TopOf(from) != &TopOf(target)) {
                return false;
            }
            // Its own scope, seen from inside: named as the scope itself, by the id its node file knows. An instance whose file knows none is named as from
            // outside: a `refId` of an instance root is no override a `<node ref>` can hold, so a save would write the instance inline
            const bool hasInnerName = target.GetSourceRef().Empty() || !target.GetRefId().Empty() || target.GetParent() == nullptr;
            if (IsScopeRoot(target) && hasInnerName && IsVisibleScope(from, target)) {
                const Scene* const scene = target.TryGetScene();
                if (scene != nullptr && target.GetParent() == nullptr) {
                    return false;  // the root of a scene is written to no file, so its id would be lost
                }
                steps.push_back({&target, &target, false});
                return true;
            }
            for (SceneNode* node = &target;;) {
                const bool isScope = IsScopeRoot(*node);
                SceneNode& scope = isScope ? *OuterScope(*node) : ScopeOf(*node);
                steps.push_back({node, &scope, isScope});
                if (IsVisibleScope(from, scope)) {
                    return true;
                }
                // Not seen, so it is an instance below the ones @p from is in: the top of the tree is always seen
                node = &scope;
            }
        }

        constexpr StringView kComponentsField = "components";
        constexpr StringView kChildrenField = "children";
        constexpr size_t kPlaceCapacity = 128;  // a longer property path goes to the heap

        /// Visits the fields of a node and of its components for the references among them, and leaves all else alone
        class NodeReferenceVisitor : public IPropertyVisitor {
        public:
            bool Visit(StringView /*name*/, bool& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int8_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint8_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int16_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint16_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int32_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint32_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int64_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint64_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, float& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, double& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, PoolString& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, String& /*value*/) override {
                return false;
            }

            bool BeginCompound(StringView name) override {
                // The walk of a tree visits the components and the children itself
                if (_component.empty() && _places.empty() && (name == kComponentsField || name == kChildrenField)) {
                    return false;
                }
                _places.push_back(_place.size());
                Append(_place, name);
                return true;
            }

            void EndCompound() override {
                _place.resize(_places.back());
                _places.pop_back();
            }

            // A hidden field is saved and read like any other
            bool ShowsHidden() const override {
                return true;
            }

        protected:
            /// The own fields of a subclass of SceneNode, then the fields of each component
            void VisitNode(SceneNode& node) {
                // A plain node has no reference of its own
                if (node.GetTypeMeta() != SceneNode::GetStaticTypeMeta()) {
                    _component = {};
                    _owner = nullptr;
                    node.AcceptPropertyVisitor(*this);
                }
                for (const auto& component : node.GetComponents()) {
                    _component = component->GetTypeMeta().typeName;
                    _owner = component.Get();
                    component->AcceptPropertyVisitor(*this);
                }
            }

            /// A list element is labelled `[i]` and takes no dot
            template <typename Text>
            static void Append(Text& path, StringView name) {
                if (!path.empty() && !name.starts_with('[')) {
                    path.push_back('.');
                }
                path.append(name.data(), name.size());
            }

            StringView _component;  // empty while the fields of the node are visited
            const IComponent* _owner = nullptr;
            SmallVector<size_t, 8> _places;  // the length of _place before each open compound
            FixedString<kPlaceCapacity> _place;
        };

        /// Walks a subtree and notes the references that name nothing; changes nothing but the assets a hard reference takes in
        class ReferenceCheckVisitor final : public NodeReferenceVisitor {
        public:
            ReferenceCheckVisitor(ReferenceCheck check, Vector<ReferenceProblem>& problems) : _check(check), _problems(problems) {}

            void Walk(SceneNode& node) {
                _hasIds = _hasIds || !node.GetRefId().Empty() || !node.GetInstanceId().Empty();
                _node = &node;
                VisitNode(node);
                for (const auto& child : node.GetChildren()) {
                    Walk(*child);
                }
            }

            /// Whether a node of the walk has an id
            [[nodiscard]] bool HasIds() const {
                return _hasIds;
            }

            bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) override {
                if (text.Empty() || info.dormant || (info.soft && _check == ReferenceCheck::Load)) {
                    return false;
                }
                const StringView target = text.ToStringView();
                switch (info.target) {
                    case ReferenceTarget::Node:
                    case ReferenceTarget::Component: {
                        const SceneNode* const node = FindReferencedNode(*_node, target);
                        if (node == nullptr) {
                            Report(name, text, Format("no node has the id '{}'", target));
                        } else if (info.target == ReferenceTarget::Component && !node->GetComponent(info.typeName)) {
                            Report(name, text, Format("the node '{}' has no {}", target, info.typeName));
                        }
                        break;
                    }
                    case ReferenceTarget::Asset:
                        if (_check == ReferenceCheck::Load && info.loadAsset != nullptr && !info.loadAsset(info.reference)) {
                            Report(name, text, Format("the asset '{}' cannot be loaded", target));
                        }
                        break;
                    case ReferenceTarget::None:
                        break;
                }
                return false;
            }

        private:
            void Report(StringView name, PoolString text, String message) {
                ReferenceProblem problem{_node};
                AppendSceneNodePath(problem.nodePath, *_node);
                problem.component = _component;
                problem.owner = _owner;
                problem.field.assign(_place.data(), _place.size());
                Append(problem.field, name);
                problem.text = text;
                problem.message = eastl::move(message);
                _problems.push_back(eastl::move(problem));
            }

            ReferenceCheck _check;
            Vector<ReferenceProblem>& _problems;
            SceneNode* _node = nullptr;
            bool _hasIds = false;
        };

        class HardAssetVisitor final : public NodeReferenceVisitor {
        public:
            explicit HardAssetVisitor(Vector<PoolString>& assets) : _assets(assets) {}

            void Walk(SceneNode& node) {
                VisitNode(node);
                for (const auto& child : node.GetChildren()) {
                    Walk(*child);
                }
            }

            bool VisitReference(StringView /*name*/, const ReferenceInfo& info, PoolString& text) override {
                if (info.target == ReferenceTarget::Asset && !info.soft && !info.dormant && !text.Empty()) {
                    _assets.push_back(text);
                }
                return false;
            }

        private:
            Vector<PoolString>& _assets;
        };

        /// A node of an original whose copy has another id in the scope the two share
        struct IdRename {
            const SceneNode* original = nullptr;
            PoolString id;  // of the copy
        };

        /// Calls @p visit for every child of @p original that a copy of it has, with that child of @p copy
        void ForEachCopiedChild(const SceneNode& original, SceneNode& copy, FunctionRef<void(const SceneNode&, SceneNode&)> visit) {
            size_t place = 0;
            for (const auto& child : original.GetChildren()) {
                if (!IsLeftOut(*child, kNodeCopyOptions) && place < copy.GetChildren().size()) {
                    visit(*child, *copy.GetChildren()[place++]);
                }
            }
        }

        /// @p id without a `-<n>` that MakeDerivedId() can have put at its end
        StringView WithoutNumber(StringView id) {
            const size_t dash = id.rfind('-');
            if (dash == StringView::npos || dash == 0) {
                return id;
            }
            const StringView number = id.substr(dash + 1);
            const bool isDerived = !number.empty() && number.front() != '0' && number != "1" && eastl::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; });
            return isDerived ? id.substr(0, dash) : id;
        }

        /// `<id>-<n>` with the first @p n from 2 that neither @p scope nor @p renames has; @p id is a view into a PoolString
        Optional<PoolString> MakeDerivedId(const SceneNode& from, const SceneNode& scope, StringView id, const Vector<IdRename>& renames, CopiedTextIntern intern) {
            String derived;
            const auto derive = [&derived, id](uint32_t number) {
                derived = Format("{}-{}", id, number);
                return StringView(derived.data(), derived.size());
            };
            // Kept by the scene's index, so a run of copies does not pass the numbers of those before it again
            Scene* const scene = TopOf(from).TryGetScene();
            uint32_t* const firstFree = scene != nullptr ? scene->GetFirstFreeIdNumber(scope, id) : nullptr;
            uint32_t number = firstFree != nullptr ? *firstFree : SceneIdIndex::kFirstDerivedNumber;
            while (FindInScope(from, scope, derive(number)) != nullptr) {
                ++number;
            }
            if (firstFree != nullptr) {
                *firstFree = number;
            }
            for (;; ++number) {
                const StringView text = derive(number);
                const bool renamed = eastl::any_of(renames.begin(), renames.end(), [text](const IdRename& rename) { return rename.id.ToStringView() == text; });
                if (!renamed && FindInScope(from, scope, text) == nullptr) {
                    return intern(text);
                }
            }
        }

        bool RenameIds(const SceneNode& original, SceneNode& copy, const SceneNode& scope, CopiedIdBase base, CopiedTextIntern intern, Vector<IdRename>& renames) {
            const bool isInstance = !original.GetSourceRef().Empty();
            if (const PoolString id = OuterId(original); !id.Empty()) {
                const StringView text = base == CopiedIdBase::Unnumbered ? WithoutNumber(id.ToStringView()) : id.ToStringView();
                const Optional<PoolString> derived = MakeDerivedId(original, scope, text, renames, intern);
                if (!derived) {
                    return false;
                }
                if (isInstance) {
                    copy.SetInstanceId(*derived);
                } else {
                    copy.SetRefId(*derived);
                }
                renames.push_back({&original, *derived});
            }
            // What is below an instance is in the instance's own scope, and its copy is a scope of its own
            bool isRenamed = true;
            if (!isInstance) {
                ForEachCopiedChild(original, copy, [&](const SceneNode& child, SceneNode& childCopy) { isRenamed = isRenamed && RenameIds(child, childCopy, scope, base, intern, renames); });
            }
            return isRenamed;
        }

        /// Points the references of a copy that name a renamed node of the original at the copy of that node
        class ReferenceRepointVisitor final : public NodeReferenceVisitor {
        public:
            ReferenceRepointVisitor(const Vector<IdRename>& renames, CopiedTextIntern intern) : _renames(renames), _intern(intern) {}

            /// Whether a text of the walk was refused
            [[nodiscard]] bool IsRefused() const {
                return _isRefused;
            }

            void Walk(const SceneNode& original, SceneNode& copy) {
                _owner = &original;
                VisitNode(copy);
                ForEachCopiedChild(original, copy, [this](const SceneNode& child, SceneNode& childCopy) { Walk(child, childCopy); });
            }

            // The texts are still those of the original, so they are read from the original, whose ids are untouched
            bool VisitReference(StringView /*name*/, const ReferenceInfo& info, PoolString& text) override {
                if (text.Empty() || (info.target != ReferenceTarget::Node && info.target != ReferenceTarget::Component)) {
                    return false;
                }
                const StringView old = text.ToStringView();
                String repointed;
                bool changed = false;
                const SceneNode* previous = nullptr;
                for (size_t begin = 0; begin <= old.size();) {
                    const size_t end = eastl::min(old.find(kSegmentSeparator, begin), old.size());
                    StringView segment = old.substr(begin, end - begin);
                    const SceneNode* const node = FindReferencedNode(*_owner, old.substr(0, end));
                    const auto rename = eastl::find_if(_renames.begin(), _renames.end(), [node](const IdRename& entry) { return entry.original == node; });
                    if (rename != _renames.end() && OuterId(*node).ToStringView() == segment && !IsNamedAsScope(*node, previous, segment)) {
                        segment = rename->id.ToStringView();
                        changed = true;
                    }
                    if (begin != 0) {
                        repointed.push_back(kSegmentSeparator);
                    }
                    repointed.append(segment.data(), segment.size());
                    previous = node;
                    begin = end + 1;
                }
                if (!changed) {
                    return false;
                }
                const Optional<PoolString> interned = _intern(StringView(repointed.data(), repointed.size()));
                if (!interned) {
                    _isRefused = true;
                    return false;
                }
                text = *interned;
                return true;
            }

        private:
            /// Whether @p segment named @p node as the scope it is read in, by the `refId` of an instance, which a copy keeps
            bool IsNamedAsScope(const SceneNode& node, const SceneNode* previous, StringView segment) const {
                if (previous != nullptr) {
                    return previous == &node;
                }
                return !node.GetSourceRef().Empty() && node.GetRefId().ToStringView() == segment && (_owner == &node || _owner->IsDescendantOf(node));
            }

            const Vector<IdRename>& _renames;
            CopiedTextIntern _intern;  // the visitor lives within the call that was given it
            const SceneNode* _owner = nullptr;
            bool _isRefused = false;
        };

        void AddDuplicateIds(SceneNode& subtree, Vector<ReferenceProblem>& problems) {
            SceneNode& top = TopOf(subtree);
            const auto isIn = [&subtree](const SceneNode& node) { return &node == &subtree || node.IsDescendantOf(subtree); };
            const auto report = [&](SceneNode& first, SceneNode& later, PoolString id) {
                if (!isIn(first) && !isIn(later)) {
                    return;
                }
                ReferenceProblem problem{&later};
                AppendSceneNodePath(problem.nodePath, later);
                String found;
                AppendSceneNodePath(found, first);
                problem.field = later.GetRefId() == id ? kNodeRefIdAttribute : kNodeInstanceIdAttribute;
                problem.text = id;
                problem.message = Format("the id '{}' is also that of the node '{}', which references find", id.ToStringView(), found);
                problem.duplicateId = true;
                problems.push_back(eastl::move(problem));
            };
            if (Scene* const scene = top.TryGetScene()) {
                scene->ForEachDuplicateReferenceId(report);
            } else {
                SceneIdIndex().ForEachDuplicate(top, report);
            }
        }

    }  // namespace

    namespace Detail {

        IntrusivePtr<IResource> LoadReferencedAsset(PoolString path) {
            return CoreManager::GetResourceManager().Load<IResource>(path.ToStringView()).GetPtr();
        }

        AsyncHandle<IResource> RequestReferencedAsset(PoolString path) {
            return CoreManager::GetResourceManager().Request<IResource>(path.ToStringView());
        }

    }  // namespace Detail

    void SceneIdIndex::SubtreeChanged(const SceneNode& subtree) {
        if (!_valid) {
            return;
        }
        // `_indexedById` too: a node the index points at stays one that counts even if its id was written past the setter
        if (subtree._indexedById || !subtree.GetRefId().Empty() || !subtree.GetInstanceId().Empty()) {
            Invalidate();
            return;
        }
        for (const auto& child : subtree.GetChildren()) {
            SubtreeChanged(*child);
        }
    }

    void SceneIdIndex::Join(SceneNode& node) {
        _joining.push_back(&node);
        Attached(node);
    }

    void SceneIdIndex::Joined(const SceneNode& node) {
        const auto found = eastl::find(_joining.begin(), _joining.end(), &node);
        ASSERT(found != _joining.end());
        _joining.erase(found);
    }

    void SceneIdIndex::Attached(SceneNode& node) {
        if (_valid) {
            Add(node, &ScopeOf(*node.GetParent()));
        }
    }

    void SceneIdIndex::Refresh(SceneNode& root) {
        if (_valid) {
            return;
        }
        _entries.clear();
        _numbers.clear();
        Add(root, nullptr);
        for (SceneNode* const node : _joining) {
            Add(*node, &ScopeOf(*node->GetParent()));
        }
        eastl::sort(_entries.begin(), _entries.end(), [](const Entry& a, const Entry& b) {
            if (a.scope != b.scope) {
                return eastl::less<const SceneNode*>{}(a.scope, b.scope);
            }
            if (a.id != b.id) {
                return a.id.ToStringView() < b.id.ToStringView();
            }
            return a.order < b.order;
        });
        _valid = true;
    }

    void SceneIdIndex::ForEachDuplicate(SceneNode& root, FunctionRef<void(SceneNode& first, SceneNode& later, PoolString id)> report) {
        Refresh(root);
        size_t first = 0;
        for (size_t i = 1; i < _entries.size(); ++i) {
            if (_entries[i].scope != _entries[first].scope || _entries[i].id != _entries[first].id) {
                first = i;
            } else {
                report(*_entries[first].node, *_entries[i].node, _entries[i].id);
            }
        }
    }

    SceneNode* SceneIdIndex::Find(SceneNode& root, const SceneNode& scope, StringView id) {
        Refresh(root);
        const auto found = LowerBound(scope, id);
        return found != _entries.end() && found->scope == &scope && found->id.ToStringView() == id ? found->node : nullptr;
    }

    uint32_t& SceneIdIndex::FirstFreeNumber(SceneNode& root, const SceneNode& scope, StringView base) {
        Refresh(root);
        const auto found = eastl::find_if(_numbers.begin(), _numbers.end(), [&scope, base](const Numbers& entry) { return entry.scope == &scope && entry.base == base; });
        if (found != _numbers.end()) {
            return found->firstFree;
        }
        return _numbers.emplace_back(Numbers{&scope, base, kFirstDerivedNumber}).firstFree;
    }

    Vector<SceneIdIndex::Entry>::iterator SceneIdIndex::LowerBound(const SceneNode& scope, StringView id) {
        return eastl::lower_bound(_entries.begin(), _entries.end(), id, [&scope](const Entry& entry, StringView wanted) {
            if (entry.scope != &scope) {
                return eastl::less<const SceneNode*>{}(entry.scope, &scope);
            }
            return entry.id.ToStringView() < wanted;
        });
    }

    void SceneIdIndex::Add(SceneNode& node, const SceneNode* scopeAbove) {
        const SceneNode* scope = scopeAbove;
        if (scope == nullptr || !node.GetSourceRef().Empty()) {
            if (scope != nullptr) {
                Insert(*scope, node.GetInstanceId(), node);
            }
            scope = &node;
        }
        Insert(*scope, node.GetRefId(), node);
        for (const auto& child : node.GetChildren()) {
            Add(*child, scope);
        }
    }

    void SceneIdIndex::Insert(const SceneNode& scope, PoolString id, SceneNode& node) {
        if (id.Empty()) {
            return;
        }
        const Entry entry{&scope, id, static_cast<uint32_t>(_entries.size()), &node};
        node._indexedById = true;
        // Refresh() sorts what it collects; an index that stands takes the entry in its place
        if (!_valid) {
            _entries.push_back(entry);
            return;
        }
        const auto at = LowerBound(scope, id.ToStringView());
        if (at == _entries.end() || at->scope != &scope || at->id != id) {
            _entries.insert(at, entry);
        } else if (at->node != &node) {
            // Which of the two is first in tree order only a rebuild knows
            Invalidate();
        }
    }

    SceneNode* FindReferencedNode(const SceneNode& from, StringView text) {
        size_t end = text.find(kSegmentSeparator);
        const StringView first = text.substr(0, end);
        SceneNode* target = nullptr;
        // The nearest scope that has the first id wins: no other is tried when the rest of the text fails in it
        for (const SceneNode* scope = &ScopeOf(from); scope != nullptr && target == nullptr; scope = OuterScope(*scope)) {
            target = FindInScope(from, *scope, first);
        }
        while (target != nullptr && end != StringView::npos) {
            const size_t begin = end + 1;
            end = text.find(kSegmentSeparator, begin);
            const StringView segment = text.substr(begin, end == StringView::npos ? StringView::npos : end - begin);
            target = target->GetSourceRef().Empty() ? nullptr : FindInScope(from, *target, segment);
        }
        return target;
    }

    IComponent* FindReferencedComponent(const SceneNode& from, StringView text, StringView typeName) {
        const SceneNode* const node = FindReferencedNode(from, text);
        return node != nullptr ? node->GetComponent(typeName).Get() : nullptr;
    }

    void FindReferenceProblems(SceneNode& subtree, ReferenceCheck check, Vector<ReferenceProblem>& problems) {
        ReferenceCheckVisitor visitor(check, problems);
        visitor.Walk(subtree);
        if (visitor.HasIds()) {
            AddDuplicateIds(subtree, problems);
        }
    }

    void CollectHardAssets(SceneNode& subtree, Vector<PoolString>& assets) {
        HardAssetVisitor(assets).Walk(subtree);
    }

    Optional<PoolString> InternCopiedText(StringView text) {
        return PoolString::Intern(text);
    }

    bool RenameCopiedIds(const SceneNode& original, SceneNode& copy, const SceneNode* parent, CopiedIdBase base, CopiedTextIntern intern) {
        ASSERT(original.GetParent() != nullptr);
        Vector<IdRename> renames;
        if (!RenameIds(original, copy, ScopeOf(parent != nullptr ? *parent : *original.GetParent()), base, intern, renames)) {
            return false;
        }
        if (renames.empty()) {
            return true;
        }
        ReferenceRepointVisitor repoint(renames, intern);
        repoint.Walk(original, copy);
        return !repoint.IsRefused();
    }

    Optional<PoolString> MakeReferenceText(const SceneNode& from, SceneNode& target, Vector<GivenNodeId>* given) {
        Vector<Step> steps;
        if (!CollectSteps(from, target, steps)) {
            return {};
        }
        String text;
        for (size_t i = steps.size(); i > 0; --i) {
            Step& step = steps[i - 1];
            PoolString id = step.GetId();
            if (id.Empty()) {
                id = MakeFreeId(from, *step.scope);
                step.given = true;
                step.SetId(id);
            }
            if (!text.empty()) {
                text += kSegmentSeparator;
            }
            const StringView segment = id.ToStringView();
            text.append(segment.data(), segment.size());
        }
        if (FindReferencedNode(from, text) == &target) {
            if (given != nullptr) {
                for (const Step& step : steps) {
                    if (step.given) {
                        given->push_back({step.node, step.isInstanceId});
                    }
                }
            }
            return PoolString::Intern(text);
        }
        for (const Step& step : steps) {
            if (step.given) {
                step.SetId({});
            }
        }
        return {};
    }

}  // namespace BECore
