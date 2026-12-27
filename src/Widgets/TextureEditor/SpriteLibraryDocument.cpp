#include "SpriteLibraryDocument.h"

#include <BECore/Widgets/EditorDocumentRows.h>
#include <Widgets/TextureEditor/SpriteLibraryDocumentAccess.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>

namespace BECore {

    namespace {

        CORE_ENUM(SpriteEditKind, uint8_t, Replaced, Inserted, Removed)

        /// A client's write or a drag of the panel: the entry on both sides, found again by its name; for a list edit the entry that came or went and where
        class SpriteEditCommand final : public IEditCommand {
        public:
            explicit SpriteEditCommand(SpriteChange written) : change(std::move(written)) {}

            SpriteEditCommand(SpriteEditKind listKind, SpriteEntry entry, size_t position) : kind(listKind), at(position) {
                // The entry is the one side the step has: the other is none
                (listKind == SpriteEditKind::Inserted ? change.after : change.before) = std::move(entry);
            }

            SpriteChange change;
            SpriteEditKind kind = SpriteEditKind::Replaced;
            size_t at = 0;
        };

    }  // namespace

    EditorDocumentState SpriteLibraryDocument::GetInfo() const {
        return _model.DocumentRow();
    }

    std::expected<PropertyValue, ControlError> SpriteLibraryDocument::Get(const ContentAddress& address) {
        _model.SyncLibraryRead();
        if (const auto taken = RequirePathAddress(address); !taken) {
            return std::unexpected(taken.error());
        }
        return ReadSpriteValue(_model.Library(), address.path);
    }

    std::expected<void, ControlError> SpriteLibraryDocument::Set(const ContentAddress& address, const PropertyValue& value) {
        _model.SyncLibraryRead();
        if (auto taken = RequirePathAddress(address); !taken) {
            return taken;
        }
        std::expected<Optional<SpriteChange>, ControlError> written = WriteSpriteValue(_model.Library(), address.path, value);
        if (!written) {
            return std::unexpected(std::move(written.error()));
        }
        if (!*written) {
            return {};
        }
        SpriteChange& change = **written;
        NoteTextureChange(change.before, change.after);
        EditStep step;
        step.label = Format("Set {} of {}", address.path, change.before.name.ToStringView());
        step.commands.push_back(MakeUnique<SpriteEditCommand>(std::move(change)));
        _history.Push(std::move(step));
        return {};
    }

    void SpriteLibraryDocument::RecordDrag(SpriteChange change) {
        EditStep step;
        step.label = Format("Drag rect of {}", change.before.name.ToStringView());
        step.commands.push_back(MakeUnique<SpriteEditCommand>(std::move(change)));
        _history.Push(std::move(step));
    }

    std::expected<bool, ControlError> SpriteLibraryDocument::Put(const ContentAddress& address, JsonView value) {
        _model.SyncLibraryRead();
        if (auto taken = RequirePathAddress(address); !taken) {
            return std::unexpected(taken.error());
        }
        std::expected<Optional<SpriteChange>, ControlError> written = PutSprite(_model.Library(), address.path, value);
        if (!written) {
            return std::unexpected(std::move(written.error()));
        }
        if (!*written) {
            return false;
        }
        SpriteChange& change = **written;
        NoteTextureChange(change.before, change.after);
        EditStep step;
        step.label = Format("Put {} of {}", address.path, change.before.name.ToStringView());
        step.commands.push_back(MakeUnique<SpriteEditCommand>(std::move(change)));
        _history.Push(std::move(step));
        return true;
    }

    std::expected<ListEditResult, ControlError> SpriteLibraryDocument::ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) {
        _model.SyncLibraryRead();
        if (auto taken = RequirePathAddress(address); !taken) {
            return std::unexpected(taken.error());
        }
        if (!type.empty()) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "the list 'sprites' has no factory: it takes no 'type'"));
        }
        std::expected<SpriteListEdit, ControlError> inserted = InsertSprite(_model.Library(), address.path, at, element);
        if (!inserted) {
            return std::unexpected(std::move(inserted.error()));
        }
        _model.NoteSpriteListChange(inserted->at, /*inserted=*/true);
        _model.GetTextureCache().ForgetFailed();
        const ListEditResult result{inserted->at, inserted->size};
        EditStep step;
        step.label = Format("Add sprite {}", inserted->entry.name.ToStringView());
        step.commands.push_back(MakeUnique<SpriteEditCommand>(SpriteEditKind::Inserted, std::move(inserted->entry), result.at));
        _history.Push(std::move(step));
        return result;
    }

    std::expected<ListEditResult, ControlError> SpriteLibraryDocument::ListRemove(const ContentAddress& address, size_t at) {
        _model.SyncLibraryRead();
        if (auto taken = RequirePathAddress(address); !taken) {
            return std::unexpected(taken.error());
        }
        std::expected<SpriteListEdit, ControlError> removed = RemoveSprite(_model.Library(), address.path, at);
        if (!removed) {
            return std::unexpected(std::move(removed.error()));
        }
        _model.NoteSpriteListChange(removed->at, /*inserted=*/false);
        const ListEditResult result{removed->at, removed->size};
        EditStep step;
        step.label = Format("Remove sprite {}", removed->entry.name.ToStringView());
        step.commands.push_back(MakeUnique<SpriteEditCommand>(SpriteEditKind::Removed, std::move(removed->entry), result.at));
        _history.Push(std::move(step));
        return result;
    }

    std::expected<void, ControlError> SpriteLibraryDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        _model.SyncLibraryRead();
        if (auto taken = RequirePathAddress(address); !taken) {
            return taken;
        }
        return WriteSpriteSnapshot(_model.Library(), address.path, writer);
    }

    std::expected<CommandHistory*, ControlError> SpriteLibraryDocument::GetHistory() {
        _model.SyncLibraryRead();
        return &_history;
    }

    std::expected<Vector<String>, ControlError> SpriteLibraryDocument::Save() {
        // With the edits gone there is nothing to write, which must not read as saved
        _model.SyncLibraryRead();
        if (_model.TakeDroppedEdits()) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, "the sprite library was read from disk again: the unsaved sprite edits were dropped, nothing is saved"));
        }
        if (!_model.SaveLibrary()) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, _model.GetView().saveError));
        }
        return Vector<String>();
    }

    std::expected<EditResult, ControlError> SpriteLibraryDocument::JumpTo(size_t position) {
        _model.SyncLibraryRead();
        return _history.JumpTo(position, [this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    bool SpriteLibraryDocument::Apply(IEditCommand& command, EditSide side) {
        // Every command of this history is made by this document
        const SpriteEditCommand& edit = static_cast<SpriteEditCommand&>(command);
        if (edit.kind != SpriteEditKind::Replaced) {
            return ApplyListEdit(edit.kind == SpriteEditKind::Inserted, edit.kind == SpriteEditKind::Inserted ? edit.change.after : edit.change.before, edit.at, side);
        }
        const SpriteChange& change = edit.change;
        const SpriteEntry& from = side == EditSide::Before ? change.after : change.before;
        const SpriteEntry& to = side == EditSide::Before ? change.before : change.after;
        if (!ReplaceSprite(_model.Library(), from, to)) {
            return false;
        }
        NoteTextureChange(from, to);
        return true;
    }

    bool SpriteLibraryDocument::ApplyListEdit(bool inserted, const SpriteEntry& entry, size_t at, EditSide side) {
        TextureLibrary& library = _model.Library();
        // The step of an insert goes forward by putting the entry in and backward by taking it out; a removal is the other way round
        if ((side == EditSide::After) == inserted) {
            const Optional<size_t> placed = PlaceSprite(library, entry, at);
            if (!placed) {
                return false;
            }
            _model.NoteSpriteListChange(*placed, /*inserted=*/true);
            _model.GetTextureCache().ForgetFailed();
            return true;
        }
        const Optional<size_t> taken = TakeSpriteOut(library, entry);
        if (!taken) {
            return false;
        }
        _model.NoteSpriteListChange(*taken, /*inserted=*/false);
        return true;
    }

    void SpriteLibraryDocument::NoteTextureChange(const SpriteEntry& before, const SpriteEntry& after) {
        if (before.texturePath != after.texturePath) {
            _model.GetTextureCache().ForgetFailed();
        }
    }

    void SpriteLibraryDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        out.push_back(_document.GetInfo());
    }

    std::expected<ContentDocument*, ControlError> SpriteLibraryDocumentSource::Open(StringView path) {
        // A library with no file has a row with no path
        if (path.empty() || StringView(_document.GetInfo().path) != path) {
            return nullptr;
        }
        return &_document;
    }

    void SpriteLibraryDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        out.push_back({.path = _document.GetInfo().path,
                       .reason = "a sprite is no file: doc_list_insert of 'sprites' on 'library:sprites' adds one, and the program keeps one library",
                       .document = EditorDocumentKind::Library});
    }

    ContentDocument* SpriteLibraryDocumentSource::Find(StringView id) {
        const Optional<StringView> name = DocumentIdName(EditorDocumentKind::Library, id);
        return name && *name == kSpriteLibraryDocumentName ? &_document : nullptr;
    }

}  // namespace BECore
