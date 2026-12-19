#include "SceneReferences.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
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
            // Its own scope, seen from inside: named as the scope itself, by the id its node file knows
            if (IsScopeRoot(target) && IsVisibleScope(from, target)) {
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

        /// Walks a subtree and notes the references that name nothing; changes nothing but the assets a hard reference takes in
        class ReferenceCheckVisitor final : public IPropertyVisitor {
        public:
            ReferenceCheckVisitor(ReferenceCheck check, Vector<ReferenceProblem>& problems) : _check(check), _problems(problems) {}

            void Walk(SceneNode& node) {
                _hasIds = _hasIds || !node.GetRefId().Empty() || !node.GetInstanceId().Empty();
                _node = &node;
                // The own fields of a subclass: a plain node has no reference, and its lists are walked below
                if (node.GetTypeMeta() != SceneNode::GetStaticTypeMeta()) {
                    _component = {};
                    node.AcceptPropertyVisitor(*this);
                }
                for (const auto& component : node.GetComponents()) {
                    _node = &node;
                    _component = component->GetTypeMeta().typeName;
                    component->AcceptPropertyVisitor(*this);
                }
                for (const auto& child : node.GetChildren()) {
                    Walk(*child);
                }
            }

            /// Whether a node of the walk has an id
            [[nodiscard]] bool HasIds() const {
                return _hasIds;
            }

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

            bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) override {
                if (text.Empty() || (info.soft && _check == ReferenceCheck::Load)) {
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

            bool BeginCompound(StringView name) override {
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

        private:
            /// A list element is labelled `[i]` and takes no dot
            template <typename Text>
            static void Append(Text& path, StringView name) {
                if (!path.empty() && !name.starts_with('[')) {
                    path.push_back('.');
                }
                path.append(name.data(), name.size());
            }

            void Report(StringView name, PoolString text, String message) {
                ReferenceProblem problem{_node};
                AppendSceneNodePath(problem.nodePath, *_node);
                problem.component = _component;
                problem.field.assign(_place.data(), _place.size());
                Append(problem.field, name);
                problem.text = text;
                problem.message = eastl::move(message);
                _problems.push_back(eastl::move(problem));
            }

            ReferenceCheck _check;
            Vector<ReferenceProblem>& _problems;
            SceneNode* _node = nullptr;
            StringView _component;
            SmallVector<size_t, 8> _places;  // the length of _place before each open compound
            FixedString<kPlaceCapacity> _place;
            bool _hasIds = false;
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
                problem.field = later.GetRefId() == id ? "refId" : "instanceId";
                problem.text = id;
                problem.message = Format("the id '{}' is also that of the node '{}', which references find", id.ToStringView(), found);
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
        SubtreeChanged(node);
    }

    void SceneIdIndex::Joined(const SceneNode& node) {
        const auto found = eastl::find(_joining.begin(), _joining.end(), &node);
        ASSERT(found != _joining.end());
        _joining.erase(found);
    }

    void SceneIdIndex::Refresh(SceneNode& root) {
        if (_valid) {
            return;
        }
        _entries.clear();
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
        const auto found = eastl::lower_bound(_entries.begin(), _entries.end(), id, [&scope](const Entry& entry, StringView wanted) {
            if (entry.scope != &scope) {
                return eastl::less<const SceneNode*>{}(entry.scope, &scope);
            }
            return entry.id.ToStringView() < wanted;
        });
        return found != _entries.end() && found->scope == &scope && found->id.ToStringView() == id ? found->node : nullptr;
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
        if (!id.Empty()) {
            _entries.push_back({&scope, id, static_cast<uint32_t>(_entries.size()), &node});
            node._indexedById = true;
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

    Optional<PoolString> MakeReferenceText(const SceneNode& from, SceneNode& target) {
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
