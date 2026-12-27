#include "ConfigDocumentSession.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Cook/EditableConfigs.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        /// One count over every session, so that the openings of two are never the same
        uint32_t NextOpenCount() {
            static uint32_t count = 0;
            return ++count;
        }

        /// The @p index-th child of @p parent of the type @p type, counted among those; empty when there is none
        pugi::xml_node NthChild(pugi::xml_node parent, pugi::xml_node_type type, size_t index) {
            for (pugi::xml_node child = parent.first_child(); child; child = child.next_sibling()) {
                if (child.type() == type && index-- == 0) {
                    return child;
                }
            }
            return {};
        }

        void ToastSaveFailed(PoolString name) {
            EditorToastEvent::Emit(ToastLevel::Error, "Save failed: {}"_format(name.ToStringView()));
        }

        constexpr size_t kMaxRefusalReasons = 3;
        constexpr size_t kMaxRefusalReasonLength = 160;

        /// @p text up to @p limit bytes, ended where a character does
        StringView CutText(StringView text, size_t limit) {
            if (text.size() <= limit) {
                return text;
            }
            size_t end = limit;
            // A continuation byte of UTF-8 is 10xxxxxx
            while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) {
                --end;
            }
            return text.substr(0, end);
        }

    }  // namespace

    ConfigDocumentSession::ConfigDocumentSession(ConfigManager& manager, PoolString name, const ContentCookRegistry& registry, const ContentRootRegistry& roots, const EditableConfigRegistry& editable)
        : _manager(manager), _registry(registry), _roots(roots), _editable(editable), _name(name) {
        Open();
    }

    XmlNode ConfigDocumentSession::GetXmlRoot() const {
        return _manager.GetConfig(_name);
    }

    const ConfigCheckFunction* ConfigDocumentSession::FindCheck() const {
        const ReflectedConfigDocument::Object* const root = _document ? _document->GetRoot() : nullptr;
        return root != nullptr ? _editable.FindCheck(root->type->Name()) : nullptr;
    }

    bool ConfigDocumentSession::HasCheck() const {
        return FindCheck() != nullptr;
    }

    Vector<String> ConfigDocumentSession::RunCheck() const {
        const ConfigCheckFunction* const check = FindCheck();
        return check != nullptr ? (*check)(_document->GetRoot()->object.Get()) : Vector<String>{};
    }

    const Vector<String>& ConfigDocumentSession::GetSaveRefusal() const {
        static const Vector<String> kNone;
        return _refusalVersion == _history.Version() ? _saveRefusal : kNone;
    }

    String ConfigDocumentSession::DescribeSaveRefusal() const {
        const Vector<String>& reasons = GetSaveRefusal();
        String text;
        for (size_t i = 0; i < reasons.size() && i < kMaxRefusalReasons; ++i) {
            const StringView reason = CutText(reasons[i], kMaxRefusalReasonLength);
            text += Format("{}{}{}", i == 0 ? "" : "; ", reason, reason.size() < reasons[i].size() ? "..." : "");
        }
        if (reasons.size() > kMaxRefusalReasons) {
            text += Format(" (and {} more)", reasons.size() - kMaxRefusalReasons);
        }
        return text;
    }

    bool ConfigDocumentSession::HasUnsavedEdits() const {
        return !_staged.IsEmpty() || _unwritten || (_document && _document->IsDirty());
    }

    void ConfigDocumentSession::Open() {
        _openCount = NextOpenCount();
        _document.reset();
        _textModeNote.clear();
        if (_manager.IsBinaryConfig(_name)) {
            _textModeNote = "Edited as text: a cooked file is read-only";
            return;
        }
        auto opened = ReflectedConfigDocument::Open(_name.ToStringView(), _manager.GetConfig(_name).GetPugiNode(), _registry, _roots, _editable);
        if (opened) {
            _document.emplace(std::move(*opened));
            _document->SetHistory(&_history);
        } else {
            _textModeNote = Format("Edited as text: {}", opened.error());
        }
    }

    void ConfigDocumentSession::Reset() {
        _staged.Clear();
        _history.Clear();
        _saveRefusal.clear();
        _unwritten = false;
        _showReloadFailed = false;
        _offersSaveOverDisk = false;
        Open();
    }

    bool ConfigDocumentSession::Reload() {
        _makingOwnChange = true;
        const bool reloaded = _manager.ReloadConfig(_name);
        _makingOwnChange = false;
        // A cooked file is never read again, which is no failure of it
        const bool failed = !reloaded && !_manager.IsBinaryConfig(_name);
        if (failed) {
            const ConfigDiskState state = _manager.GetConfigDiskState(_name);
            const StringView reason = state == ConfigDiskState::Gone ? "the file was deleted or moved" : state == ConfigDiskState::Unreadable ? "the file cannot be read" : "the file does not parse";
            EditorToastEvent::Emit(ToastLevel::Error, "Reload failed: {}: {}"_format(_name.ToStringView(), reason));
            // The edits of a deleted file are dropped as asked, unless a failed write left the loaded XML holding them
            if (state != ConfigDiskState::Gone || _unwritten) {
                _showReloadFailed = true;
                return false;
            }
        }
        _showChangedOnDisk = false;
        _lostEdits = false;
        Reset();
        _showReloadFailed = failed;
        return true;
    }

    bool ConfigDocumentSession::Save() {
        return Write(false);
    }

    bool ConfigDocumentSession::SaveOverDisk() {
        return Write(true);
    }

    bool ConfigDocumentSession::Write(bool overDisk) {
        _saveRefusal.clear();
        _offersSaveOverDisk = false;
        // Both ahead of `Apply`, so a refused save leaves the XML as it was and not ahead of the file
        if (_document) {
            _saveRefusal = RunCheck();
        }
        if (_saveRefusal.empty() && !overDisk) {
            if (const Optional<ConfigDiskState> state = _manager.CheckSave(_name)) {
                _offersSaveOverDisk = *state == ConfigDiskState::Changed;
                _saveRefusal.push_back(_offersSaveOverDisk ? "changed on disk since it was read" : "deleted or moved on disk: save again to write it anew");
            }
        }
        if (!_saveRefusal.empty()) {
            _refusalVersion = _history.Version();
            EditorToastEvent::Emit(ToastLevel::Error, "Save failed: {}: {}"_format(_name.ToStringView(), DescribeSaveRefusal()));
            return false;
        }
        if (_document) {
            _document->Apply();
        } else if (GetXmlRoot()) {
            _staged.ApplyTo();
        } else {
            ToastSaveFailed(_name);
            return false;
        }
        _makingOwnChange = true;
        const bool saved = overDisk ? _manager.SaveConfigOverDisk(_name) : _manager.SaveConfig(_name);
        _makingOwnChange = false;
        // Applying left a document clean and the XML holding the edits, so after a failed write nothing but this flag says what the file lacks
        _unwritten = !saved;
        if (!saved) {
            ToastSaveFailed(_name);
            return false;
        }
        _showChangedOnDisk = false;
        _showReloadFailed = false;
        _history.MarkSaved();
        // The objects agree with the XML as `Apply` left them. A text config is read again: what was saved may open as objects now
        if (!_document) {
            _staged.Clear();
            Open();
            if (_document) {
                // The steps are of texts, which no field of the objects takes
                _history.Clear();
            }
        }
        return true;
    }

    Optional<ConfigDocumentSession::TextValue> ConfigDocumentSession::FindTextValue(const ConfigTextAddress& address) const {
        pugi::xml_node node = _manager.GetConfig(_name).GetPugiNode();
        TextValue found;
        found.key = node.name();
        for (const uint32_t index : address.path) {
            node = NthChild(node, pugi::node_element, index);
            StagedChanges::AppendChildPath(found.key, node.name(), index);
        }
        if (address.attribute.empty()) {
            found.text = NthChild(node, pugi::node_pcdata, address.textIndex);
            StagedChanges::AppendTextKey(found.key, address.textIndex);
        } else {
            found.attribute = node.attribute(address.attribute.c_str());
            StagedChanges::AppendAttributeKey(found.key, address.attribute);
        }
        if (!found.attribute && !found.text) {
            return std::nullopt;
        }
        return found;
    }

    void ConfigDocumentSession::Stage(const TextValue& at, StringView value) {
        if (value == StringView(at.attribute ? at.attribute.value() : at.text.value())) {
            _staged.Remove(at.key);
        } else if (at.attribute) {
            _staged.Set(at.key, at.attribute, value);
        } else {
            _staged.SetText(at.key, at.text, value);
        }
    }

    void ConfigDocumentSession::StageText(const ConfigTextAddress& address, StringView value) {
        const Optional<TextValue> at = _document ? std::nullopt : FindTextValue(address);
        if (!at) {
            return;
        }
        const String* const staged = _staged.Get(at->key);
        const String before = staged != nullptr ? *staged : String(at->attribute ? at->attribute.value() : at->text.value());
        if (before == value) {
            return;
        }
        // No merge target: every confirmed value is a step
        EditStep step{Format("Edit {}", at->key), {}, {}};
        step.commands.push_back(MakeUnique<ConfigTextCommand>(address, before, String(value.data(), value.size())));
        Stage(*at, value);
        _history.Push(eastl::move(step));
    }

    bool ConfigDocumentSession::ApplyText(const ConfigTextCommand& command, EditSide side, TextChanged textChanged) {
        const Optional<TextValue> at = _document ? std::nullopt : FindTextValue(command.GetAddress());
        if (!at) {
            return false;
        }
        Stage(*at, command.GetText(side));
        textChanged(at->key);
        return true;
    }

    bool ConfigDocumentSession::ApplyEdit(const ConfigEditCommand& command, EditSide side, TextChanged textChanged) {
        if (command.GetKind() == ConfigEditKind::Text) {
            return ApplyText(static_cast<const ConfigTextCommand&>(command), side, textChanged);
        }
        return _document && _document->ApplyEdit(command, side);
    }

    EditResult ConfigDocumentSession::Undo(TextChanged textChanged) {
        return _history.CanUndo() ? JumpTo(_history.GetPosition() - 1, textChanged) : EditResult::NothingToDo;
    }

    EditResult ConfigDocumentSession::Redo(TextChanged textChanged) {
        return JumpTo(_history.GetPosition() + 1, textChanged);
    }

    EditResult ConfigDocumentSession::JumpTo(size_t position, TextChanged textChanged) {
        return _history.JumpTo(position, [this, textChanged](IEditCommand& command, EditSide side) { return ApplyEdit(static_cast<const ConfigEditCommand&>(command), side, textChanged); });
    }

}  // namespace BECore
