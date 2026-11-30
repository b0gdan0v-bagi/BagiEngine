#include "SpriteLibraryDocument.h"

#include <BECore/Widgets/EditorDocumentRows.h>
#include <Widgets/TextureEditor/SpriteLibraryDocumentAccess.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>

namespace BECore {

    namespace {

        /// A client's write: the entry on both sides, found again by its name
        class SpriteEditCommand final : public IEditCommand {
        public:
            explicit SpriteEditCommand(SpriteChange written) : change(std::move(written)) {}

            SpriteChange change;
        };

    }  // namespace

    EditorDocumentState SpriteLibraryDocument::GetInfo() const {
        return _model.DocumentRow();
    }

    std::expected<PropertyValue, ControlError> SpriteLibraryDocument::Get(const ContentAddress& address) {
        if (const auto taken = RequirePathAddress(address); !taken) {
            return std::unexpected(taken.error());
        }
        return ReadSpriteValue(_model.Library(), address.path);
    }

    std::expected<void, ControlError> SpriteLibraryDocument::Set(const ContentAddress& address, const PropertyValue& value) {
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

    std::expected<void, ControlError> SpriteLibraryDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        if (auto taken = RequirePathAddress(address); !taken) {
            return taken;
        }
        return WriteSpriteSnapshot(_model.Library(), address.path, writer);
    }

    std::expected<Vector<String>, ControlError> SpriteLibraryDocument::Save() {
        if (!_model.SaveLibrary()) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, "the file of the sprite library cannot be written"));
        }
        return Vector<String>();
    }

    EditResult SpriteLibraryDocument::Undo() {
        return _history.Undo([this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    EditResult SpriteLibraryDocument::Redo() {
        return _history.Redo([this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    bool SpriteLibraryDocument::Apply(IEditCommand& command, EditSide side) {
        // Every command of this history is made by Set
        const SpriteChange& change = static_cast<SpriteEditCommand&>(command).change;
        const SpriteEntry& from = side == EditSide::Before ? change.after : change.before;
        const SpriteEntry& to = side == EditSide::Before ? change.before : change.after;
        if (!ReplaceSprite(_model.Library(), from, to)) {
            return false;
        }
        NoteTextureChange(from, to);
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

    ContentDocument* SpriteLibraryDocumentSource::Find(StringView id) {
        const Optional<StringView> name = DocumentIdName(EditorDocumentKind::Library, id);
        return name && *name == kSpriteLibraryDocumentName ? &_document : nullptr;
    }

}  // namespace BECore
