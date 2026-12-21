#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <expected>

namespace BECore {

    /// Success, or the sentence the person is shown
    using AppDocumentResult = std::expected<void, String>;

    /**
     * @brief A document of an app that the editor opens, saves and undoes: what an app derives from
     *
     * A derived class with `BE_CLASS` is found by `AppDocuments::Discover`; it lives for the whole run, while no app does, so it must not reach for the
     * active app. The contract: `CLAUDE.md` of this folder. Main thread only.
     */
    class IAppDocument : public RefCounted, public IUndoTarget {
        BE_CLASS(IAppDocument, FACTORY_BASE)
    public:
        IAppDocument() = default;
        ~IAppDocument() override = default;

        /// `[a-z][a-z0-9_]*`, unique among the documents: the prefix of its commands and the first part of its row's name. Never changes
        [[nodiscard]] virtual PoolString GetKind() const = 0;

        /// What a person calls a document of this kind
        [[nodiscard]] virtual StringView GetTitle() const = 0;

        /// The names there are to open
        [[nodiscard]] virtual Vector<String> ListNames() const = 0;

        /// Makes a new document called @p name in place of the open one, with an empty history. A failure changes nothing
        [[nodiscard]] virtual AppDocumentResult New(StringView name) = 0;

        /// Reads the document called @p name in place of the open one, with an empty history. A failure changes nothing
        [[nodiscard]] virtual AppDocumentResult Open(StringView name) = 0;

        /// Writes the open document and marks the saved point of its history
        [[nodiscard]] virtual AppDocumentResult Save() = 0;

        /// Drops the open document and its history, unsaved changes included
        virtual void Close() = 0;

        [[nodiscard]] virtual bool IsDirty() const;

        /// The virtual path `Save` writes, empty with nothing open. It lives until the document changes
        [[nodiscard]] virtual StringView GetDocumentPath() const = 0;

        /// Whether it may be edited now; the app asks before every edit, and `JumpTo` answers `NothingToDo` without it
        [[nodiscard]] bool TakesSteps() const final;
    };

}  // namespace BECore
