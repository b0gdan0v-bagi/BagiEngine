#include "XmlFileDocument.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/XmlDepth.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Config/XmlLineIndex.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Widgets/ContentFindings.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// What a step of the history holds: the current form on each side of one write
        struct XmlFormCommand final : IEditCommand {
            XmlFormCommand(String beforeForm, String afterForm) : before(std::move(beforeForm)), after(std::move(afterForm)) {}

            String before;
            String after;
        };

        /// "<document> is not saved: <first reasons> (and N more)"
        String DescribeSaveProblems(StringView document, const Vector<String>& problems) {
            constexpr size_t kNamedProblems = 3;
            String text = Format("{} is not saved: ", document);
            for (size_t i = 0; i < problems.size() && i < kNamedProblems; ++i) {
                text += i == 0 ? "" : "; ";
                text += problems[i];
            }
            if (problems.size() > kNamedProblems) {
                text += Format(" (and {} more)", problems.size() - kNamedProblems);
            }
            return text;
        }

    }  // namespace

    void XmlFileDocument::ParseForm(pugi::xml_document& out, StringView form) {
        [[maybe_unused]] const pugi::xml_parse_result parsed = out.load_buffer(form.data(), form.size(), pugi::parse_default, pugi::encoding_utf8);
        ASSERT(parsed);
    }

    String XmlFileDocument::DescribeParseError(StringView /*text*/) const {
        return "it does not parse";
    }

    String XmlFileDocument::DescribeParseFailure(StringView text, const pugi::xml_parse_result& parsed) {
        const int32_t line = XmlLineIndex(text).LineAt(eastl::max(parsed.offset, ptrdiff_t{0}));
        return Format("it does not parse: line {}: {}", line, parsed.description());
    }

    std::expected<Path, String> XmlFileDocument::FindMountedFile(StringView path) const {
        Path file = _fileSystem.ResolvePath(path);
        if (file.Empty()) {
            return std::unexpected(String("the file does not exist"));
        }
        return file;
    }

    std::expected<void, ControlError> XmlFileDocument::Refresh() {
        if (auto read = ReadFile(); !read) {
            return std::unexpected(std::move(read.error()));
        }
        return {};
    }

    std::expected<Path, ControlError> XmlFileDocument::ReadFile() {
        const auto refuse = [this](StringView reason) { return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{} cannot be edited: {}", ClientName(), reason))); };
        std::expected<Path, String> file = FindFile();
        if (!file) {
            return refuse(file.error());
        }
        Optional<String> text = XmlDocument::ReadFileBytes(*file);
        if (!text) {
            const Optional<FileInfo> info = GetFileInfo(file->View());
            if (info && info->size > ReaderLimits::kMaxXmlDocumentBytes) {
                return refuse(Format("it is over the {} bytes of an XML document", ReaderLimits::kMaxXmlDocumentBytes));
            }
            return refuse("it cannot be read");
        }
        std::expected<String, String> dependencies = ReadDependencies(*text);
        if (!dependencies) {
            return refuse(dependencies.error());
        }
        // Before the first read there is no text to compare with, and an empty file must still be refused
        if (!_fileText.empty() && *text == _fileText && *dependencies == _dependencies) {
            return std::move(*file);
        }
        XmlDocument document;
        if (!document.LoadFromString(*text)) {
            return refuse(document.GetRefusal().empty() ? DescribeParseError(*text) : String(document.GetRefusal()));
        }
        const pugi::xml_node root = document.GetRoot().GetPugiNode();
        std::expected<String, String> loaded = LoadForm(root, *text);
        if (!loaded) {
            return refuse(loaded.error());
        }
        SetCurrent(HasUnsavedEdits() ? TakeInChange(root, _current, _base, *loaded) : *loaded);
        _base = std::move(*loaded);
        _fileText = std::move(*text);
        _dependencies = std::move(*dependencies);
        // The steps hold forms of the old file: applying one would take the other writer's change back
        _history.Clear();
        return std::move(*file);
    }

    void XmlFileDocument::Commit(String form, StringView label) {
        if (form == _current) {
            return;
        }
        EditStep step;
        step.label = String(label);
        step.commands.push_back(MakeUnique<XmlFormCommand>(_current, form));
        _history.Push(std::move(step));
        SetCurrent(std::move(form));
    }

    void XmlFileDocument::SetCurrent(String form) {
        if (form != _current) {
            _current = std::move(form);
            ++_revision;
            OnCurrentChanged();
        }
    }

    void XmlFileDocument::NoteForNextSave(StringView note) {
        if (eastl::find(_pendingNotes.begin(), _pendingNotes.end(), note) == _pendingNotes.end()) {
            _pendingNotes.push_back(String(note));
        }
    }

    std::expected<Vector<String>, ControlError> XmlFileDocument::Save() {
        _lastSaveLostEdits = false;
        const bool hadEdits = HasUnsavedEdits();
        const uint64_t revision = _revision;
        const std::expected<Path, ControlError> file = ReadFile();
        if (!file) {
            return std::unexpected(file.error());
        }
        // A file that now holds the edits also leaves none unsaved, but does not move the current form
        _lastSaveLostEdits = hadEdits && !HasUnsavedEdits() && _revision != revision;
        if (!HasUnsavedEdits()) {
            _history.MarkSaved();
            return std::exchange(_pendingNotes, {});
        }
        if (const Vector<String> problems = FindSaveProblems(); !problems.empty()) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, DescribeSaveProblems(ClientName(), problems)));
        }
        XmlDocument document;
        std::expected<Optional<String>, ControlError> rewritten = PatchCopy(document);
        if (!rewritten) {
            return std::unexpected(std::move(rewritten.error()));
        }
        Vector<String> notes;
        if (*rewritten) {
            LOG_WARNING("{}: {}", LogName(), **rewritten);
            notes.push_back(std::move(**rewritten));
        }
        const Path target = PrepareConfigWrite(_fileSystem, *file);
        // The writer's own text, not a read back: what another writer puts there in between is then a change to take in
        String written;
        if (!document.SaveToFile(target, &written)) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("{} cannot be written", ClientName())));
        }
        _fileText = std::move(written);
        TakeCurrentAsSaved();
        LOG_INFO("{}: saved to {}", LogName(), target.View());
        NoteProjectFileWritten(_fileSystem, target);
        for (String& note : _pendingNotes) {
            notes.push_back(std::move(note));
        }
        _pendingNotes.clear();
        AppendSaveNotes(notes);
        return notes;
    }

    std::expected<void, ControlError> XmlFileDocument::RestoreFileText(StringView text) {
        const std::expected<Path, ControlError> file = ReadFile();
        if (!file) {
            return std::unexpected(file.error());
        }
        XmlDocument document;
        if (!document.LoadFromString(String(text))) {
            const String reason = document.GetRefusal().empty() ? DescribeParseError(text) : String(document.GetRefusal());
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("{}: {}", ClientName(), reason)));
        }
        const std::expected<String, String> form = LoadForm(document.GetRoot().GetPugiNode(), text);
        if (!form || *form != _current) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("{} does not load as the document does", ClientName())));
        }
        const Path target = PrepareConfigWrite(_fileSystem, *file);
        if (const auto written = WriteFileAtomicallyThroughLink(target.View(), text); !written) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("{} cannot be written", ClientName())));
        }
        _fileText = String(text);
        TakeCurrentAsSaved();
        LOG_INFO("{}: restored to the bytes it had, in {}", LogName(), target.View());
        NoteProjectFileWritten(_fileSystem, target);
        return {};
    }

    void XmlFileDocument::TakeCurrentAsSaved() {
        _base = _current;
        _history.MarkSaved();
        // Left stale, what the save itself moved would read as another writer's change and drop the steps
        if (std::expected<String, String> dependencies = ReadDependencies(_fileText)) {
            _dependencies = std::move(*dependencies);
        }
    }

    std::expected<Optional<String>, ControlError> XmlFileDocument::PatchCopy(XmlDocument& document) {
        [[maybe_unused]] const bool parsed = document.LoadFromString(_fileText);
        ASSERT(parsed);
        const pugi::xml_node root = document.GetRoot().GetPugiNode();
        PatchRoot(root, _current, _base);
        // The patch reads the file as the writers spell it, the loader may take more: only its own reading says that nothing is lost
        Optional<String> rewritten;
        if (const std::expected<String, String> patched = LoadForm(root, _fileText); !patched || *patched != _current) {
            rewritten = RewriteRoot(root, _current);
            if (!rewritten) {
                const String reason = DescribeRewriteRefusal();
                return std::unexpected(
                    MakeControlError(ContentDocumentErrors::kSaveFailed, Format("{} cannot be edited to load as the document does{}{}", ClientName(), reason.empty() ? "" : ": ", reason)));
            }
        }
        if (FindTooDeepElement(document.GetRoot().GetPugiNode())) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("{} would be nested deeper than {} elements", ClientName(), ReaderLimits::kMaxXmlNesting)));
        }
        if (XmlDocument::CanonicalSize(document.GetRoot().GetPugiNode()) > ReaderLimits::kMaxXmlDocumentBytes) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("{} would be over the {} bytes of an XML document", ClientName(), ReaderLimits::kMaxXmlDocumentBytes)));
        }
        return rewritten;
    }

    std::expected<String, ControlError> XmlFileDocument::DryRunSave(ContentFindings& findings) {
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        if (!HasUnsavedEdits()) {
            return _fileText;
        }
        XmlDocument document;
        std::expected<Optional<String>, ControlError> rewritten = PatchCopy(document);
        if (!rewritten) {
            ContentFinding finding;
            finding.kind = ContentFindingKind::RoundTrip;
            finding.message = std::move(rewritten.error().message);
            findings.Add(std::move(finding));
            return _current;
        }
        if (*rewritten) {
            ContentFinding finding;
            finding.kind = ContentFindingKind::SaveNote;
            finding.severity = ContentSeverity::Warning;
            finding.message = std::move(**rewritten);
            findings.Add(std::move(finding));
        }
        return document.ToText();
    }

    std::expected<CommandHistory*, ControlError> XmlFileDocument::GetHistory() {
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        return &_history;
    }

    std::expected<EditResult, ControlError> XmlFileDocument::JumpTo(size_t position) {
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        return _history.JumpTo(position, [this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    std::expected<EditResult, ControlError> XmlFileDocument::Undo() {
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        return _history.Undo([this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    std::expected<EditResult, ControlError> XmlFileDocument::Redo() {
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        return _history.Redo([this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    bool XmlFileDocument::Apply(IEditCommand& command, EditSide side) {
        const XmlFormCommand& forms = static_cast<const XmlFormCommand&>(command);
        SetCurrent(side == EditSide::Before ? forms.before : forms.after);
        return true;
    }

}  // namespace BECore
