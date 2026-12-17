#include "ContentDocuments.h"

#include <BECore/Control/ControlProperty.h>
#include <EASTL/algorithm.h>

namespace BECore {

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

    ContentDocument* ContentDocuments::Find(StringView id) {
        for (ContentDocumentSource* const source : _sources) {
            if (ContentDocument* const document = source->Find(id)) {
                return document;
            }
        }
        return nullptr;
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
