#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    class SpriteLibraryPanelModel;
    struct SpriteChange;
    struct SpriteEntry;

    /// The `<name>` of the one document and `editor_state` row of the sprite library (`library:sprites`)
    inline constexpr StringView kSpriteLibraryDocumentName = "sprites";

    /**
     * @brief The sprite library as a document of the `doc_*` methods (`.claude/rules/control-document-api.md`, "The sprite library")
     *
     * It edits the library of its model, which holds the unsaved flag and saves. A client's write is one step of the history here, which joins no other, and
     * so is a person's drag of a rect on the panel's preview (`RecordDrag`). The panel's other edits are in no history, so the model drops the steps at one
     * (`ForgetSteps`). A step applies only to the entry as the step left it, so an
     * undo or a redo never overwrites a change made by another writer of the library: the step is dropped (`EditResult::StepDropped`). An added or a removed sprite
     * is one step too: an undo of an add takes the sprite out only while it is exactly as the step left it, and an undo of a removal puts it back at its position,
     * or at the end when the list is shorter now.
     */
    class SpriteLibraryDocument final : public ContentDocument {
    public:
        /// Over @p model, which outlives the document
        explicit SpriteLibraryDocument(SpriteLibraryPanelModel& model) : _model(model) {}

        [[nodiscard]] EditorDocumentState GetInfo() const override;
        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override;
        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override;
        [[nodiscard]] std::expected<bool, ControlError> Put(const ContentAddress& address, JsonView value) override;
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) override;
        [[nodiscard]] std::expected<ListEditResult, ControlError> ListRemove(const ContentAddress& address, size_t at) override;
        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override;
        [[nodiscard]] std::expected<Vector<String>, ControlError> Save() override;

        [[nodiscard]] std::expected<CommandHistory*, ControlError> GetHistory() override {
            return &_history;
        }

        [[nodiscard]] CommandHistory* PeekSteps() override {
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

        /// The step of a drag the model has written into the library already; it has no author
        void RecordDrag(SpriteChange change);

    private:
        [[nodiscard]] bool Apply(IEditCommand& command, EditSide side);
        /// The step of a list edit on one side; the list is changed only when the entry can go in or is still exactly as the step left it
        [[nodiscard]] bool ApplyListEdit(bool inserted, const SpriteEntry& entry, size_t at, EditSide side);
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
        void AppendNewKinds(Vector<NewContentKind>& out) override;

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
