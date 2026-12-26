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
            const StringView mount = kNodeFilesMountPoint;
            if (!path.starts_with(mount) || !path.substr(mount.size()).starts_with('/') || !path.ends_with(kNodeFileExtension)) {
                return {};
            }
            path.remove_prefix(mount.size() + 1);
            path.remove_suffix(kNodeFileExtension.size());
            return IsValidNodeRef(path) ? path : StringView();
        }

        constexpr NewFilePlace kNewNodePlace{.folder = "config/nodes/", .suffix = kNodeFileExtension, .subfolders = true};

        /// Whether @p path is a file of the config mount point as the disk spells it: a file system that ignores case would take a client's other spelling
        bool IsListedFile(const FileSystem& fileSystem, StringView path) {
            const Array<StringView, 1> extensions{kNodeFileExtension};
            const Vector<PoolString> files = fileSystem.EnumerateFiles(MountPoints::config, extensions);
            return eastl::any_of(files.begin(), files.end(), [path](PoolString file) { return file.ToStringView() == path; });
        }

        /// Whether the file at @p file may be a node file: its document element says so, or it does not parse and so cannot say
        bool MayBeNodeFile(const Path& file) {
            const Optional<String> text = XmlDocument::ReadFileBytes(file);
            XmlDocument document;
            return !text || !document.LoadFromString(*text) || StringView(document.GetRoot().GetPugiNode().name()) == kNodeElementName;
        }

    }  // namespace

    NodeFileDocumentSource::NodeFileDocumentSource(const FileSystem& fileSystem, ConfigManagerProvider configs, SceneProvider activeScene)
        : _fileSystem(fileSystem), _configs(std::move(configs)), _activeScene(std::move(activeScene)) {}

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
                if (const NodeFileDocument* const open = FindOpen(ref)) {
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
        for (const auto& document : _documents) {
            if (eastl::find(listed.begin(), listed.end(), document.get()) == listed.end()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    std::expected<ContentDocument*, ControlError> NodeFileDocumentSource::Open(StringView path) {
        const StringView ref = RefOfPath(path);
        if (ref.empty()) {
            return nullptr;
        }
        if (NodeFileDocument* const open = FindOpen(ref)) {
            return open;
        }
        if (!IsListedFile(_fileSystem, path) || !MayBeNodeFile(_fileSystem.ResolvePath(path))) {
            return nullptr;
        }
        // The name of a file on the disk, so the pool takes it
        auto document = MakeUnique<NodeFileDocument>(_fileSystem, PoolString::Intern(ref), [this](PoolString file) {
            Scene* const scene = _activeScene ? _activeScene() : nullptr;
            return scene != nullptr ? CountNodeInstances(*scene, file) : size_t{0};
        });
        if (auto read = document->Refresh(); !read) {
            return std::unexpected(std::move(read.error()));
        }
        _documents.push_back(std::move(document));
        return _documents.back().get();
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
        if (FindOpen(ref) != nullptr || _fileSystem.Exists(path)) {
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
        return ref ? FindOpen(*ref) : nullptr;
    }

    bool NodeFileDocumentSource::Close(StringView id) {
        const Optional<StringView> ref = DocumentIdName(EditorDocumentKind::NodeFile, id);
        const NodeFileDocument* const open = ref ? FindOpen(*ref) : nullptr;
        if (open == nullptr || open->HasUnsavedEdits()) {
            return false;
        }
        _documents.erase(eastl::find_if(_documents.begin(), _documents.end(), [open](const auto& document) { return document.get() == open; }));
        return true;
    }

    void NodeFileDocumentSource::AppendUnsaved(Vector<EditorDocumentState>& out) const {
        for (const auto& document : _documents) {
            if (document->HasUnsavedEdits()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    NodeFileDocument* NodeFileDocumentSource::FindOpen(StringView ref) const {
        const auto found = eastl::find_if(_documents.begin(), _documents.end(), [ref](const auto& document) { return document->GetRef().ToStringView() == ref; });
        return found != _documents.end() ? found->get() : nullptr;
    }

}  // namespace BECore
