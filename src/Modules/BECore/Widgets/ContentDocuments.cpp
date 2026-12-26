#include "ContentDocuments.h"

#include <BECore/Control/ControlProperty.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxNewNameBytes = 64;
        constexpr StringView kConfigFolder = "config/";
        constexpr StringView kAssetsFolder = "assets/";
        constexpr StringView kConfigSuffix = ".xml";
        constexpr StringView kScreenSuffix = ".ui.xml";

        bool IsNewName(StringView name) {
            return !name.empty() && name.size() <= kMaxNewNameBytes && eastl::all_of(name.begin(), name.end(), [](char symbol) {
                return (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') || (symbol >= '0' && symbol <= '9') || symbol == '_' || symbol == '-';
            });
        }

    }  // namespace

    StringView NewDocumentKindName(NewDocumentKind kind) {
        // No default: a new kind is a -Wswitch warning here
        switch (kind) {
            case NewDocumentKind::Bindings:
                return "bindings";
            case NewDocumentKind::Screen:
                return "screen";
            case NewDocumentKind::Config:
                return "config";
        }
        return {};
    }

    std::expected<void, ControlError> CheckNewDocumentPath(NewDocumentKind kind, StringView path) {
        const bool screen = kind == NewDocumentKind::Screen;
        const StringView folder = screen ? kAssetsFolder : kConfigFolder;
        const StringView suffix = screen ? kScreenSuffix : kConfigSuffix;
        bool fits = path.size() > folder.size() + suffix.size() && path.starts_with(folder) && path.ends_with(suffix);
        if (fits) {
            StringView names = path.substr(folder.size(), path.size() - folder.size() - suffix.size());
            // A config is found by its file name, so it takes no folder of its own
            for (size_t slash = names.find('/'); screen && slash != StringView::npos; slash = names.find('/')) {
                fits = fits && IsNewName(names.substr(0, slash));
                names.remove_prefix(slash + 1);
            }
            fits = fits && IsNewName(names);
        }
        if (!fits) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("create '{}' takes a path '{}{}', names of up to {} characters A-Z a-z 0-9 _ -", NewDocumentKindName(kind),
                                                                                          folder, screen ? StringView("[<folder>/]<name>.ui.xml") : StringView("<name>.xml"), kMaxNewNameBytes)));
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

    std::expected<ContentDocument*, ControlError> ContentDocumentSource::Create(NewDocumentKind /*kind*/, StringView /*path*/) {
        return nullptr;
    }

    bool ContentDocumentSource::Close(StringView /*id*/) {
        return false;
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

    std::expected<ContentDocument*, ControlError> ContentDocuments::Create(NewDocumentKind kind, StringView path) {
        for (ContentDocumentSource* const source : _sources) {
            std::expected<ContentDocument*, ControlError> made = source->Create(kind, path);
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
