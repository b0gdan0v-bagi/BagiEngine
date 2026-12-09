#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class SpriteLibraryPanelModel;
    struct SpriteEntry;

    /// The `<name>` of the one document and `editor_state` row of the sprite library (`library:sprites`)
    inline constexpr StringView kSpriteLibraryDocumentName = "sprites";

    /**
     * @brief The sprite library as a document of the `doc_*` methods (`.claude/rules/control-document-api.md`, "The sprite library")
     *
     * It edits the library of its model, which holds the unsaved flag and saves. A client's write is one step of the history here, which joins no other.
     * The panel's edits are in no history, so the model drops the steps at one (`ForgetSteps`). A step applies only to the entry as the step left it, so an
     * undo or a redo never overwrites a change made by another writer of the library: the step is dropped (`EditResult::StepDropped`).
     */
    class SpriteLibraryDocument final : public ContentDocument {
    public:
        /// Over @p model, which outlives the document
        explicit SpriteLibraryDocument(SpriteLibraryPanelModel& model) : _model(model) {}

        [[nodiscard]] EditorDocumentState GetInfo() const override;
        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override;
        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override;
        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override;
        [[nodiscard]] std::expected<Vector<String>, ControlError> Save() override;

        [[nodiscard]] std::expected<CommandHistory*, ControlError> GetHistory() override {
            return &_history;
        }

        [[nodiscard]] std::expected<EditResult, ControlError> JumpTo(size_t position) override;

        /// The steps held, to read
        [[nodiscard]] const CommandHistory& GetSteps() const {
            return _history;
        }

        /// The library as it is now is the one in the file
        void MarkSaved() {
            _history.MarkSaved();
        }

        void ForgetSteps() {
            _history.Clear();
        }

    private:
        [[nodiscard]] bool Apply(IEditCommand& command, EditSide side);
        /// The picture of a new path may be loadable although an earlier load of it failed
        void NoteTextureChange(const SpriteEntry& before, const SpriteEntry& after);

        SpriteLibraryPanelModel& _model;
        CommandHistory _history;
    };

    /// The one document of the sprite library, open as long as its model lives; `Open` takes the virtual path of its row
    class SpriteLibraryDocumentSource final : public ContentDocumentSource {
    public:
        explicit SpriteLibraryDocumentSource(SpriteLibraryPanelModel& model) : _document(model) {}

        [[nodiscard]] EditorDocumentKind GetKind() const override {
            return EditorDocumentKind::Library;
        }

        void AppendFiles(Vector<EditorDocumentState>& out) override;
        [[nodiscard]] std::expected<ContentDocument*, ControlError> Open(StringView path) override;
        [[nodiscard]] ContentDocument* Find(StringView id) override;

        [[nodiscard]] SpriteLibraryDocument& GetDocument() {
            return _document;
        }

        [[nodiscard]] const SpriteLibraryDocument& GetDocument() const {
            return _document;
        }

    private:
        SpriteLibraryDocument _document;
    };

}  // namespace BECore
