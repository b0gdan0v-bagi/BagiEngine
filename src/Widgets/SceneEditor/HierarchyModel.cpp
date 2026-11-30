#include "HierarchyModel.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/ClassMeta.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore::HierarchyModel {

    namespace {

        constexpr float kDropBeforeLimit = 0.25f;
        constexpr float kDropAfterLimit = 0.75f;

        char LowerAscii(char c) {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }

        bool IsSpace(char c) {
            return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
        }

        bool ContainsIgnoreCase(StringView text, StringView part) {
            if (part.size() > text.size()) {
                return false;
            }
            for (size_t start = 0; start + part.size() <= text.size(); ++start) {
                size_t i = 0;
                while (i < part.size() && LowerAscii(text[start + i]) == LowerAscii(part[i])) {
                    ++i;
                }
                if (i == part.size()) {
                    return true;
                }
            }
            return false;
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

        // Takes every node under @p node out of @p missing; stops the walk when nothing is missing any more
        void CrossOffFound(SceneNode& node, HashSet<const SceneNode*>& missing) {
            missing.erase(&node);
            for (const auto& child : node.GetChildren()) {
                if (missing.empty()) {
                    return;
                }
                CrossOffFound(*child, missing);
            }
        }

    }  // namespace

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

    void ResolveLive(SceneNode& root, Span<SceneNode* const> wanted, Vector<SceneNode*>& live, HashSet<const SceneNode*>& scratch) {
        live.clear();
        scratch.clear();
        scratch.insert(wanted.begin(), wanted.end());
        CrossOffFound(root, scratch);
        for (SceneNode* const node : wanted) {
            if (scratch.find(node) == scratch.end()) {
                live.push_back(node);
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
        if (!query.empty() && !ContainsIgnoreCase(source.GetName(row), query)) {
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

    DropPlace ClassifyDropPlace(float fractionOfRowHeight) {
        if (fractionOfRowHeight < kDropBeforeLimit) {
            return DropPlace::Before;
        }
        return fractionOfRowHeight >= kDropAfterLimit ? DropPlace::After : DropPlace::Into;
    }

    bool CanDrop(const SceneNode& dragged, const SceneNode& target, DropPlace place) {
        if (dragged.GetParent() == nullptr || dragged.HasEditorFlag(EditorFlags::Locked)) {
            return false;
        }
        if (&target == &dragged || target.IsDescendantOf(dragged)) {
            return false;
        }
        const SceneNode* const newParent = place == DropPlace::Into ? &target : target.GetParent();
        if (newParent == nullptr || newParent->HasEditorFlag(EditorFlags::Locked)) {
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
        if (node->GetParent() == nullptr && operation.kind != OperationKind::AddComponent) {
            return result;
        }
        // A copy of a locked node is allowed: the copy is unlocked
        const bool locked = node->HasEditorFlag(EditorFlags::Locked) && operation.kind != OperationKind::Duplicate;
        const bool parentLocked = operation.kind == OperationKind::Move && operation.parent != nullptr && operation.parent->HasEditorFlag(EditorFlags::Locked);
        if (locked || parentLocked) {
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
            case OperationKind::Move:
                if (history != nullptr ? history->MoveNode(scene, *node, operation.parent, operation.index) : scene.MoveNode(*node, operation.parent, operation.index)) {
                    result.changed = true;
                    result.reveal = node->GetParent();
                }
                break;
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
