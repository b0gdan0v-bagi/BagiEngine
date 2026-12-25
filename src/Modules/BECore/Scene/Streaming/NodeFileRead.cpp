#include "NodeFileRead.h"

#include <BECore/File/File.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        String CookedLabel(StringView ref) {
            return Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeBinaryExtension);
        }

        bool ReadCookedBytes(const Path& file, StringView ref, Vector<uint8_t>& out, String& error) {
            std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(file, ReaderLimits::kMaxBinaryStreamBytes);
            if (!bytes) {
                error = Format("the node file '{}' cannot be read: {}", CookedLabel(ref), bytes.error());
                return false;
            }
            out = std::move(*bytes);
            return true;
        }

        IntrusivePtr<SceneNode> CookedNode(const Vector<uint8_t>& bytes, StringView ref, String& error) {
            BinaryDeserializer reader;
            const bool loaded = reader.LoadFromView(bytes.data(), bytes.size());
            return ReadCookedNode(reader, loaded, CookedLabel(ref), error);
        }

        size_t CountNodeElements(pugi::xml_node node) {
            size_t count = 1;
            VisitChildNodes(node, [&count](pugi::xml_node child) { count += CountNodeElements(child); });
            return count;
        }

    }  // namespace

    IntrusivePtr<NodeFileRead> NodeFileRead::Start(const FileSystem& fs, StringView ref) {
        IntrusivePtr<NodeFileRead> read = New<NodeFileRead>(PassKey<NodeFileRead>{}, fs, ref);
        TaskManager::GetInstance().Run(ReadInBackground(read), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Read node file"));
        return read;
    }

    IntrusivePtr<NodeFileRead> NodeFileRead::ReadNow(const FileSystem& fs, StringView ref) {
        IntrusivePtr<NodeFileRead> read = New<NodeFileRead>(PassKey<NodeFileRead>{}, fs, ref);
        read->Read();
        read->_done.store(true, std::memory_order_release);
        return read;
    }

    Task<void> NodeFileRead::ReadInBackground(IntrusivePtr<NodeFileRead> read) {
        // A single-thread build runs a task's first slice inside Run(): yielding puts the read under the frame budget
        co_await Yield();
        // The task's is the only handle left: nobody waits for this read
        if (read->GetRefCount() == 1) {
            co_return;
        }
        read->Read();
        read->_done.store(true, std::memory_order_release);
    }

    void NodeFileRead::Read() {
        BE_MEM_TAG(Scene);
        const std::expected<NodeFileLocation, String> location = FindNodeFile(_fs, _ref);
        _isCooked = location && location->cooked;
        if (_isCooked) {
            ReadCookedBytes(location->file, _ref, _cooked, _error);
            return;
        }

        const NodeFileLoader files = MakeFileSystemNodeLoader(_fs);
        Expand([this, &files](StringView ref, pugi::xml_document& out, String& error) {
            // The elements of a cooked file come from its node, which only the main thread may make: an empty node stands for it until MakeRoot()
            if (const auto nested = FindNodeFile(_fs, ref); nested && nested->cooked) {
                Vector<uint8_t> bytes;
                if (!ReadCookedBytes(nested->file, ref, bytes, error)) {
                    return false;
                }
                _nestedCooked[String{ref}] = std::move(bytes);
                out.append_child(kNodeElementName.data());
                return true;
            }
            if (!files(ref, out, error)) {
                return false;
            }
            _nestedXml[String{ref}].reset(out);
            return true;
        });
    }

    void NodeFileRead::ExpandWithCooked() {
        const NodeFileLoader files = MakeFileSystemNodeLoader(_fs);
        Expand([this, &files](StringView ref, pugi::xml_document& out, String& error) {
            if (const auto cooked = _nestedCooked.find(ref); cooked != _nestedCooked.end()) {
                const IntrusivePtr<SceneNode> node = CookedNode(cooked->second, ref, error);
                if (!node) {
                    return false;
                }
                AppendNodeElement(out, *node, NodeWriteOptions{.keepUnsavedFields = true, .keepSourceRefs = true});
                return true;
            }
            if (const auto xml = _nestedXml.find(ref); xml != _nestedXml.end()) {
                out.reset(xml->second);
                return true;
            }
            // Met only through a patch that the empty stand-in of a cooked file did not take
            return files(ref, out, error);
        });
        _nestedCooked.clear();
    }

    void NodeFileRead::Expand(NodeFileLoaderRef loader) {
        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(_ref.c_str());

        _warnings.clear();
        NestedNodeFindings nested;
        ExpandNodeReference(reference.document_element(), loader, true, _expanded, _error, &_warnings, &nested);
        _errors = std::move(nested.errors);
        _warnings.insert(_warnings.end(), nested.warnings.begin(), nested.warnings.end());
    }

    IntrusivePtr<SceneNode> NodeFileRead::MakeRoot(StringView what, size_t& made) {
        ASSERT(IsDone());
        BE_MEM_TAG(Scene);
        if (!_nestedCooked.empty()) {
            ExpandWithCooked();
        }
        String error = _error;
        IntrusivePtr<SceneNode> node;
        if (error.empty() && _isCooked) {
            node = CookedNode(_cooked, _ref, error);
            if (node) {
                node->SetSourceRef(PoolString::Intern(_ref));
            }
        }
        if (!error.empty()) {
            LOG_ERROR("{}: cannot load node file '{}': {}", what, _ref, error);
            return {};
        }
        if (node) {
            made += CountSubtreeNodes(*node);
            return node;
        }

        for (const String& dropped : _errors) {
            LOG_ERROR("{}: node file '{}': {}", what, _ref, dropped);
        }
        for (const String& warning : _warnings) {
            LOG_WARNING("{}: node file '{}': {}", what, _ref, warning);
        }
        ++made;
        return MakeExpandedRoot(what);
    }

    IntrusivePtr<SceneNode> NodeFileRead::MakeExpandedRoot(StringView what) {
        const pugi::xml_node root = _expanded.document_element();
        _unmade = _expanded.append_child(kChildrenElementName.data());
        VisitChildNodes(root, [this](pugi::xml_node child) { _unmade.append_move(child); });
        return DeserializeNode(root, what);
    }

    size_t NodeFileRead::GetNextChildSize() const {
        const pugi::xml_node next = _unmade.first_child();
        return next ? CountNodeElements(next) : 0;
    }

    IntrusivePtr<SceneNode> NodeFileRead::MakeChild(StringView what) {
        BE_MEM_TAG(Scene);
        const pugi::xml_node next = _unmade.first_child();
        IntrusivePtr<SceneNode> child = DeserializeNode(next, what);
        _unmade.remove_child(next);
        return child;
    }

}  // namespace BECore
