#include "NodeFileDocumentSource.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/UI/UINodeFileSave.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/NewContentFile.h>

namespace BECore {

    namespace {

        /// The reference of the node file at the virtual path @p path (`config/<ref>.xml`), or an empty view
        StringView RefOfPath(StringView path) {
            // Only the exact lower-case extension: the loader builds `<ref>.xml`, which another spelling would not match on a case-sensitive disk
            const StringView ref = NodeRefOfPath(path);
            return path.ends_with(kNodeFileExtension) && IsValidNodeRef(ref) ? ref : StringView();
        }

        constexpr NewFilePlace kNewNodePlace{.folder = "config/nodes/", .suffix = kNodeFileExtension, .subfolders = true};

        /// Whether @p path is a file of the config mount point as the disk spells it: a file system that ignores case would take a client's other spelling
        bool IsListedFile(const FileSystem& fileSystem, StringView path) {
            const Array<StringView, 1> extensions{kNodeFileExtension};
            return FindListedFile(fileSystem.EnumerateFiles(MountPoints::config, extensions), path).has_value();
        }

        /// Whether the file at @p file may be a node file: its document element says so, or it does not parse and so cannot say
        bool MayBeNodeFile(const Path& file) {
            const Optional<String> text = XmlDocument::ReadFileBytes(file);
            XmlDocument document;
            return !text || !document.LoadFromString(*text) || StringView(document.GetRoot().GetPugiNode().name()) == kNodeElementName;
        }

    }  // namespace

    NodeFileDocumentSource::NodeFileDocumentSource(const FileSystem& fileSystem, ConfigManagerProvider configs, SceneProvider activeScene)
        : _fileSystem(fileSystem), _configs(std::move(configs)), _activeScene(std::move(activeScene)), _documents([](const NodeFileDocument& document) { return document.GetRef().ToStringView(); }) {}

    NodeFileDocumentSource::~NodeFileDocumentSource() = default;

    void NodeFileDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        Vector<const NodeFileDocument*> listed;
        if (const ConfigManager* const configs = _configs ? _configs() : nullptr) {
            for (const PoolString name : configs->GetAllConfigNames()) {
                // No node for a `.bin`, which takes no edit
                const XmlNode root = configs->GetConfig(name);
                if (!root || StringView(root.GetPugiNode().name()) != kNodeElementName) {
                    continue;
                }
                const String path = MakeConfigDocument(*configs, EditorDocumentKind::NodeFile, name.ToStringView(), false, name).path;
                const StringView ref = RefOfPath(path);
                if (ref.empty()) {
                    continue;
                }
                if (const NodeFileDocument* const open = _documents.Find(ref)) {
                    out.push_back(open->GetInfo());
                    listed.push_back(open);
                    continue;
                }
                EditorDocumentState row = MakeNodeFileDocument(_fileSystem, PoolString::Intern(ref));
                row.dirty = false;
                out.push_back(std::move(row));
            }
        }
        // One the manager does not know: made after the start, or behind another file of its stem
        _documents.AppendUnlisted(listed, out);
    }

    std::expected<ContentDocument*, ControlError> NodeFileDocumentSource::Open(StringView path) {
        const StringView ref = RefOfPath(path);
        if (ref.empty()) {
            return nullptr;
        }
        if (NodeFileDocument* const open = _documents.Find(ref)) {
            return open;
        }
        if (!IsListedFile(_fileSystem, path) || !MayBeNodeFile(_fileSystem.ResolvePath(path))) {
            return nullptr;
        }
        // The name of a file on the disk, so the pool takes it
        return _documents.Add(MakeUnique<NodeFileDocument>(_fileSystem, PoolString::Intern(ref), [this](PoolString file) {
            Scene* const scene = _activeScene ? _activeScene() : nullptr;
            return scene != nullptr ? CountNodeInstances(*scene, file) : size_t{0};
        }));
    }

    void NodeFileDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        out.push_back({.create = NewContentWords::kNode, .path = kNewNodePlace.Pattern(), .suggested = "config/nodes/node.xml", .document = EditorDocumentKind::NodeFile, .asset = AssetKind::Node});
    }

    std::expected<ContentDocument*, ControlError> NodeFileDocumentSource::Create(const NewContentRequest& request) {
        if (request.create != NewContentWords::kNode) {
            return nullptr;
        }
        const StringView path = request.path;
        if (const auto fits = CheckNewDocumentPath(request.create, kNewNodePlace, path); !fits) {
            return std::unexpected(fits.error());
        }
        const StringView ref = RefOfPath(path);
        // An open document outlives its file, with the edits a new one would drop
        if (_documents.Find(ref) != nullptr || _fileSystem.Exists(path)) {
            return RefuseTakenPath(path);
        }
        const std::expected<PoolString, String> free = ValidateNewNodeFileRef(_fileSystem, ref);
        if (!free) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, free.error()));
        }
        pugi::xml_document document;
        pugi::xml_node node = document.append_child(kNodeElementName.data());
        const size_t slash = ref.rfind('/');
        node.append_attribute("name").set_value(String(ref.substr(slash + 1)).c_str());
        node.append_attribute(kContentVersionAttribute.data()).set_value(kContentVersion);
        const std::expected<Path, String> written = WriteNodeFile(_fileSystem, *free, document);
        if (!written) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, written.error()));
        }
        return OpenNewContentFile(_fileSystem, path, *written, [this, path] { return Open(path); });
    }

    ContentDocument* NodeFileDocumentSource::Find(StringView id) {
        const Optional<StringView> ref = DocumentIdName(EditorDocumentKind::NodeFile, id);
        return ref ? _documents.Find(*ref) : nullptr;
    }

    bool NodeFileDocumentSource::Close(StringView id) {
        const Optional<StringView> ref = DocumentIdName(EditorDocumentKind::NodeFile, id);
        return ref && _documents.Close(*ref);
    }

    void NodeFileDocumentSource::AppendUnsaved(Vector<EditorDocumentState>& out) const {
        _documents.AppendUnsaved(out);
    }

}  // namespace BECore
