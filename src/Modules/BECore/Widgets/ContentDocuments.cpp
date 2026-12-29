#include "ContentDocuments.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxNewNameBytes = 64;

        bool IsNewName(StringView name) {
            // A device name is refused on every system: a file of that name cannot be checked out on Windows
            return !name.empty() && name.size() <= kMaxNewNameBytes && eastl::all_of(name.begin(), name.end(), AsciiText::IsNameCharacter) && !PathIsDeviceName(name);
        }

        /// The row of a kind of asset that is no document; none for a kind a source answers for
        Optional<NewContentKind> RowOfAssetKind(AssetKind kind) {
            const auto made = [kind](StringView path, StringView reason) { return Optional<NewContentKind>(NewContentKind{.path = String(path), .reason = String(reason), .asset = kind}); };
            // No default: a new kind is a -Wswitch warning here
            switch (kind) {
                case AssetKind::None:
                case AssetKind::Scene:
                case AssetKind::Node:
                case AssetKind::UiDocument:
                case AssetKind::Config:
                case AssetKind::Material:
                    return std::nullopt;
                case AssetKind::Texture:
                    return made("assets/[<folder>/]<name>.png", "a picture is a binary file: asset_make draws a new one, asset_import copies one in");
                case AssetKind::Sound:
                    return made("assets/[<folder>/]<name>.wav", "a sound is a binary file: asset_make makes a new one, asset_import copies one in");
                case AssetKind::Font:
                    return made("assets/[<folder>/]<name>.ttf", "a font is a binary file made outside the engine: asset_import copies one in");
                case AssetKind::Model:
                    return made("assets/[<folder>/]<name>.glb", "a model is a binary file made outside the engine: asset_import copies one in");
                case AssetKind::Other:
                    return made("assets/[<folder>/]<name>", "a binary or unknown file is made by its own tool");
                case AssetKind::HeightMap:
                    return made("assets/[<folder>/]<name>.r16", "a height map is a binary file: asset_make makes a flat one (kind heightmap), asset_import copies one in");
            }
            return std::nullopt;
        }

        /// The row of a kind of document that has no source; none for one that has
        Optional<NewContentKind> RowOfDocumentKind(EditorDocumentKind kind) {
            // No default: a new kind is a -Wswitch warning here
            switch (kind) {
                case EditorDocumentKind::Scene:
                case EditorDocumentKind::NodeFile:
                case EditorDocumentKind::Config:
                case EditorDocumentKind::Library:
                case EditorDocumentKind::UIDocument:
                case EditorDocumentKind::Material:
                    return std::nullopt;
                case EditorDocumentKind::AppDocument:
                    return Optional<NewContentKind>(
                        NewContentKind{.path = "<a file of the app's own kind>", .reason = "an app's document is made by the command of its kind: editor_command '<kind>.new'", .document = kind});
            }
            return std::nullopt;
        }

    }  // namespace

    String NewFilePlace::Pattern() const {
        return Format("{}{}<name>{}", folder, subfolders ? StringView("[<folder>/]") : StringView(), suffix);
    }

    std::expected<void, ControlError> CheckNewDocumentPath(StringView word, const NewFilePlace& place, StringView path) {
        bool fits = path.size() > place.folder.size() + place.suffix.size() && path.starts_with(place.folder) && path.ends_with(place.suffix);
        if (fits) {
            StringView names = path.substr(place.folder.size(), path.size() - place.folder.size() - place.suffix.size());
            for (size_t slash = names.find('/'); place.subfolders && slash != StringView::npos; slash = names.find('/')) {
                fits = fits && IsNewName(names.substr(0, slash));
                names.remove_prefix(slash + 1);
            }
            fits = fits && IsNewName(names);
        }
        if (!fits) {
            return std::unexpected(MakeControlError(
                ControlErrors::kInvalidParams,
                Format("create '{}' takes a path '{}', names of up to {} characters A-Z a-z 0-9 _ -, none a Windows device name such as con or com1", word, place.Pattern(), kMaxNewNameBytes)));
        }
        return {};
    }

    std::unexpected<ControlError> RefuseTakenPath(StringView path) {
        return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' is there already: doc_open it without 'create'", path)));
    }

    std::expected<void, ControlError> RequirePathAddress(const ContentAddress& address) {
        if (address.node || address.component || address.index != 0) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "this document is addressed by 'path' alone: it takes no 'node', 'component' or 'index'"));
        }
        return {};
    }

    std::expected<bool, ControlError> ContentDocument::Put(const ContentAddress& /*address*/, JsonView /*value*/) {
        return std::unexpected(
            MakeControlError(ControlErrors::kNotEditable, Format("a '{}' document takes no doc_put: write a leaf with doc_set", EditorDocumentKindName(GetInfo().kind).ToStringView())));
    }

    std::expected<ListEditResult, ControlError> ContentDocument::ListInsert(const ContentAddress& /*address*/, Optional<size_t> /*at*/, StringView /*type*/, Optional<JsonView> /*element*/) {
        return std::unexpected(MakeControlError(
            ControlErrors::kNotEditable, Format("a '{}' document takes no doc_list_insert: its lists are not edited through the doc methods", EditorDocumentKindName(GetInfo().kind).ToStringView())));
    }

    std::expected<ListEditResult, ControlError> ContentDocument::ListRemove(const ContentAddress& /*address*/, size_t /*at*/) {
        return std::unexpected(MakeControlError(
            ControlErrors::kNotEditable, Format("a '{}' document takes no doc_list_remove: its lists are not edited through the doc methods", EditorDocumentKindName(GetInfo().kind).ToStringView())));
    }

    std::expected<void, ControlError> ContentDocument::Validate(const ContentCheckSources& /*sources*/, ContentFindings& /*findings*/) {
        return std::unexpected(
            MakeControlError(ContentDocumentErrors::kUnsupportedKind, Format("the '{}' documents are not checked by content_validate", EditorDocumentKindName(GetInfo().kind).ToStringView())));
    }

    std::expected<CommandHistory*, ControlError> ContentDocument::GetHistory() {
        return nullptr;
    }

    std::expected<EditResult, ControlError> ContentDocument::JumpTo(size_t /*position*/) {
        return EditResult::NothingToDo;
    }

    std::expected<void, ControlError> ContentDocument::WriteValue(const ContentAddress& address, JsonWriter& writer) {
        const std::expected<PropertyValue, ControlError> value = Get(address);
        if (!value) {
            return std::unexpected(value.error());
        }
        WritePropertyValue(writer, *value);
        return {};
    }

    std::expected<ContentDocument*, ControlError> ContentDocumentSource::Create(const NewContentRequest& /*request*/) {
        return nullptr;
    }

    bool ContentDocumentSource::Close(StringView /*id*/) {
        return false;
    }

    EditorDocuments::Saver SaverOf(ContentDocumentSource& source, EditorDocuments& documents) {
        return [&source, &documents](StringView id) {
            ContentDocument* const document = source.Find(id);
            if (document == nullptr) {
                return;
            }
            if (const auto saved = document->Save(); !saved) {
                LOG_WARNING("Editor: {} not saved: {}", id, saved.error().message);
            } else if (document->LastSaveLostEdits()) {
                documents.ReportLost(id);
            }
        };
    }

    ContentDocumentsHandle::~ContentDocumentsHandle() {
        Reset();
    }

    ContentDocumentsHandle::ContentDocumentsHandle(ContentDocumentsHandle&& other) noexcept : _owner(eastl::exchange(other._owner, nullptr)), _source(eastl::exchange(other._source, nullptr)) {}

    ContentDocumentsHandle& ContentDocumentsHandle::operator=(ContentDocumentsHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _owner = eastl::exchange(other._owner, nullptr);
            _source = eastl::exchange(other._source, nullptr);
        }
        return *this;
    }

    void ContentDocumentsHandle::Reset() {
        if (_owner != nullptr) {
            _owner->Remove(*_source);
            _owner = nullptr;
            _source = nullptr;
        }
    }

    ContentDocumentsHandle ContentDocuments::Add(ContentDocumentSource& source) {
        _sources.push_back(&source);
        return ContentDocumentsHandle(*this, source);
    }

    bool ContentDocuments::Supports(EditorDocumentKind kind) const {
        return eastl::any_of(_sources.begin(), _sources.end(), [kind](const ContentDocumentSource* source) { return source->GetKind() == kind; });
    }

    void ContentDocuments::AppendFiles(Optional<EditorDocumentKind> kind, Vector<EditorDocumentState>& out) {
        for (ContentDocumentSource* const source : _sources) {
            if (!kind || source->GetKind() == *kind) {
                source->AppendFiles(out);
            }
        }
    }

    std::expected<ContentDocument*, ControlError> ContentDocuments::Open(StringView path) {
        for (ContentDocumentSource* const source : _sources) {
            std::expected<ContentDocument*, ControlError> opened = source->Open(path);
            if (!opened || *opened != nullptr) {
                return opened;
            }
        }
        return nullptr;
    }

    void ContentDocuments::AppendNewKinds(Vector<NewContentKind>& out) {
        for (ContentDocumentSource* const source : _sources) {
            source->AppendNewKinds(out);
        }
        for (const AssetKind kind : EnumUtils<AssetKind>::Values()) {
            if (Optional<NewContentKind> row = RowOfAssetKind(kind)) {
                out.push_back(std::move(*row));
            }
        }
        for (const EditorDocumentKind kind : EnumUtils<EditorDocumentKind>::Values()) {
            if (Optional<NewContentKind> row = RowOfDocumentKind(kind)) {
                out.push_back(std::move(*row));
            }
        }
    }

    std::expected<ContentDocument*, ControlError> ContentDocuments::Create(const NewContentRequest& request) {
        for (ContentDocumentSource* const source : _sources) {
            std::expected<ContentDocument*, ControlError> made = source->Create(request);
            if (!made || *made != nullptr) {
                return made;
            }
        }
        return nullptr;
    }

    ContentDocument* ContentDocuments::Find(StringView id) {
        for (ContentDocumentSource* const source : _sources) {
            if (ContentDocument* const document = source->Find(id)) {
                return document;
            }
        }
        return nullptr;
    }

    void ContentDocuments::NoteClientDocument(StringView id) {
        auto* const known = eastl::find_if(_clientDocuments.begin(), _clientDocuments.end(), [id](const String& document) { return StringView(document) == id; });
        if (known != _clientDocuments.end()) {
            eastl::rotate(known, known + 1, _clientDocuments.end());
            return;
        }
        if (_clientDocuments.size() == kMaxClientDocuments) {
            _clientDocuments.erase(_clientDocuments.begin());
        }
        _clientDocuments.emplace_back(id.data(), id.size());
    }

    bool ContentDocuments::Close(StringView id) {
        return eastl::any_of(_sources.begin(), _sources.end(), [id](ContentDocumentSource* source) { return source->Close(id); });
    }

    void ContentDocuments::Remove(const ContentDocumentSource& source) {
        const auto found = eastl::find(_sources.begin(), _sources.end(), &source);
        if (found != _sources.end()) {
            _sources.erase(found);
        }
    }

}  // namespace BECore
