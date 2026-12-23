#include "UITreeRows.h"

#include <BECore/Logger/Logger.h>

namespace BECore {

    void UITreeRows::SetSource(IntrusivePtr<UITreeSource> source) {
        if (source.Get() == _source.Get()) {
            return;
        }
        _source = std::move(source);
        _version = _source ? _source->GetVersion() : 0;
        ++_epoch;
        _stale = true;
    }

    bool UITreeRows::SetExpanded(PoolString node, bool expanded) {
        if (node.Empty() || IsExpanded(node) == expanded) {
            return false;
        }
        _nodes[node].expanded = expanded;
        _stale = true;
        return true;
    }

    bool UITreeRows::IsExpanded(PoolString node) const {
        const auto found = _nodes.find(node);
        return found != _nodes.end() && found->second.expanded;
    }

    void UITreeRows::ExpandAncestors(PoolString node) {
        if (!_source || node.Empty()) {
            return;
        }
        PoolString parent = _source->GetParent(node);
        for (uint32_t level = 0; level < kMaxDepth && !parent.Empty(); ++level) {
            SetExpanded(parent, true);
            parent = _source->GetParent(parent);
        }
    }

    bool UITreeRows::Update() {
        bool moved = false;
        if (_source) {
            if (const uint64_t version = _source->GetVersion(); version != _version) {
                _version = version;
                ++_epoch;
                moved = true;
            }
        }
        if (!_stale && !(moved && HasChanged())) {
            return false;
        }
        _stale = false;
        Build();
        return true;
    }

    Optional<uint32_t> UITreeRows::FindRow(PoolString node) const {
        const auto found = _nodes.find(node);
        if (found == _nodes.end() || _build == 0 || found->second.builtAt != _build) {
            return {};
        }
        return found->second.row;
    }

    bool UITreeRows::List(PoolString key, Node& node) {
        node.listedAt = _epoch;
        const uint32_t count = std::min(_source->GetChildCount(key), kMaxRows);
        bool changed = node.children.size() != count;
        node.children.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            Child child{_source->GetChild(key, i)};
            child.hasChildren = !child.key.Empty() && _source->HasChildren(child.key);
            if (node.children[i] != child) {
                node.children[i] = child;
                changed = true;
            }
        }
        return changed;
    }

    void UITreeRows::ListIfOld(PoolString key, Node& node) {
        if (node.listedAt != _epoch) {
            List(key, node);
        }
    }

    bool UITreeRows::HasChanged() {
        if (List({}, _root)) {
            return true;
        }
        // The rows are depth first, so a node is asked only after every level above it was found as it was
        for (const UITreeRow& row : _rows) {
            if (row.expanded && List(row.key, _nodes[row.key])) {
                return true;
            }
        }
        return false;
    }

    void UITreeRows::Build() {
        BE_PROFILE_SCOPE("UITreeRows::Build");
        ++_build;
        _rows.clear();
        if (!_source) {
            return;
        }
        ListIfOld({}, _root);
        AppendChildren(_root, 0);
    }

    void UITreeRows::AppendChildren(const Node& parent, uint32_t depth) {
        for (const Child& child : parent.children) {
            if (_rows.size() >= kMaxRows) {
                Warn("too many rows, the tree ends at", child.key);
                return;
            }
            if (child.key.Empty()) {
                Warn("a node with an empty key is left out", child.key);
                continue;
            }
            Node& node = _nodes[child.key];
            if (node.builtAt == _build) {
                Warn("a node that has a row already is left out", child.key);
                continue;
            }
            node.builtAt = _build;
            node.row = static_cast<uint32_t>(_rows.size());

            const bool deepest = depth + 1 >= kMaxDepth;
            if (deepest && child.hasChildren) {
                Warn("too deep, nothing is shown below", child.key);
            }
            const bool hasChildren = child.hasChildren && !deepest;
            const bool expanded = hasChildren && node.expanded;
            _rows.push_back({child.key, depth, hasChildren, expanded});
            if (expanded) {
                ListIfOld(child.key, node);
                AppendChildren(node, depth + 1);
            }
        }
    }

    void UITreeRows::Warn(const char* what, PoolString key) {
        if (!std::exchange(_warned, true)) {
            LOG_WARNING("UITreeRows: {} '{}'", what, key.ToStringView());
        }
    }

}  // namespace BECore
