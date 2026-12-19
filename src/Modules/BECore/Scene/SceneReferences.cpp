#include "SceneReferences.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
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

        const SceneNode& TopOf(const SceneNode& node) {
            const SceneNode* top = &node;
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
            if (const Scene* const scene = from.TryGetScene()) {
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

    }  // namespace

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

    SceneNode* SceneIdIndex::Find(SceneNode& root, const SceneNode& scope, StringView id) {
        if (!_valid) {
            _entries.clear();
            Add(root, nullptr);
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
