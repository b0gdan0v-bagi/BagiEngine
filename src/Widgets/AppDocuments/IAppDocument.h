#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <expected>

namespace BECore {

    class IAppDocumentTool;
    class IControlJobKind;

    /// Success, or the sentence the person is shown
    using AppDocumentResult = std::expected<void, String>;

    /// A command a kind of document declares; the editor runs it as `<kind>.<name>`
    struct AppDocumentCommand {
        /// `[a-z][a-zA-Z0-9_]*`; `new` and `open` are the editor's
        String name;
        /// What a person reads after the kind's title
        String title;
        /// What the argument means, as `editor_commands` says it; empty: the command takes none
        String argument;
        /// Called only while a document of the kind is open. @p argument is empty when the palette, or a button with none, ran it
        MoveOnlyFunction<AppDocumentResult(StringView argument)> run;
        /**
         * @brief The operation `run` starts and an agent follows as a job (`.claude/rules/control-jobs-api.md`); null: the command is done when `run` returns.
         *
         * The document owns it, so it lives as long as the document. `run` moves `GetOperation` before it returns when it started one, and not when it refused.
         * It answers from its own truth after `Close`, `New` and `Open` too. An operation that advances per frame holds a frame token (`FrameDemand::Hold`), else
         * an idle editor stops it
         */
        IControlJobKind* job = nullptr;
    };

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

        /// Adds the commands of the kind; asked once, when the document is added
        virtual void DeclareCommands(Vector<AppDocumentCommand>& /*commands*/) {}

        /// The config names of the panel assets that open with a document of this kind and close with it
        [[nodiscard]] virtual Span<const StringView> GetPanelAssets() const {
            return {};
        }

        /// What gets the Viewport's pointer while this document is open; null: the Viewport stays the scene's. The same one for the life of the document
        [[nodiscard]] virtual IAppDocumentTool* GetViewportTool() {
            return nullptr;
        }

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

        /// Every file `Save` writes, as virtual paths: one that changed on disk since the open, New or save refuses the next save. A document of
        /// several files overrides it
        [[nodiscard]] virtual Vector<String> GetDocumentFiles() const;

        /// Whether it may be edited now; the app asks before every edit, and `JumpTo` answers `NothingToDo` without it
        [[nodiscard]] bool TakesSteps() const final;
    };

}  // namespace BECore
