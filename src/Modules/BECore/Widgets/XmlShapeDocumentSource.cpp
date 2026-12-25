#include "XmlShapeDocumentSource.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectManifestShape.h>
#include <BECore/Text/TextConfigShape.h>
#include <BECore/UI/UIStringsShape.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/XmlShapeDocument.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kXmlExtension = ".xml";

        /// Adds the shapes of the engine's own configs to @p registry; each is one line of a later work package
        void AddBuiltInShapes(XmlShapeRegistry& registry) {
            AddTextConfigShape(registry);
            AddUIStringsShape(registry);
            AddProjectManifestShape(registry);
        }

        [[nodiscard]] String ConfigPathOf(const XmlShapedConfigEntry& entry) {
            return Format("{}/{}{}", PoolString(MountPoints::config).ToStringView(), entry.stem, kXmlExtension);
        }

    }  // namespace

    XmlShapeDocumentSource::XmlShapeDocumentSource(const FileSystem& fileSystem, XmlShapeRegistry& registry, ConfigManagerProvider configs)
        : _fileSystem(fileSystem), _registry(registry), _configs(std::move(configs)) {
        AddBuiltInShapes(_registry);
    }

    XmlShapeDocumentSource::~XmlShapeDocumentSource() = default;

    String XmlShapeDocumentSource::NameOf(const XmlShapedConfigEntry& entry) {
        if (!entry.stem.empty()) {
            return String(entry.stem);
        }
        StringView name = entry.projectFile;
        if (name.ends_with(kXmlExtension)) {
            name.remove_suffix(kXmlExtension.size());
        }
        return String(name);
    }

    std::expected<Path, String> XmlShapeDocumentSource::FindFileOf(const XmlShapedConfigEntry& entry) const {
        if (!entry.stem.empty()) {
            Path file = _fileSystem.ResolvePath(ConfigPathOf(entry));
            if (file.Empty()) {
                return std::unexpected(String("the file does not exist"));
            }
            return file;
        }
        if (_fileSystem.GetProjectFolder().Empty()) {
            return std::unexpected(Format("'{}' is the file of a project and no project is open", entry.projectFile));
        }
        if (!_fileSystem.GetContentOverlay().Empty()) {
            return std::unexpected(Format("'{}' lies outside the content overlay, which covers config/ and assets/ only: a save would write the real project", entry.projectFile));
        }
        Path file = _fileSystem.GetProjectFolder() / entry.projectFile;
        if (!GetFileInfo(file.View())) {
            return std::unexpected(String("the file does not exist"));
        }
        return file;
    }

    Optional<EditorDocumentState> XmlShapeDocumentSource::RowOf(const XmlShapedConfigEntry& entry) const {
        const std::expected<Path, String> file = FindFileOf(entry);
        if (!file) {
            return std::nullopt;
        }
        if (entry.stem.empty()) {
            return MakeXmlShapeRow(_fileSystem, NameOf(entry), entry.projectFile, false, *file);
        }
        // The path as the disk spells it, which a client's text is compared with
        return MakeConfigFileDocument(_fileSystem, NameOf(entry), false, *file);
    }

    void XmlShapeDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        Vector<const XmlShapeDocument*> listed;
        for (const UniquePtr<XmlShapedConfigEntry>& entry : _registry.GetEntries()) {
            const String name = NameOf(*entry);
            if (const XmlShapeDocument* const open = FindOpen(name)) {
                out.push_back(open->GetInfo());
                listed.push_back(open);
            } else if (Optional<EditorDocumentState> row = RowOf(*entry)) {
                out.push_back(eastl::move(*row));
            }
        }
        // One whose file is gone since it was opened
        for (const UniquePtr<XmlShapeDocument>& document : _documents) {
            if (eastl::find(listed.begin(), listed.end(), document.get()) == listed.end()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    std::expected<ContentDocument*, ControlError> XmlShapeDocumentSource::Open(StringView path) {
        for (const UniquePtr<XmlShapeDocument>& document : _documents) {
            if (document->GetPath() == path) {
                return document.get();
            }
        }
        for (const UniquePtr<XmlShapedConfigEntry>& entry : _registry.GetEntries()) {
            const bool projectFile = entry->stem.empty();
            if (projectFile) {
                if (path != entry->projectFile) {
                    continue;
                }
            } else if (const Optional<EditorDocumentState> row = RowOf(*entry); !row || StringView(row->path) != path) {
                continue;
            }
            // A client's spelling is compared with the disk's: a file system that ignores case would take another one
            const std::expected<Path, String> file = FindFileOf(*entry);
            if (!file) {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("the file '{}' cannot be edited: {}", path, file.error())));
            }
            const XmlShapedConfigEntry& shaped = *entry;
            auto document = MakeUnique<XmlShapeDocument>(_fileSystem, shaped, NameOf(shaped), String(path), [this, &shaped]() { return FindFileOf(shaped); });
            if (auto read = document->Refresh(); !read) {
                return std::unexpected(eastl::move(read.error()));
            }
            _documents.push_back(eastl::move(document));
            return _documents.back().get();
        }
        return nullptr;
    }

    StringView XmlShapeDocumentSource::NoNewFileReason(const XmlShapedConfigEntry& entry) const {
        if (!entry.stem.empty() && !entry.newText.empty() && _configs) {
            return {};
        }
        return !entry.noNewReason.empty() ? entry.noNewReason : StringView("a hand-read file whose registration gives no text of a new one");
    }

    void XmlShapeDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        for (const UniquePtr<XmlShapedConfigEntry>& entry : _registry.GetEntries()) {
            NewContentKind kind{.path = entry->stem.empty() ? String(entry->projectFile) : ConfigPathOf(*entry),
                                .document = EditorDocumentKind::Config,
                                .asset = AssetKind::Config,
                                .taken = FindFileOf(*entry).has_value()};
            if (const StringView reason = NoNewFileReason(*entry); reason.empty()) {
                kind.create = NewContentWords::kConfig;
                kind.suggested = kind.path;
            } else {
                kind.reason = String(reason);
            }
            out.push_back(std::move(kind));
        }
    }

    std::expected<ContentDocument*, ControlError> XmlShapeDocumentSource::Create(const NewContentRequest& request) {
        if (request.create != NewContentWords::kConfig) {
            return nullptr;
        }
        const StringView path = request.path;
        for (const UniquePtr<XmlShapedConfigEntry>& entry : _registry.GetEntries()) {
            if (entry->stem.empty() ? path != entry->projectFile : path != StringView(ConfigPathOf(*entry))) {
                continue;
            }
            if (const StringView reason = NoNewFileReason(*entry); !reason.empty()) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' is not made by 'create': {}", path, reason)));
            }
            ConfigManager* const configs = _configs();
            if (configs == nullptr) {
                return nullptr;
            }
            // A config is found by its stem, whichever folder holds it, and an open document outlives its file
            if (FindOpen(NameOf(*entry)) != nullptr || configs->HasConfig(entry->stem) || _fileSystem.Exists(path)) {
                return RefuseTakenPath(path);
            }
            if (!configs->CreateConfig(PoolString::Intern(entry->stem), entry->newText)) {
                return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("'{}' cannot be written: the log says why", path)));
            }
            return Open(path);
        }
        return nullptr;
    }

    ContentDocument* XmlShapeDocumentSource::Find(StringView id) {
        const Optional<StringView> name = DocumentIdName(EditorDocumentKind::Config, id);
        return name ? FindOpen(*name) : nullptr;
    }

    void XmlShapeDocumentSource::AppendUnsaved(Vector<EditorDocumentState>& out) const {
        for (const UniquePtr<XmlShapeDocument>& document : _documents) {
            if (document->HasUnsavedEdits()) {
                out.push_back(document->GetInfo());
            }
        }
    }

    XmlShapeDocument* XmlShapeDocumentSource::FindOpen(StringView name) const {
        const auto found = eastl::find_if(_documents.begin(), _documents.end(), [name](const UniquePtr<XmlShapeDocument>& document) { return document->GetName() == name; });
        return found != _documents.end() ? found->get() : nullptr;
    }

}  // namespace BECore
