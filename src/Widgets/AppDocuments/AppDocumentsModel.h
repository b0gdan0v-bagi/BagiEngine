#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/AppDocuments/IAppDocument.h>
#include <Widgets/PanelAssets/IPanelModel.h>

namespace BECore {

    /// A kind of document that can be made
    struct AppDocumentKindRow {
        BE_CLASS(AppDocumentKindRow)

        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD String title;
    };

    /// A document that can be opened
    struct AppDocumentRow {
        BE_CLASS(AppDocumentRow)

        /// `kind/name`, the argument of `document.open`
        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String name;
    };

    /**
     * @brief What `AppDocumentsPanel.xml` binds to: the Documents dialog, the question about unsaved changes and the refused save
     *
     * The input writes `newName` at every change. Every other field is the model's.
     */
    struct AppDocumentsView {
        BE_CLASS(AppDocumentsView)

        /// The `open` of the Documents popup
        BE_REFLECT_FIELD bool browseOpen = false;
        /// What `document.new` calls the document
        BE_REFLECT_FIELD String newName;
        BE_REFLECT_FIELD Vector<AppDocumentKindRow> kinds;
        BE_REFLECT_FIELD bool hasKinds = false;
        BE_REFLECT_FIELD Vector<AppDocumentRow> rows;
        BE_REFLECT_FIELD bool hasRows = false;
        /// The sentence of the last request the dialog was refused
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD bool hasError = false;
        /// The `open` of the popup about unsaved changes
        BE_REFLECT_FIELD bool confirmOpen = false;
        BE_REFLECT_FIELD String confirmText;
        /// Why the Save of that popup failed
        BE_REFLECT_FIELD String confirmError;
        BE_REFLECT_FIELD bool hasConfirmError = false;
        /// The `open` of the popup about a save that a change on disk refused
        BE_REFLECT_FIELD bool saveRefusedOpen = false;
        BE_REFLECT_FIELD String saveRefusedMessage;
    };

    /**
     * @brief The `document.*` commands and those of the kinds over `AppDocuments`, and `edit.undo` / `edit.redo` while its open document is the undo target
     *
     * A refusal is the sentence of the dialog that is up, else a toast; either way a warning in the log. The dialog lists what there is when it
     * opens.
     */
    class AppDocumentsModel : public IPanelModel {
        BE_CLASS(AppDocumentsModel)
    public:
        [[nodiscard]] TypedRef GetObject() override;
        void Initialize() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        [[nodiscard]] const AppDocumentsView& GetView() const {
            return _view;
        }
        [[nodiscard]] AppDocumentsView& GetView() {
            return _view;
        }

    private:
        /// Lists the kinds and the names there are; only those of @p only when it is given
        void Browse(const IAppDocument* only = nullptr);
        /// @p argument is the kind
        void RequestNew(StringView argument);
        /// @p argument is `kind/name`
        void RequestOpen(StringView argument);
        /// Closes the dialog after a New or Open that went through, else says why
        void FinishRequest(const AppDocumentResult& result);
        void Report(const AppDocumentResult& result);
        /// Report, but a save refused for a change on disk opens its popup, in place of the question when that asked for the save
        void ReportSave(const AppDocumentResult& result);
        /// `document.reload` or, with @p overDisk, `document.saveOverDisk`
        void AnswerRefusedSave(bool overDisk);
        /// Shows the question while `AppDocuments` waits for an answer, which also a panel's Close button can cause
        void SyncQuestion();

        AppDocumentsView _view;
    };

}  // namespace BECore
