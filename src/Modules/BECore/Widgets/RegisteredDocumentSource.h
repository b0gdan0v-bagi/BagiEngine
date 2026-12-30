#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocuments.h>

namespace BECore {

    /**
     * @brief A document source together with its registrations: in a ContentDocuments, and in an EditorDocuments for the rows and the saver of its unsaved documents
     *
     * For a source whose documents no panel reports; it has `AppendUnsaved(out) const` besides ContentDocumentSource. Both registries outlive it.
     */
    template <typename TSource>
    class RegisteredDocumentSource {
    public:
        RegisteredDocumentSource(UniquePtr<TSource> source, ContentDocuments& contentDocuments, EditorDocuments& editorDocuments)
            : _source(std::move(source)), _contentHandle(contentDocuments.Add(*_source)),
              _rowsHandle(editorDocuments.Add([rows = _source.get()](Vector<EditorDocumentState>& out) { rows->AppendUnsaved(out); }, SaverOf(*_source, editorDocuments))) {}

        [[nodiscard]] TSource* operator->() const {
            return _source.get();
        }

    private:
        // The handles after their source, so that they go before it
        UniquePtr<TSource> _source;
        ContentDocumentsHandle _contentHandle;
        EditorDocumentsHandle _rowsHandle;
    };

}  // namespace BECore
