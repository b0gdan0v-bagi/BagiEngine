#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/IAppDocument.h>
#include <cstdint>

namespace BECore {

    CORE_ENUM(AppDocumentRequest, uint8_t, None, New, Open, Close)

    /**
     * @brief The documents of the apps, and the one of them that is open in the editor
     *
     * It outlives the widgets, so a mode switch keeps the open document, its history and its `editor_state` row; it lets them go at
     * `ApplicationCleanUpEvent`. A request that would throw away unsaved changes waits (`HasQuestion`) for `AnswerSave`, `AnswerDiscard` or
     * `AnswerCancel`. Main thread only.
     */
    class AppDocuments : public Singleton<AppDocuments>, public SubscriptionHolder {
    public:
        AppDocuments();
        ~AppDocuments() override = default;

        /// False, with one error line, for a kind that is malformed, taken or the prefix of an engine command
        bool Add(IntrusivePtr<IAppDocument> document);

        /// Adds one document of every registered class; the first call only
        void Discover();

        [[nodiscard]] Span<const IntrusivePtr<IAppDocument>> GetDocuments() const {
            return {_documents.data(), _documents.size()};
        }

        /// Null for a kind nobody added. Never interns: the text may come from a client
        [[nodiscard]] IAppDocument* Find(StringView kind) const;

        /// The first document that is a @p TDocument, or null
        template <typename TDocument>
        [[nodiscard]] TDocument* Find() const {
            for (const IntrusivePtr<IAppDocument>& document : _documents) {
                if (TDocument* const typed = dynamic_cast<TDocument*>(document.Get())) {
                    return typed;
                }
            }
            return nullptr;
        }

        /// The document that is open, or null
        [[nodiscard]] IAppDocument* GetActive() const {
            return _active;
        }

        /// A new document of @p document's kind called @p name. A success can also mean that it waits for an answer
        AppDocumentResult RequestNew(IAppDocument& document, StringView name);
        AppDocumentResult RequestOpen(IAppDocument& document, StringView name);
        AppDocumentResult RequestClose();

        [[nodiscard]] bool HasQuestion() const {
            return _pending.request != AppDocumentRequest::None;
        }

        /// Saves the open document and goes on with what waited; a failed Save keeps the question
        AppDocumentResult AnswerSave();
        /// Goes on without saving. A New or Open that fails leaves the open document as it was
        AppDocumentResult AnswerDiscard();
        void AnswerCancel();

        /// Saves the open document; nothing without one
        AppDocumentResult Save();

        /// Undoes or redoes one step of the open document; `NothingToDo` unless it is the undo target and takes steps
        EditResult Step(bool redo);

    private:
        struct Pending {
            AppDocumentRequest request = AppDocumentRequest::None;
            IAppDocument* document = nullptr;  // null for Close
            String name;
        };

        AppDocumentResult Request(AppDocumentRequest request, IAppDocument* document, StringView name);
        AppDocumentResult Perform(const Pending& pending);
        AppDocumentResult PerformPending();
        void CloseActive();
        void AppendRow(Vector<EditorDocumentState>& out) const;
        void OnApplicationCleanUp();

        Vector<IntrusivePtr<IAppDocument>> _documents;
        IAppDocument* _active = nullptr;
        Pending _pending;
        bool _discovered = false;
        EditorDocumentsHandle _rows;  // last: its source reads the members above
    };

}  // namespace BECore
