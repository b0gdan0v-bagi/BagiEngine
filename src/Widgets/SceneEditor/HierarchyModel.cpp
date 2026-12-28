#include "HierarchyModel.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReferences.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore::HierarchyModel {

    namespace {

        constexpr float kDropBeforeLimit = 0.25f;
        constexpr float kDropAfterLimit = 0.75f;
        constexpr StringView kLockedRefusal = "The node is locked in the editor";
        constexpr StringView kGeneratedRefusal = "Made at run time, or below such a node: a Save does not write it";
        constexpr StringView kRootComponentRefusal = "A scene file holds the root's children alone: a component of the root is not saved";

        bool IsSpace(char c) {
            return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
        }

        size_t IndexAmongSiblings(const SceneNode& node) {
            const SceneNode* parent = node.GetParent();
            if (!parent) {
                return 0;
            }
            const auto& siblings = parent->GetChildren();
            for (size_t i = 0; i < siblings.size(); ++i) {
                if (siblings[i].Get() == &node) {
                    return i;
                }
            }
            return siblings.size();
        }

        // The index of a drop among the children of its new parent, counted after the dragged node left its old place
        size_t DropIndex(const SceneNode& dragged, const SceneNode& target, DropPlace place) {
            if (place == DropPlace::Into) {
                const size_t count = target.GetChildren().size();
                // Inside its own parent the node leaves the list first, so the end is one earlier
                return &target == dragged.GetParent() ? count - 1 : count;
            }
            size_t index = IndexAmongSiblings(target) + (place == DropPlace::After ? 1 : 0);
            if (target.GetParent() == dragged.GetParent() && IndexAmongSiblings(dragged) < index) {
                --index;
            }
            return index;
        }

        void AddComponentTypes(const SceneNode& node, Vector<StringView>& out) {
            for (const auto& component : node.GetComponents()) {
                out.push_back(component->GetTypeMeta().typeName);
            }
            for (const auto& child : node.GetChildren()) {
                AddComponentTypes(*child, out);
            }
        }

        // A pointer ResolveLive is asked about, and whether its walk met it
        struct Wanted {
            const SceneNode* node = nullptr;
            bool found = false;
        };

        bool ByAddress(const Wanted& left, const Wanted& right) {
            return eastl::less<const SceneNode*>{}(left.node, right.node);
        }

        // The entry of @p node in @p sorted (ByAddress), or null
        Wanted* FindWanted(ArenaVector<Wanted>& sorted, const SceneNode* node) {
            const auto found = eastl::lower_bound(sorted.begin(), sorted.end(), Wanted{node}, ByAddress);
            return found != sorted.end() && found->node == node ? found : nullptr;
        }

        // Marks the entries whose node is in the tree under @p node; stops once @p missing, the count of those not met, is zero
        void MarkFound(const SceneNode& node, ArenaVector<Wanted>& sorted, size_t& missing) {
            if (Wanted* const wanted = FindWanted(sorted, &node)) {
                wanted->found = true;
                --missing;
            }
            for (const auto& child : node.GetChildren()) {
                if (missing == 0) {
                    return;
                }
                MarkFound(*child, sorted, missing);
            }
        }

    }  // namespace

    bool IsRefusedAsGenerated(const SceneNode& node) {
        return CoreManager::GetPlaySession().IsEditing() && node.IsGeneratedInTree();
    }

    StringView EditRefusal(const SceneNode& node) {
        // Ahead of the lock: unlocking such a node would not let it be edited
        if (IsRefusedAsGenerated(node)) {
            return kGeneratedRefusal;
        }
        return node.HasEditorFlag(EditorFlags::Locked) ? kLockedRefusal : StringView{};
    }

    StringView UnsavedComponentRefusal(const SceneNode& node) {
        if (IsRefusedAsGenerated(node)) {
            return kGeneratedRefusal;
        }
        const bool unsavedRoot = node.GetParent() == nullptr && CoreManager::GetPlaySession().IsEditing();
        return unsavedRoot ? kRootComponentRefusal : StringView{};
    }

    StringView ComponentRefusal(const SceneNode& node) {
        const StringView refusal = EditRefusal(node);
        return refusal.empty() ? UnsavedComponentRefusal(node) : refusal;
    }

    SceneNode* FindNode(SceneNode& root, const SceneNode* wanted) {
        if (&root == wanted) {
            return &root;
        }
        for (const auto& child : root.GetChildren()) {
            if (SceneNode* found = FindNode(*child, wanted)) {
                return found;
            }
        }
        return nullptr;
    }

    void ResolveLive(SceneNode& root, Span<SceneNode* const> wanted, Vector<SceneNode*>& live) {
        live.clear();
        const ScratchScope scope;
        ArenaVector<Wanted> sorted{ArenaAllocator(scope.GetArena())};
        sorted.reserve(wanted.size());
        for (const SceneNode* const node : wanted) {
            sorted.push_back({node});
        }
        eastl::sort(sorted.begin(), sorted.end(), ByAddress);
        sorted.erase(eastl::unique(sorted.begin(), sorted.end(), [](const Wanted& left, const Wanted& right) { return left.node == right.node; }), sorted.end());

        size_t missing = sorted.size();
        MarkFound(root, sorted, missing);
        for (SceneNode* const node : wanted) {
            if (FindWanted(sorted, node)->found) {
                live.push_back(node);
            }
        }
    }

    void ResolveLive(SceneNode& root, Span<SceneNode* const> wanted, Vector<SceneNode*>& live, HashSet<const SceneNode*>& missing) {
        ResolveLive(root, wanted, live);
        missing.clear();
        size_t nextLive = 0;  // live holds a part of wanted, in its order
        for (SceneNode* const node : wanted) {
            if (nextLive < live.size() && live[nextLive] == node) {
                ++nextLive;
            } else {
                missing.insert(node);
            }
        }
    }

    bool ContainsNode(const SceneNode& root, const SceneNode* node) {
        // FindNode takes a mutable root only to hand back a mutable node; this one never writes through it
        return FindNode(const_cast<SceneNode&>(root), node) != nullptr;
    }

    void AncestorsOf(const SceneNode& node, Vector<SceneNode*>& out) {
        out.clear();
        for (SceneNode* ancestor = node.GetParent(); ancestor != nullptr; ancestor = ancestor->GetParent()) {
            out.push_back(ancestor);
        }
        eastl::reverse(out.begin(), out.end());
    }

    bool IsFilterActive(StringView query, StringView componentType) {
        return !query.empty() || !componentType.empty();
    }

    bool NodeMatchesFilter(const IHierarchySource& source, HierarchyRow row, StringView query, StringView componentType) {
        if (!query.empty() && !AsciiText::ContainsIgnoreCase(source.GetName(row), query)) {
            return false;
        }
        return componentType.empty() || source.HasComponent(row, componentType);
    }

    bool SubtreeMatchesFilter(const IHierarchySource& source, HierarchyRow row, StringView query, StringView componentType) {
        if (NodeMatchesFilter(source, row, query, componentType)) {
            return true;
        }
        for (size_t i = 0, count = source.GetChildCount(row); i < count; ++i) {
            if (SubtreeMatchesFilter(source, source.GetChild(row, i), query, componentType)) {
                return true;
            }
        }
        return false;
    }

    bool FilterMatches::Collect(const IHierarchySource& source, HierarchyRow root, StringView query, StringView componentType) {
        _shown.clear();
        const bool any = Walk(source, root, query, componentType);
        eastl::sort(_shown.begin(), _shown.end(), [](const Shown& left, const Shown& right) { return eastl::less<const void*>{}(left.handle, right.handle); });
        return any;
    }

    bool FilterMatches::Walk(const IHierarchySource& source, HierarchyRow row, StringView query, StringView componentType) {
        bool below = false;
        for (size_t i = 0, count = source.GetChildCount(row); i < count; ++i) {
            // Not short-circuited: every row needs its answer
            if (Walk(source, source.GetChild(row, i), query, componentType)) {
                below = true;
            }
        }
        const bool matches = NodeMatchesFilter(source, row, query, componentType);
        if (!matches && !below) {
            return false;
        }
        _shown.push_back({row.handle, matches});
        return true;
    }

    const FilterMatches::Shown* FilterMatches::Find(HierarchyRow row) const {
        const auto found = eastl::lower_bound(_shown.begin(), _shown.end(), row.handle, [](const Shown& shown, const void* handle) { return eastl::less<const void*>{}(shown.handle, handle); });
        return found != _shown.end() && found->handle == row.handle ? found : nullptr;
    }

    void FormatComponentLabel(const ClassMeta& meta, Span<char> out) {
        snprintf(out.data(), out.size(), "%s %.*s", IconOfClass(meta), static_cast<int>(meta.typeName.size()), meta.typeName.data());
    }

    DropPlace ClassifyDropPlace(float fractionOfRowHeight) {
        if (fractionOfRowHeight < kDropBeforeLimit) {
            return DropPlace::Before;
        }
        return fractionOfRowHeight >= kDropAfterLimit ? DropPlace::After : DropPlace::Into;
    }

    bool CanDrop(const SceneNode& dragged, const SceneNode& target, DropPlace place) {
        if (dragged.GetParent() == nullptr || !EditRefusal(dragged).empty()) {
            return false;
        }
        if (&target == &dragged || target.IsDescendantOf(dragged)) {
            return false;
        }
        const SceneNode* const newParent = place == DropPlace::Into ? &target : target.GetParent();
        if (newParent == nullptr || !EditRefusal(*newParent).empty()) {
            return false;
        }

        // The node stays where it is: a drop on the neighbour that already touches it, or at the end of the parent it already ends
        if (newParent == dragged.GetParent()) {
            return DropIndex(dragged, target, place) != IndexAmongSiblings(dragged);
        }
        return true;
    }

    DropTarget ResolveDrop(const SceneNode& dragged, SceneNode& target, DropPlace place) {
        return {place == DropPlace::Into ? &target : target.GetParent(), DropIndex(dragged, target, place)};
    }

    OperationResult ApplyOperation(Scene& scene, const Operation& operation, SceneEditHistory* history) {
        OperationResult result;
        SceneNode* const node = operation.node;
        if (node == nullptr || (node != &scene.GetRootNode() && !node->IsDescendantOf(scene.GetRootNode()))) {
            return result;
        }
        // The root takes a component and nothing else
        if (node->GetParent() == nullptr && (operation.kind != OperationKind::AddComponent || !ComponentRefusal(*node).empty())) {
            return result;
        }
        // A copy of a locked node is allowed: the copy is unlocked. It is authored, so one of a node made at run time would be saved
        const bool refused = operation.kind == OperationKind::Duplicate ? IsRefusedAsGenerated(*node) : !EditRefusal(*node).empty();
        const bool parentRefused = operation.kind == OperationKind::Move && operation.parent != nullptr && !EditRefusal(*operation.parent).empty();
        if (refused || parentRefused) {
            return result;
        }
        switch (operation.kind) {
            case OperationKind::Delete: {
                SceneNode* const parent = node->GetParent();
                if (history != nullptr) {
                    result.changed = history->RemoveNode(scene, *node);
                } else {
                    parent->RemoveChild(node);
                    result.changed = true;
                }
                result.reveal = parent;
                break;
            }
            case OperationKind::Duplicate: {
                const IntrusivePtr<SceneNode> copy = history != nullptr ? history->DuplicateNode(scene, *node) : scene.DuplicateNode(*node);
                if (copy) {
                    result.changed = true;
                    result.created = copy.Get();
                    result.reveal = copy->GetParent();
                }
                break;
            }
            case OperationKind::Move: {
                if (history == nullptr) {
                    result.changed = scene.MoveNode(*node, operation.parent, operation.index);
                } else {
                    const auto nodeFiles = [](StringView ref, pugi::xml_document& out, String& error) { return CoreManager::GetNodeFileImages().MakeLoader()(ref, out, error); };
                    const std::expected<bool, String> moved = MoveNodeKeepingReferences(*history, scene, *node, operation.parent, operation.index, nodeFiles);
                    if (!moved) {
                        LOG_WARNING("Hierarchy: {}", moved.error());
                        EditorToastEvent::Emit(ToastLevel::Warning, moved.error());
                    }
                    result.changed = moved.value_or(false);
                }
                if (result.changed) {
                    result.reveal = node->GetParent();
                }
                break;
            }
            case OperationKind::Rename:
                if (history != nullptr) {
                    result.changed = history->RenameNode(scene, *node, operation.name);
                } else if (node->GetName() != operation.name) {
                    node->SetName(operation.name);
                    result.changed = true;
                }
                break;
            case OperationKind::AddComponent:
                if (history != nullptr) {
                    result.changed = history->AddComponent(scene, *node, operation.component);
                } else if (operation.component && operation.component->TryGetNode() == nullptr) {
                    node->AddComponent(operation.component);
                    result.changed = true;
                }
                break;
            case OperationKind::None:
                break;
        }
        return result;
    }

    bool IsSelfOrAncestorOf(const SceneNode* ancestor, const SceneNode* node) {
        return ancestor != nullptr && node != nullptr && (ancestor == node || node->IsDescendantOf(*ancestor));
    }

    bool ValidateName(StringView text) {
        if (text.size() > kMaxNodeNameLength) {
            return false;
        }
        for (const char c : text) {
            if (!IsSpace(c)) {
                return true;
            }
        }
        return false;
    }

    void CollectComponentTypes(const SceneNode& root, Vector<StringView>& out) {
        out.clear();
        AddComponentTypes(root, out);
        eastl::sort(out.begin(), out.end());
        out.erase(eastl::unique(out.begin(), out.end()), out.end());
    }

}  // namespace BECore::HierarchyModel
