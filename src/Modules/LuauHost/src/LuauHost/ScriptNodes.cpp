#include "ScriptNodes.h"

namespace BECore {

    namespace {

        bool IsLive(const SceneNode& node) {
            return node.TryGetScene() != nullptr && !node.IsPendingRemoval();
        }

    }  // namespace

    uint64_t ScriptNodes::HandOut(SceneNode& node) {
        const uint64_t id = node.GetRuntimeId();
        if (const auto found = _nodes.find(id); found != _nodes.end()) {
            // An undo gives the number of a removed node to the one it makes anew
            found->second = IntrusivePtr<SceneNode>(&node);
            return id;
        }
        if (_nodes.size() >= _pruneAt) {
            Prune();
        }
        _nodes[id] = IntrusivePtr<SceneNode>(&node);
        return id;
    }

    const SceneNode* ScriptNodes::Held(uint64_t id) const {
        const auto found = _nodes.find(id);
        return found != _nodes.end() ? found->second.Get() : nullptr;
    }

    SceneNode* ScriptNodes::Resolve(uint64_t id) const {
        const auto found = _nodes.find(id);
        return found != _nodes.end() && IsLive(*found->second) ? found->second.Get() : nullptr;
    }

    void ScriptNodes::Clear() {
        // Taken out first: a component that dies here finds no entry of its own
        const auto nodes = std::exchange(_nodes, {});
    }

    void ScriptNodes::Prune() {
        for (auto it = _nodes.begin(); it != _nodes.end();) {
            if (IsLive(*it->second)) {
                ++it;
            } else {
                it = _nodes.erase(it);
            }
        }
        _pruneAt = std::max(kMinPruneSize, _nodes.size() * 2);
    }

}  // namespace BECore
