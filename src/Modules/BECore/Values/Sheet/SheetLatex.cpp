#include "SheetLatex.h"

#include <BECore/Utils/AsciiText.h>
#include <BECore/Values/Notation/NotationLatex.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Sheet/SheetEquations.h>

namespace BECore {

    namespace {

        /// pdfTeX takes Cyrillic through T2A, the other engines through a font that has it
        constexpr StringView kPreamble = R"(\documentclass{article}
\usepackage{iftex}
\ifPDFTeX
  \usepackage[utf8]{inputenc}
  \usepackage[T1,T2A]{fontenc}
\else
  \usepackage{fontspec}
  \setmainfont{cmunrm.otf}[BoldFont=cmunbx.otf]
\fi
\usepackage{amsmath}
\allowdisplaybreaks

\begin{document}
)";

        constexpr StringView kEnd = "\n\\end{document}\n";

        /// The two bytes a Greek letter takes in UTF-8
        constexpr size_t kGreekBytes = 2;

        /// A text of a file as LaTeX text: nothing in it is read as a command
        String Escaped(StringView text) {
            String out;
            for (size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                switch (c) {
                    case '#':
                    case '$':
                    case '%':
                    case '&':
                    case '_':
                    case '{':
                    case '}':
                        out.push_back('\\');
                        out.push_back(c);
                        continue;
                    case '~':
                        out += "\\textasciitilde{}";
                        continue;
                    case '^':
                        out += "\\textasciicircum{}";
                        continue;
                    case '\\':
                        out += "\\textbackslash{}";
                        continue;
                    default:
                        break;
                }
                if (AsciiText::IsControl(c)) {
                    out.push_back(' ');
                    continue;
                }
                // pdfTeX has no Greek in a text font
                if ((static_cast<uint8_t>(c) & 0x80) != 0 && i + 1 < text.size()) {
                    if (const GreekLetter* greek = FindGreekLetter(text.substr(i, kGreekBytes))) {
                        out += Format("\\ensuremath{{{}}}", greek->latex);
                        i += kGreekBytes - 1;
                        continue;
                    }
                }
                out.push_back(c);
            }
            return out;
        }

        String LimitLine(const SheetLimitEquation& limit) {
            String line = WriteLatex(limit.relation);
            line += Format(" \\quad \\text{{margin }} {}", WriteLatex(limit.margin));
            if (limit.factor) {
                line += Format(",\\ \\text{{factor }} {}", WriteLatex(*limit.factor));
            }
            return line;
        }

    }  // namespace

    String SheetToLatex(const LoadedSheet& sheet) {
        const Vector<SheetEquation> equations = BuildSheetEquations(sheet.document, Span<const SheetRow>(sheet.rows.data(), sheet.rows.size()));
        const size_t inputs = sheet.document.inputs.size();

        String out(kPreamble);
        out += Format("\n\\section*{{{}}}\n", Escaped(sheet.name.ToStringView()));

        if (inputs > 0) {
            out += "\n\\subsection*{Inputs}\n\\begin{tabular}{lll}\n";
            for (size_t i = 0; i < inputs && i < sheet.rows.size(); ++i) {
                out += Format("${}$ & ${}$ & {} \\\\\n", WriteLatex(equations[i].symbol), WriteLatex(*equations[i].value), Escaped(sheet.rows[i].title));
            }
            out += "\\end{tabular}\n";
        }

        if (inputs < sheet.rows.size()) {
            out += "\n\\subsection*{Formulas}\n";
            for (size_t i = inputs; i < sheet.rows.size(); ++i) {
                const SheetEquation& equation = equations[i];
                const SheetRow& row = sheet.rows[i];
                if (!row.title.empty()) {
                    out += Format("\n\\noindent {}\n", Escaped(row.title));
                }
                out += Format("\\begin{{align*}}\n{} &= ", WriteLatex(equation.symbol));
                if (equation.equation && equation.numbers) {
                    // The right side alone, so that the lines align at their `=`
                    out += WriteLatex(equation.equation->children.back());
                    out += Format(" \\\\\n  &= {}", WriteLatex(*equation.numbers));
                } else {
                    out += Format("\\text{{\\texttt{{{}}}}}", Escaped(row.expr));
                }
                out += Format(" \\\\\n  &= {}\n\\end{{align*}}\n", WriteLatex(*equation.value));
            }
        }

        String limits;
        for (const SheetEquation& equation : equations) {
            for (const Optional<SheetLimitEquation>* limit : {&equation.min, &equation.max}) {
                if (limit->has_value()) {
                    if (!limits.empty()) {
                        limits += " \\\\\n";
                    }
                    limits += LimitLine(**limit);
                }
            }
        }
        if (!limits.empty()) {
            out += Format("\n\\subsection*{{Limits}}\n\\begin{{gather*}}\n{}\n\\end{{gather*}}\n", limits);
        }

        out.append(kEnd.data(), kEnd.size());
        return out;
    }

}  // namespace BECore
