#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>

namespace BECore {

    // The reflected answers of the `doc_*` methods; the texts are views into states the handler holds while it writes the answer

    /// A row of `doc_list`, and the answer of `doc_open`; `kind` is lower camel case
    struct DocumentRowAnswer {
        BE_CLASS(DocumentRowAnswer)

        BE_REFLECT_FIELD bool dirty = false;
        BE_REFLECT_FIELD TextView file;
        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD PoolString kind;
        BE_REFLECT_FIELD TextView name;
        /// Whether `doc_get` and the other methods that take a document reach it now
        BE_REFLECT_FIELD bool open = false;
        BE_REFLECT_FIELD TextView path;
        /// `game` for the product's content, `editor` for the editor's own files (`IsEditorOwnedDocument`)
        BE_REFLECT_FIELD PoolString scope;
    };

    /// `doc_list`
    struct DocumentListAnswer {
        BE_CLASS(DocumentListAnswer)

        BE_REFLECT_FIELD ArenaVector<DocumentRowAnswer> documents;
    };

    /// `doc_save`
    struct DocumentSaveAnswer {
        BE_CLASS(DocumentSaveAnswer)

        BE_REFLECT_FIELD TextView document;
        /// The real file of the document after the save: the content overlay's when one is set
        BE_REFLECT_FIELD TextView file;
        /// What the writer could not keep as it was, a line each
        BE_REFLECT_FIELD Vector<String> notes;
        /// False when the file lives only as long as the program does
        BE_REFLECT_FIELD bool persistent = true;
        /// Only for a config the program reads at its start (DocumentStartSettings.h)
        BE_REFLECT_FIELD Optional<TextView> warning;
    };

}  // namespace BECore
