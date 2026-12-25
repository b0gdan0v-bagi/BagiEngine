#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <TaskSystem/Task.h>
#include <atomic>
#include <cstdint>
#include <pugixml.hpp>

namespace BECore {

    class SceneNode;

    /**
     * @brief One node file on its way to a node: found, read and parsed on a pool thread, made into a node on the main thread
     * (`Scene/Streaming/CLAUDE.md`, "Threads")
     *
     * Dropping the handle abandons the read at any time: the task holds the request itself and writes into nothing else, and a read that
     * has not begun reads nothing.
     */
    class NodeFileRead final : public RefCountedAtomic {
    public:
        /// Starts the read of the node file of @p ref. Main thread; @p fs must outlive the task pool and nothing may mount or unmount on it
        [[nodiscard]] static IntrusivePtr<NodeFileRead> Start(const FileSystem& fs, StringView ref);

        /// Start() that reads on the calling thread, for who cannot wait: the request is done when it returns
        [[nodiscard]] static IntrusivePtr<NodeFileRead> ReadNow(const FileSystem& fs, StringView ref);

        NodeFileRead(PassKey<NodeFileRead>, const FileSystem& fs, StringView ref) : _fs(fs), _ref(ref) {}

        /// Whether the files have been read; true from then on
        [[nodiscard]] bool IsDone() const {
            return _done.load(std::memory_order_acquire);
        }

        /**
         * @brief Main thread, once IsDone(): the node, with its components and children, attached to nothing. Its instances and itself
         * are marked with their node files (SceneNode::GetSourceRef())
         *
         * Logs what the read met, each line naming @p what; null, with one error, when the file gives no node.
         */
        [[nodiscard]] IntrusivePtr<SceneNode> MakeNode(StringView what);

    private:
        static Task<void> ReadInBackground(IntrusivePtr<NodeFileRead> read);

        /// What the task does: everything that touches a file
        void Read();

        /// Expands again on the main thread, from what Read() kept, now that the nodes of the nested cooked files can be made
        void ExpandWithCooked();

        /// Fills _expanded, _error and the findings from the files @p loader gives
        void Expand(NodeFileLoaderRef loader);

        const FileSystem& _fs;
        const String _ref;

        // Written by the task before _done and read only after it
        pugi::xml_document _expanded;  // of an XML file: its node with the references expanded
        Vector<uint8_t> _cooked;       // of a cooked one, instead
        bool _isCooked = false;
        HashMap<String, pugi::xml_document> _nestedXml;  // the files an XML one nests, kept for MakeNode() when one of them is cooked
        HashMap<String, Vector<uint8_t>> _nestedCooked;  // the cooked ones among them
        Vector<String> _errors;                          // of nested references that were dropped
        Vector<String> _warnings;
        String _error;  // why the file gives no node
        std::atomic<bool> _done{false};
    };

}  // namespace BECore
