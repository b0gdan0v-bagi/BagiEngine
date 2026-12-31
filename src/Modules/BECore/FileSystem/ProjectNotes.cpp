#include "ProjectNotes.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFileList.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kTitleLine = "# Project notes";
        constexpr StringView kSectionMark = "## ";
        constexpr StringView kTopMark = "# ";
        constexpr StringView kWriteFailed = "write_failed";
        constexpr Array<StringView, 2> kContentFolders{"config", "assets"};

        struct Line {
            StringView text;  ///< without its line end
            size_t next = 0;  ///< where the line after it begins
        };

        Line LineAt(StringView text, size_t begin) {
            const size_t newline = text.find('\n', begin);
            const bool last = newline == StringView::npos;
            StringView line = text.substr(begin, (last ? text.size() : newline) - begin);
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1);
            }
            return {line, last ? text.size() : newline + 1};
        }

        bool IsBlankLine(StringView line) {
            return AsciiText::TrimWhitespace(line).empty();
        }

        std::unexpected<ControlError> Refuse(StringView code, String message) {
            return std::unexpected(MakeControlError(code, std::move(message)));
        }

        bool IsOneLine(StringView text) {
            for (size_t pos = 0; pos < text.size();) {
                if (Utf8::BreaksLine(Utf8::DecodeNext(text, pos))) {
                    return false;
                }
            }
            return true;
        }

        /// A client's text as a section holds it: `\n` alone ends a line, no blank line before it and nothing blank after it
        String NoteBody(StringView text) {
            String lines;
            lines.reserve(text.size());
            for (size_t i = 0; i < text.size(); ++i) {
                if (text[i] != '\r') {
                    lines.push_back(text[i]);
                } else if (i + 1 == text.size() || text[i + 1] != '\n') {
                    lines.push_back('\n');
                }
            }
            StringView body = AsciiText::TrimEnd(StringView(lines), AsciiText::kWhitespace);
            while (!body.empty()) {
                const Line first = LineAt(body, 0);
                if (!IsBlankLine(first.text)) {
                    break;
                }
                body.remove_prefix(first.next);
            }
            return String(body);
        }

        bool HoldsHeading(StringView body) {
            for (size_t pos = 0; pos < body.size();) {
                const Line line = LineAt(body, pos);
                if (line.text.starts_with(kSectionMark) || line.text.starts_with(kTopMark)) {
                    return true;
                }
                pos = line.next;
            }
            return false;
        }

        StringView LineEndOf(StringView notes) {
            const size_t newline = notes.find('\n');
            return newline != StringView::npos && newline > 0 && notes[newline - 1] == '\r' ? "\r\n" : "\n";
        }

        bool EndsWithBlankLine(StringView text) {
            text.remove_suffix(1);
            const size_t newline = text.rfind('\n');
            return IsBlankLine(newline == StringView::npos ? text : text.substr(newline + 1));
        }

        void AppendBody(String& out, StringView body, StringView lineEnd) {
            for (const char letter : body) {
                if (letter == '\n') {
                    out.append(lineEnd.data(), lineEnd.size());
                } else {
                    out.push_back(letter);
                }
            }
            out.append(lineEnd.data(), lineEnd.size());
        }

        void Append(String& out, StringView piece) {
            out.append(piece.data(), piece.size());
        }

    }  // namespace

    ParsedProjectNotes ParseProjectNotes(StringView notes) {
        ParsedProjectNotes parsed;
        ProjectNoteSection open;
        bool inSection = false;
        size_t textBegin = 0;
        const auto close = [&](size_t end) {
            if (inSection) {
                open.text = AsciiText::TrimEnd(notes.substr(textBegin, open.textEnd - textBegin), AsciiText::kWhitespace);
                open.end = end;
                parsed.sections.push_back(open);
                inSection = false;
            }
        };
        // A blank line joins the preamble only once a line follows it
        size_t blanks = 0;
        const size_t start = notes.size() - Utf8::WithoutByteOrderMark(notes).size();
        for (size_t pos = start; pos < notes.size();) {
            const Line line = LineAt(notes, pos);
            const bool section = line.text.starts_with(kSectionMark);
            if (section || line.text.starts_with(kTopMark)) {
                close(pos);
            }
            if (section) {
                open = {};
                open.title = AsciiText::TrimWhitespace(line.text.substr(kSectionMark.size()));
                open.begin = pos;
                open.textEnd = line.next;
                textBegin = line.next;
                inSection = true;
            } else if (inSection) {
                if (!IsBlankLine(line.text)) {
                    // A blank line before the first text is no part of it
                    if (open.textEnd == textBegin) {
                        textBegin = pos;
                    }
                    open.textEnd = line.next;
                }
            } else if (IsBlankLine(line.text)) {
                blanks += parsed.preamble.empty() ? 0 : 1;
            } else if (!AsciiText::EqualsIgnoreCase(AsciiText::TrimWhitespace(line.text), kTitleLine)) {
                if (!parsed.preamble.empty()) {
                    parsed.preamble.append(blanks + 1, '\n');
                }
                Append(parsed.preamble, line.text);
                blanks = 0;
            }
            pos = line.next;
        }
        close(notes.size());
        return parsed;
    }

    std::expected<ProjectNoteChange, ControlError> ComposeProjectNote(StringView notes, StringView title, StringView text) {
        const StringView name = AsciiText::TrimWhitespace(title);
        if (name.empty() || !IsOneLine(title)) {
            return Refuse(ControlErrors::kInvalidParams, "'section' has to be a title of one line");
        }
        const String body = NoteBody(text);
        // A title a person made longer can still be removed
        if (!body.empty() && name.size() > kMaxNoteTitleBytes) {
            return Refuse(ControlErrors::kInvalidParams, Format("'section' is {} bytes, at most {}", name.size(), kMaxNoteTitleBytes));
        }
        if (body.size() > kMaxNoteTextBytes) {
            return Refuse(ControlErrors::kInvalidParams, Format("'text' is {} bytes, at most {}: write it shorter", body.size(), kMaxNoteTextBytes));
        }
        if (HoldsHeading(body)) {
            return Refuse(ControlErrors::kInvalidParams, "a line of 'text' starts with '# ' or '## ', which would begin another section: use '###'");
        }

        const ParsedProjectNotes parsed = ParseProjectNotes(notes);
        const auto found = std::find_if(parsed.sections.begin(), parsed.sections.end(), [name](const ProjectNoteSection& section) { return AsciiText::EqualsIgnoreCase(section.title, name); });
        const bool exists = found != parsed.sections.end();

        ProjectNoteChange change;
        change.section = String(exists ? found->title : name);
        if (body.empty()) {
            if (exists) {
                String result(notes.substr(0, found->begin));
                Append(result, notes.substr(found->end));
                change.notes = std::move(result);
                change.removed = true;
            }
            return change;
        }

        const StringView lineEnd = LineEndOf(notes);
        String result;
        if (exists) {
            result = String(notes.substr(0, found->begin));
            const Line heading = LineAt(notes, found->begin);
            Append(result, notes.substr(found->begin, heading.next - found->begin));
            if (result.back() != '\n') {
                Append(result, lineEnd);
            }
            Append(result, lineEnd);
            AppendBody(result, body, lineEnd);
            // The blank lines that set the old text off from what follows stay
            Append(result, notes.substr(found->textEnd, found->end - found->textEnd));
            if (found->textEnd == found->end && found->end < notes.size()) {
                Append(result, lineEnd);
            }
            Append(result, notes.substr(found->end));
        } else {
            result = String(notes);
            if (result.empty()) {
                Append(result, kTitleLine);
                Append(result, lineEnd);
                Append(result, lineEnd);
            } else {
                if (result.back() != '\n') {
                    Append(result, lineEnd);
                }
                if (!EndsWithBlankLine(StringView(result))) {
                    Append(result, lineEnd);
                }
            }
            Append(result, kSectionMark);
            Append(result, name);
            Append(result, lineEnd);
            Append(result, lineEnd);
            AppendBody(result, body, lineEnd);
        }

        if (!exists && parsed.sections.size() >= kMaxNoteSections) {
            return Refuse(kNotesFull, Format("the notes have {} sections, at most {}: join or remove one", parsed.sections.size(), kMaxNoteSections));
        }
        if (result.size() > kMaxNotesBytes && result.size() > notes.size()) {
            return Refuse(kNotesFull, Format("the notes would be {} bytes, at most {}: shorten or remove a section", result.size(), kMaxNotesBytes));
        }
        change.notes = std::move(result);
        return change;
    }

    std::expected<String, ControlError> ReadProjectNotes(const Path& folder) {
        const Path file = folder / kProjectNotesFile;
        if (IsSymbolicLink(file.View())) {
            return Refuse(kNotesUnreadable, Format("{} is a symbolic link, which is not followed", kProjectNotesFile));
        }
        const Optional<FileInfo> info = GetFileInfo(file.View());
        if (!info) {
            return String();
        }
        if (info->kind != FileKind::File) {
            return Refuse(kNotesUnreadable, Format("{} is not a file", kProjectNotesFile));
        }
        auto notes = ReadTextFile(file.View(), kMaxNotesReadBytes);
        if (!notes) {
            return Refuse(kNotesUnreadable, notes.error());
        }
        return std::move(*notes);
    }

    std::expected<void, ControlError> WriteProjectNotes(const Path& folder, StringView notes) {
        const Path file = folder / kProjectNotesFile;
        // WriteFileAtomically opens its temporary file through a link
        const String temporary = Format("{}{}", file.View(), kAtomicTempSuffix);
        if (IsSymbolicLink(temporary)) {
            return Refuse(kNotesUnreadable, Format("{}{} is a symbolic link: remove it", kProjectNotesFile, kAtomicTempSuffix));
        }
        if (const auto written = WriteFileAtomically(file.View(), notes); !written) {
            return Refuse(kWriteFailed, written.error());
        }
        return {};
    }

    bool HasProjectNotes(const FileSystem& files) {
        const Path& folder = files.GetProjectFolder();
        if (folder.Empty()) {
            return false;
        }
        const auto notes = ReadProjectNotes(folder);
        if (!notes) {
            return false;
        }
        const ParsedProjectNotes parsed = ParseProjectNotes(StringView(*notes));
        return !parsed.preamble.empty() || !parsed.sections.empty();
    }

    bool AreProjectNotesStale(const FileSystem& files) {
        const Path& folder = files.GetProjectFolder();
        if (folder.Empty()) {
            return false;
        }
        if (!HasProjectNotes(files)) {
            return true;
        }
        const Optional<FileInfo> notes = GetFileInfo((folder / kProjectNotesFile).View());
        const int64_t written = notes ? notes->modifyTimeNs : 0;
        for (const StringView content : kContentFolders) {
            // What cannot be read says nothing about the content
            Vector<String> unreadable;
            const auto listed = ListProjectFiles(folder / content, nullptr, &unreadable);
            if (listed && std::any_of(listed->begin(), listed->end(), [written](const ProjectFileEntry& file) { return file.modifyTimeNs > written; })) {
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
