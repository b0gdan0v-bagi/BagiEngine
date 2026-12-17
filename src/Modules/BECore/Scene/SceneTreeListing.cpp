#include "SceneTreeListing.h"

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>

namespace BECore {

    void SceneTreeListing::Add(const SceneNode& node, size_t depth) {
        if (depth > SceneNodePathLimits::kMaxSegments || _path.size() > SceneNodePathLimits::kMaxPathBytes) {
            _answer.truncated = true;  // a path that could not be read back is not listed
            return;
        }
        if (!_filter || (*_filter)(node)) {
            if (_answer.nodes.size() >= _limit) {
                _answer.truncated = true;
                _full = true;
                return;
            }
            SceneTreeNodeAnswer entry;
            entry.components.reserve(node.GetComponents().size());
            for (const auto& component : node.GetComponents()) {
                entry.components.push_back(TextView(component->GetTypeMeta().typeName));
            }
            entry.id = node.GetRuntimeId();
            entry.layer = node.GetLayer();
            entry.name = TextView(node.GetName().ToStringView());
            entry.path = ArenaString(_path.data(), _path.size());
            _answer.nodes.push_back(std::move(entry));
        }
        AddChildren(node, depth, true);
    }

    void SceneTreeListing::AddChildren(const SceneNode& node, size_t depth, bool separate) {
        for (const auto& child : node.GetChildren()) {
            if (_full) {
                return;
            }
            const size_t length = _path.size();
            if (separate) {
                _path.push_back('/');
            }
            AppendSceneNodeSegment(_path, *child);
            Add(*child, depth + 1);
            _path.resize(length);
        }
    }

    void SceneTreeListing::AddFrom(const SceneNode& start) {
        AppendSceneNodePath(_path, start);
        size_t depth = 0;
        for (const SceneNode* node = &start; node->GetParent() != nullptr; node = node->GetParent()) {
            ++depth;
        }
        Add(start, depth);
    }

}  // namespace BECore
