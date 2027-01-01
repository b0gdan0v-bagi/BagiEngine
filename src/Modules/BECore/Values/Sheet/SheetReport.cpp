#include "SheetReport.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Values/Notation/NotationLatex.h>
#include <BECore/Values/Sheet/SheetEquations.h>

namespace BECore {

    namespace {

        constexpr StringView kOpen = "{{";
        constexpr StringView kClose = "}}";

        struct Placeholder {
            StringView sheet;
            StringView name;
            /// Empty for the value
            StringView form;
            /// The bytes from the first brace to the last
            size_t length = 0;
        };

        /// A config name may hold '-' and letters that are not ASCII
        bool IsSheetNameCharacter(char c) {
            return AsciiText::IsIdentifierPart(c) || c == '-' || (static_cast<uint8_t>(c) & 0x80) != 0;
        }

        bool IsFormCharacter(char c) {
            return AsciiText::IsAlpha(c) || c == '.';
        }

        /// The placeholder @p text starts with; nullopt when what starts there has another shape
        Optional<Placeholder> ReadPlaceholder(StringView text) {
            size_t at = 0;
            const auto skip = [&](StringView literal) {
                if (!text.substr(at).starts_with(literal)) {
                    return false;
                }
                at += literal.size();
                return true;
            };
            const auto blanks = [&] {
                while (at < text.size() && AsciiText::IsBlank(text[at])) {
                    ++at;
                }
            };
            const auto run = [&](bool (*accepts)(char)) {
                const size_t from = at;
                while (at < text.size() && accepts(text[at])) {
                    ++at;
                }
                return text.substr(from, at - from);
            };

            Placeholder placeholder;
            if (!skip(kOpen)) {
                return std::nullopt;
            }
            blanks();
            placeholder.sheet = run(&IsSheetNameCharacter);
            if (placeholder.sheet.empty() || !skip(".") || at >= text.size() || !AsciiText::IsIdentifierStart(text[at])) {
                return std::nullopt;
            }
            placeholder.name = run([](char c) { return AsciiText::IsIdentifierPart(c); });
            blanks();
            if (skip(":")) {
                blanks();
                placeholder.form = run(&IsFormCharacter);
                if (placeholder.form.empty()) {
                    return std::nullopt;
                }
                blanks();
            }
            if (!skip(kClose)) {
                return std::nullopt;
            }
            placeholder.length = at;
            return placeholder;
        }

        /// A number for the text of a report: LaTeX sets a minus and a power of ten in math only
        String Number(const String& text, SheetReportFormat format) {
            if (format == SheetReportFormat::Latex && (text.find_first_of("eE") != String::npos || StringView(text).starts_with('-'))) {
                return Format("\\ensuremath{{{}}}", WriteLatex(MakeNumber(text)));
            }
            return text;
        }

        /// The unit of a tree as plain text
        void AppendPlainUnit(String& out, const NotationNode& node) {
            switch (node.kind) {
                case NotationKind::Sign:
                    out += node.sign == NotationSign::Slash ? "/" : "·";
                    return;
                case NotationKind::Power:
                    AppendPlainUnit(out, node.children[0]);
                    out += "^";
                    AppendPlainUnit(out, node.children[1]);
                    return;
                case NotationKind::Fence:
                    out += "(";
                    AppendPlainUnit(out, node.children[0]);
                    out += ")";
                    return;
                default:
                    out += node.text;
                    for (const NotationNode& child : node.children) {
                        AppendPlainUnit(out, child);
                    }
                    return;
            }
        }

        String UnitText(StringView unit, SheetReportFormat format) {
            const Optional<NotationNode> set = MakeUnit(unit);
            if (unit.empty() || !set) {
                return {};
            }
            if (format == SheetReportFormat::Latex) {
                return Format("\\ensuremath{{{}}}", WriteLatex(*set));
            }
            String out;
            AppendPlainUnit(out, *set);
            return out;
        }

        class Filler {
        public:
            Filler(SheetReportFormat format, Span<const LoadedSheet> sheets) : _format(format), _sheets(sheets) {}

            /// What stands for @p placeholder, or why nothing does
            std::expected<String, String> Value(const Placeholder& placeholder) {
                const LoadedSheet* sheet = nullptr;
                for (const LoadedSheet& candidate : _sheets) {
                    if (candidate.name.ToStringView() == placeholder.sheet) {
                        sheet = &candidate;
                    }
                }
                if (sheet == nullptr) {
                    Vector<String> known;
                    for (const LoadedSheet& other : _sheets) {
                        known.emplace_back(other.name.CStr());
                    }
                    return std::unexpected(Format("there is no sheet '{}'{}", ShownClientText(placeholder.sheet), IDeserializer::MakeDidYouMeanHint(placeholder.sheet, {&known})));
                }
                if (!sheet->errors.empty()) {
                    return std::unexpected(Format("sheet '{}' has no values: {}", sheet->name.ToStringView(), sheet->errors.front().text));
                }
                size_t index = 0;
                while (index < sheet->rows.size() && StringView(sheet->rows[index].name) != placeholder.name) {
                    ++index;
                }
                if (index == sheet->rows.size()) {
                    Vector<String> known;
                    for (const SheetRow& row : sheet->rows) {
                        known.push_back(row.name);
                    }
                    return std::unexpected(
                        Format("sheet '{}' has no row '{}'{}", sheet->name.ToStringView(), ShownClientText(placeholder.name), IDeserializer::MakeDidYouMeanHint(placeholder.name, {&known})));
                }
                return Form(*sheet, index, placeholder.form);
            }

        private:
            std::expected<String, String> Form(const LoadedSheet& sheet, size_t index, StringView form) {
                const SheetRow& row = sheet.rows[index];
                if (form.empty()) {
                    return Number(FormatSheetValue(row), _format);
                }
                if (form == "unit") {
                    return UnitText(row.unit, _format);
                }
                if (form == "equation") {
                    return Equation(sheet, index);
                }
                const size_t dot = form.find('.');
                const StringView side = form.substr(0, dot);
                const StringView part = dot == StringView::npos ? StringView() : form.substr(dot + 1);
                if ((side != "max" && side != "min") || (dot != StringView::npos && part != "margin" && part != "factor")) {
                    return std::unexpected(Format("unknown form '{}': a form is unit, equation, max, min, max.margin, max.factor, min.margin or min.factor", ShownClientText(form)));
                }
                const Optional<SheetLimit>& limit = side == "max" ? row.max : row.min;
                if (!limit.has_value()) {
                    return std::unexpected(Format("row '{}.{}' has no {}", sheet.name.ToStringView(), row.name, side));
                }
                if (part == "factor") {
                    if (!limit->factor.has_value()) {
                        return std::unexpected(Format("row '{}.{}' has no {}.factor: the value or the bound is not positive", sheet.name.ToStringView(), row.name, side));
                    }
                    return Number(FormatSheetNumber(*limit->factor, row.digits), _format);
                }
                return Number(FormatSheetNumber(part == "margin" ? limit->margin : limit->bound, row.digits), _format);
            }

            String Equation(const LoadedSheet& sheet, size_t index) {
                if (_equationsOf != &sheet) {
                    _equationsOf = &sheet;
                    _equations = BuildSheetEquations(sheet.document, Span<const SheetRow>(sheet.rows.data(), sheet.rows.size()));
                }
                const SheetEquation& equation = _equations[index];
                // An input has no formula, and its equation is its value
                const String math = equation.equation ? WriteLatex(*equation.equation) : WriteLatex(MakeRow({equation.symbol, MakeSign(NotationSign::Equal), *equation.value}));
                return _format == SheetReportFormat::Latex ? Format("\\[\n{}\n\\]", math) : Format("$${}$$", math);
            }

            SheetReportFormat _format;
            Span<const LoadedSheet> _sheets;
            const LoadedSheet* _equationsOf = nullptr;
            Vector<SheetEquation> _equations;
        };

    }  // namespace

    bool HasSheetPlaceholder(StringView text) {
        for (size_t at = text.find(kOpen); at != StringView::npos; at = text.find(kOpen, at + 1)) {
            if (ReadPlaceholder(text.substr(at))) {
                return true;
            }
        }
        return false;
    }

    std::expected<String, Vector<String>> FillSheetReport(StringView text, SheetReportFormat format, Span<const LoadedSheet> sheets) {
        Filler filler(format, sheets);
        String out;
        Vector<String> problems;
        size_t omitted = 0;
        size_t line = 1;
        size_t at = 0;
        /// What is already copied or replaced
        size_t done = 0;
        while (at < text.size()) {
            if (text[at] == '\n') {
                ++line;
            }
            const Optional<Placeholder> placeholder = text[at] == '{' ? ReadPlaceholder(text.substr(at)) : std::nullopt;
            if (!placeholder) {
                ++at;
                continue;
            }
            const auto value = filler.Value(*placeholder);
            if (!value.has_value()) {
                if (problems.size() < SheetReportLimits::kMaxProblems) {
                    problems.push_back(Format("line {}: {}", line, value.error()));
                } else {
                    ++omitted;
                }
            } else if (problems.empty()) {
                out.append(text.data() + done, at - done);
                out += *value;
                if (out.size() > SheetReportLimits::kMaxOutputBytes) {
                    break;
                }
            }
            at += placeholder->length;
            done = at;
        }
        if (problems.empty()) {
            if (out.size() + (text.size() - done) <= SheetReportLimits::kMaxOutputBytes) {
                out.append(text.data() + done, text.size() - done);
                return out;
            }
            problems.push_back(Format("the filled report is larger than {} bytes", SheetReportLimits::kMaxOutputBytes));
        }
        if (omitted > 0) {
            problems.push_back(Format("{} more problems", omitted));
        }
        return std::unexpected(std::move(problems));
    }

}  // namespace BECore
