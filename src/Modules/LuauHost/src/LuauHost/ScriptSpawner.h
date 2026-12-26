#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore::ConfigEvents {
    struct ConfigChangedEvent;
}

namespace BECore {

    struct ScenesWillRestoreEvent;

    /**
     * @brief What `self:spawn` and `self:clone` keep for one scene: the node files read for them and the count of what they made
     *
     * A node file is read once and dropped with every change of a config and every restore of the scenes, so an edited one is
     * what the next Play and the next spawn after a hot reload make.
     */
    class ScriptSpawner final : public SubscriptionHolder {
    public:
        ScriptSpawner();

        /// The nodes of @p node and below it
        [[nodiscard]] static size_t CountNodes(const SceneNode& node);
        /// The nodes a Scene::CopyNode() of @p node makes
        [[nodiscard]] static size_t CountCopied(const SceneNode& node);

        /// Counts a call against the running frame; false, with nothing counted, past @p limit of them (0 is off)
        [[nodiscard]] bool TakeCall(uint32_t limit);

        /// A generated node of the node file @p file that is in no scene yet, or why there is none; what is wrong below it is logged
        [[nodiscard]] std::expected<IntrusivePtr<SceneNode>, String> Read(StringView file, PoolString scene);

        /// Whether @p nodes more may be spawned with at most @p limit of them in the scene of @p root (0 is off)
        [[nodiscard]] bool HasRoom(SceneNode& root, size_t nodes, size_t limit);

        /// Counts @p node, which was just put into the scene, and what is below it for as long as each is there
        void Count(SceneNode& node);

        /// The next HasRoom() takes the spawned nodes of the scene from its tree: a load of a state dump brings ones nobody counted here
        void MarkStale() {
            _stale = true;
        }

        /// Drops the files and the nodes: a held node keeps its components, and through them the VM
        void Clear();

    private:
        /// How many nodes are kept before the ones that are gone are first looked for
        static constexpr size_t kMinPruneSize = 64;

        /// The loader of the expansion: the cached document of @p ref, read on the first ask
        bool Load(StringView ref, pugi::xml_document& out, String& error);
        /// Marks @p node and what is below it as spawned and counts them
        void Keep(SceneNode& node);
        void Recount(SceneNode& root);
        void Adopt(SceneNode& node);
        void Prune();
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void OnScenesWillRestore();

        NodeFileLoader _readFile;
        /// By reference; only the files that could be read
        HashMap<String, UniquePtr<pugi::xml_document>> _files;
        Vector<IntrusivePtr<SceneNode>> _spawned;
        size_t _pruneAt = kMinPruneSize;
        /// Also at first: a scene may hold spawned nodes before its runtime is made
        bool _stale = true;
        uint64_t _frame = 0;
        uint32_t _calls = 0;
    };

}  // namespace BECore
