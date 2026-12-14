#include "ShaderDiagnostics.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kErrorWords[] = {"error[", "error: "};
        /// What may stand before an error word: nothing, the words of a finding before the tool's own, or a kind of error
        constexpr StringView kErrorLeads[] = {": ", "fatal ", "internal "};
        constexpr StringView kOtherSeverities[] = {"warning", "note"};
        constexpr StringView kPlaceArrow = "--> ";
        constexpr char kGutter = '|';
        constexpr char kMarker = '^';
        constexpr StringView kDescriptorLineOpen = " (line ";

        String Bounded(StringView text) {
            return String(text.substr(0, kMaxShaderDiagnosticChars));
        }

        /// A line of the source excerpt under a place: blanks or the line number, then `|`
        bool IsSourceLine(StringView line) {
            const size_t gutter = line.find(kGutter);
            if (gutter == StringView::npos) {
                return false;
            }
            for (const char letter : line.substr(0, gutter)) {
                if (letter != ' ' && !AsciiText::IsDigit(letter)) {
                    return false;
                }
            }
            return true;
        }

        /// The words of an error header (`error[E30015]: <message>`), or nullopt for any other line
        Optional<StringView> ErrorHeader(StringView line) {
            for (const StringView word : kErrorWords) {
                const size_t start = line.find(word);
                if (start == StringView::npos) {
                    continue;
                }
                const StringView before = line.substr(0, start);
                const bool leads = before.empty() || std::ranges::any_of(kErrorLeads, [&](StringView lead) { return before.ends_with(lead); });
                const size_t colon = line.find(": ", start);
                if (leads && colon != StringView::npos) {
                    return AsciiText::TrimWhitespace(line.substr(colon + 2));
                }
            }
            return std::nullopt;
        }

        /// `<path>:<line>:<column>`, read from the end since a Windows path has a colon of its own
        bool ReadPlace(StringView text, ShaderDiagnostic& diagnostic) {
            const size_t columnStart = text.rfind(':');
            if (columnStart == StringView::npos || columnStart == 0) {
                return false;
            }
            const size_t lineStart = text.rfind(':', columnStart - 1);
            if (lineStart == StringView::npos || lineStart == 0) {
                return false;
            }
            const Optional<uint32_t> line = StringUtils::ParseNumber<uint32_t>(text.substr(lineStart + 1, columnStart - lineStart - 1));
            const Optional<uint32_t> column = StringUtils::ParseNumber<uint32_t>(text.substr(columnStart + 1));
            if (!line || !column) {
                return false;
            }
            diagnostic.file = Bounded(text.substr(0, lineStart));
            diagnostic.line = *line;
            diagnostic.column = *column;
            return true;
        }

        /// What the compiler writes after the carets under the source, empty when the line is no such one
        StringView MarkerLabel(StringView line) {
            const size_t gutter = line.find(kGutter);
            if (gutter == StringView::npos) {
                return {};
            }
            const StringView under = AsciiText::TrimWhitespace(line.substr(gutter + 1));
            if (under.empty() || under.front() != kMarker) {
                return {};
            }
            const size_t label = under.find_first_not_of(kMarker);
            return label == StringView::npos ? StringView() : AsciiText::TrimWhitespace(under.substr(label));
        }

        /// The header's words and what the label under the source adds to them
        String Combine(StringView header, StringView label) {
            if (label.starts_with(header)) {
                return Bounded(label);
            }
            return Bounded(Format("{}: {}", header, label));
        }

        void AddCompilerErrors(StringView text, StringView descriptorFile, Vector<ShaderDiagnostic>& diagnostics) {
            // What the last error still waits for: its `-->` line, then the label under the source
            bool wantsPlace = false;
            bool wantsLabel = false;
            String header;
            while (!text.empty()) {
                const size_t end = text.find('\n');
                StringView line = text.substr(0, end);
                text = end == StringView::npos ? StringView() : text.substr(end + 1);
                if (IsSourceLine(line)) {
                    if (const StringView label = MarkerLabel(line); wantsLabel && !label.empty()) {
                        diagnostics.back().message = Combine(header, label);
                        wantsLabel = false;
                    }
                    continue;
                }
                if (const Optional<StringView> words = ErrorHeader(line)) {
                    if (diagnostics.size() == kMaxShaderDiagnostics) {
                        return;
                    }
                    header = String(*words);
                    diagnostics.push_back({String(descriptorFile), 0, 0, Bounded(header)});
                    wantsPlace = true;
                    wantsLabel = false;
                    continue;
                }
                line = AsciiText::TrimWhitespace(line);
                if (wantsPlace && line.starts_with(kPlaceArrow) && ReadPlace(line.substr(kPlaceArrow.size()), diagnostics.back())) {
                    wantsPlace = false;
                    wantsLabel = true;
                } else if (std::ranges::any_of(kOtherSeverities, [&](StringView severity) { return line.starts_with(severity); })) {
                    // The places that follow belong to that block, not to the error
                    wantsPlace = false;
                    wantsLabel = false;
                }
            }
        }

        /// The finding as it is, with the line a descriptor finding ends with taken out of the words
        ShaderDiagnostic WholeFinding(StringView text, StringView descriptorFile) {
            ShaderDiagnostic diagnostic{String(descriptorFile), 0, 0, {}};
            text = AsciiText::TrimWhitespace(text);
            if (const size_t open = text.rfind(kDescriptorLineOpen); open != StringView::npos && text.ends_with(")")) {
                const size_t digits = open + kDescriptorLineOpen.size();
                if (const Optional<uint32_t> line = StringUtils::ParseNumber<uint32_t>(text.substr(digits, text.size() - digits - 1))) {
                    diagnostic.line = *line;
                    text = text.substr(0, open);
                }
            }
            diagnostic.message = Bounded(text);
            return diagnostic;
        }

    }  // namespace

    Vector<ShaderDiagnostic> ParseShaderDiagnostics(StringView finding, StringView descriptorFile) {
        if (!descriptorFile.empty() && finding.starts_with(descriptorFile) && finding.substr(descriptorFile.size()).starts_with(": ")) {
            finding = finding.substr(descriptorFile.size() + 2);
        }
        Vector<ShaderDiagnostic> diagnostics;
        AddCompilerErrors(finding, descriptorFile, diagnostics);
        if (diagnostics.empty()) {
            diagnostics.push_back(WholeFinding(finding, descriptorFile));
        }
        return diagnostics;
    }

}  // namespace BECore
