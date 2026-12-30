#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/algorithm.h>
#include <expected>

namespace BECore {

    /// The file of @p files that @p path spells exactly as the disk does: a client's text is compared, since a file system that ignores case would take another spelling
    [[nodiscard]] inline Optional<PoolString> FindListedFile(const Vector<PoolString>& files, StringView path) {
        const auto found = eastl::find_if(files.begin(), files.end(), [path](PoolString file) { return file.ToStringView() == path; });
        return found != files.end() ? Optional<PoolString>(*found) : std::nullopt;
    }

    /**
     * @brief The open documents of a ContentDocumentSource, in the order they were opened
     *
     * A document stays, with its edits, until Close() or as long as the list; a pointer to it is good while it is listed.
     * TDocument has `Refresh()`, `HasUnsavedEdits()` and `GetInfo()` as XmlFileDocument does, and may be incomplete where the list is only declared.
     */
    template <typename TDocument>
    class OpenDocumentList {
    public:
        /// What names a document among those of its source; the view lasts as long as the document
        using KeyFunction = StringView (*)(const TDocument&);

        explicit OpenDocumentList(KeyFunction keyOf) : _keyOf(keyOf) {}

        /// The open document of the key @p key, or null
        [[nodiscard]] TDocument* Find(StringView key) const {
            return FindIf([this, key](const TDocument& document) { return _keyOf(document) == key; });
        }

        /// The first open document @p predicate takes, or null
        template <typename TPredicate>
        [[nodiscard]] TDocument* FindIf(TPredicate predicate) const {
            const auto found = eastl::find_if(_documents.begin(), _documents.end(), [&predicate](const UniquePtr<TDocument>& document) { return predicate(*document); });
            return found != _documents.end() ? found->get() : nullptr;
        }

        /// Reads @p document and keeps it; one that refuses the read is destroyed and its error answered
        [[nodiscard]] std::expected<TDocument*, ControlError> Add(UniquePtr<TDocument> document) {
            if (auto read = document->Refresh(); !read) {
                return std::unexpected(std::move(read.error()));
            }
            _documents.push_back(std::move(document));
            return _documents.back().get();
        }

        /// Destroys the document of @p key when it has no unsaved edits; false for none open and for one with edits
        [[nodiscard]] bool Close(StringView key) {
            const auto found = eastl::find_if(_documents.begin(), _documents.end(), [this, key](const UniquePtr<TDocument>& document) { return _keyOf(*document) == key; });
            if (found == _documents.end() || (*found)->HasUnsavedEdits()) {
                return false;
            }
            _documents.erase(found);
            return true;
        }

        /// Appends the row of every document with unsaved edits
        void AppendUnsaved(Vector<EditorDocumentState>& out) const {
            for (const UniquePtr<TDocument>& document : _documents) {
                if (document->HasUnsavedEdits()) {
                    out.push_back(document->GetInfo());
                }
            }
        }

        /// Appends the rows of the documents not among @p listed, the ones a source's listing of files gave a row to: the file of another is gone since it was opened
        void AppendUnlisted(const Vector<const TDocument*>& listed, Vector<EditorDocumentState>& out) const {
            for (const UniquePtr<TDocument>& document : _documents) {
                if (eastl::find(listed.begin(), listed.end(), document.get()) == listed.end()) {
                    out.push_back(document->GetInfo());
                }
            }
        }

    private:
        KeyFunction _keyOf;
        Vector<UniquePtr<TDocument>> _documents;
    };

}  // namespace BECore
