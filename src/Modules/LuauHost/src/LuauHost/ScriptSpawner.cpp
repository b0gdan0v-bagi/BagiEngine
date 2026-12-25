#include "ScriptSpawner.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Events/ConfigEvents.h>

namespace BECore {

    ScriptSpawner::ScriptSpawner() : _readFile(MakeFileSystemNodeLoader(CoreManager::GetFileSystem())) {
        Subscribe<ConfigEvents::ConfigChangedEvent, &ScriptSpawner::OnConfigChanged>(this);
        Subscribe<ScenesWillRestoreEvent, &ScriptSpawner::OnScenesWillRestore>(this);
    }

    size_t ScriptSpawner::CountNodes(const SceneNode& node) {
        size_t count = 1;
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            count += CountNodes(*child);
        }
        return count;
    }

    size_t ScriptSpawner::CountCopied(const SceneNode& node) {
        size_t count = 1;
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            if (!IsLeftOut(*child, kNodeCopyOptions)) {
                count += CountCopied(*child);
            }
        }
        return count;
    }

    bool ScriptSpawner::TakeCall(uint32_t limit) {
        if (const uint64_t frame = FrameArena::GetFrameNumber(); frame != _frame) {
            _frame = frame;
            _calls = 0;
        }
        if (limit != 0 && _calls >= limit) {
            return false;
        }
        ++_calls;
        return true;
    }

    std::expected<IntrusivePtr<SceneNode>, String> ScriptSpawner::Read(StringView file, PoolString scene) {
        const String ref(file);
        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(ref.c_str());

        pugi::xml_document expanded;
        String error;
        Vector<String> warnings;
        NestedNodeFindings nested;
        const auto load = [this](StringView name, pugi::xml_document& out, String& reason) { return Load(name, out, reason); };
        if (!ExpandNodeReference(reference.document_element(), load, true, expanded, error, &warnings, &nested)) {
            return std::unexpected(std::move(error));
        }
        for (const String& dropped : nested.errors) {
            LOG_ERROR("Scene '{}': spawn of '{}': {}", scene.CStr(), ref, dropped);
        }
        for (const auto* skipped : {&warnings, &nested.warnings}) {
            for (const String& warning : *skipped) {
                LOG_WARNING("Scene '{}': spawn of '{}': {}", scene.CStr(), ref, warning);
            }
        }

        IntrusivePtr<SceneNode> node = DeserializeNode(expanded.document_element(), Format("{} spawn of {}", scene.CStr(), ref));
        node->SetGenerated(true);
        return node;
    }

    bool ScriptSpawner::Load(StringView ref, pugi::xml_document& out, String& error) {
        String key(ref);
        if (const auto found = _files.find(key); found != _files.end()) {
            out.reset(*found->second);
            return true;
        }
        if (!_readFile(ref, out, error)) {
            return false;
        }
        UniquePtr<pugi::xml_document> kept = MakeUnique<pugi::xml_document>();
        kept->reset(out);
        _files[std::move(key)] = std::move(kept);
        return true;
    }

    bool ScriptSpawner::HasRoom(SceneNode& root, size_t nodes, size_t limit) {
        if (limit == 0) {
            return true;
        }
        if (_stale) {
            Recount(root);
        } else if (_spawned.size() + nodes > limit) {
            Prune();
        }
        return _spawned.size() + nodes <= limit;
    }

    void ScriptSpawner::Count(SceneNode& node) {
        // Before the new ones are kept, so that no prune looks at them
        if (_spawned.size() >= _pruneAt) {
            Prune();
        }
        Keep(node);
    }

    void ScriptSpawner::Recount(SceneNode& root) {
        // Taken out first: nothing that dies here finds the list half gone
        const Vector<IntrusivePtr<SceneNode>> old = std::exchange(_spawned, {});
        Adopt(root);
        _stale = false;
        _pruneAt = std::max(kMinPruneSize, _spawned.size() * 2);
    }

    void ScriptSpawner::Adopt(SceneNode& node) {
        if (node.IsPendingRemoval()) {
            return;
        }
        if (node.IsSpawned()) {
            _spawned.emplace_back(&node);
        }
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            Adopt(*child);
        }
    }

    void ScriptSpawner::Keep(SceneNode& node) {
        node.SetSpawned(true);
        _spawned.emplace_back(&node);
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            Keep(*child);
        }
    }

    void ScriptSpawner::Prune() {
        const auto isGone = [](const IntrusivePtr<SceneNode>& node) { return node->TryGetScene() == nullptr || node->IsPendingRemoval(); };
        _spawned.erase(eastl::remove_if(_spawned.begin(), _spawned.end(), isGone), _spawned.end());
        _pruneAt = std::max(kMinPruneSize, _spawned.size() * 2);
    }

    void ScriptSpawner::Clear() {
        // Taken out first: nothing that dies here finds the list half gone
        const Vector<IntrusivePtr<SceneNode>> spawned = std::exchange(_spawned, {});
        _files.clear();
        _pruneAt = kMinPruneSize;
        _stale = true;
    }

    void ScriptSpawner::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& /*event*/) {
        _files.clear();
    }

    void ScriptSpawner::OnScenesWillRestore() {
        _files.clear();
    }

}  // namespace BECore
