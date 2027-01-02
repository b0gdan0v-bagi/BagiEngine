#include "NotationLatex.h"

#include <BECore/Utils/AsciiText.h>
#include <BECore/Values/Notation/NotationSymbol.h>

namespace BECore {

    namespace {

        /// The functions LaTeX sets by a command of their own
        constexpr StringView kLatexFunctions[] = {"sin", "cos", "tan", "arcsin", "arccos", "arctan", "ln", "log", "min", "max"};

        constexpr StringView kDegree = "°";

        class LatexWriter {
        public:
            void Write(const NotationNode& node) {
                switch (node.kind) {
                    case NotationKind::Number:
                        Append(node.text);
                        return;
                    case NotationKind::Symbol:
                        WriteSymbol(node);
                        return;
                    case NotationKind::Word:
                        WriteWord(node.text);
                        return;
                    case NotationKind::Sign:
                        Append(SignText(node.sign));
                        return;
                    case NotationKind::Row:
                        for (const NotationNode& child : node.children) {
                            Write(child);
                        }
                        return;
                    case NotationKind::Fraction:
                        Append("\\frac{");
                        Write(node.children[0]);
                        Append("}{");
                        Write(node.children[1]);
                        Append("}");
                        return;
                    case NotationKind::Power:
                        WritePower(node);
                        return;
                    case NotationKind::Root:
                        Append("\\sqrt{");
                        Write(node.children[0]);
                        Append("}");
                        return;
                    case NotationKind::Fence:
                        Open(node.fence);
                        Write(node.children[0]);
                        Close(node.fence);
                        return;
                    case NotationKind::Function:
                        WriteFunction(node);
                        return;
                    case NotationKind::Quantity:
                        WriteQuantity(node);
                        return;
                }
            }

            [[nodiscard]] String Take() {
                return std::move(_out);
            }

        private:
            /// A letter right after a command would be read as part of its name
            void Append(StringView text) {
                if (!text.empty() && AsciiText::IsAlpha(text.front()) && EndsWithCommand()) {
                    _out.push_back(' ');
                }
                _out.append(text.data(), text.size());
            }

            [[nodiscard]] bool EndsWithCommand() const {
                size_t at = _out.size();
                while (at > 0 && AsciiText::IsAlpha(_out[at - 1])) {
                    --at;
                }
                return at < _out.size() && at > 0 && _out[at - 1] == '\\';
            }

            static StringView SignText(NotationSign sign) {
                switch (sign) {
                    case NotationSign::Plus:
                        return " + ";
                    case NotationSign::Minus:
                        return " - ";
                    case NotationSign::Dot:
                        return " \\cdot ";
                    case NotationSign::Slash:
                        return "/";
                    case NotationSign::Negate:
                        return "-";
                    case NotationSign::Not:
                        return "\\lnot ";
                    case NotationSign::And:
                        return " \\land ";
                    case NotationSign::Or:
                        return " \\lor ";
                    case NotationSign::Equal:
                        return " = ";
                    case NotationSign::NotEqual:
                        return " \\neq ";
                    case NotationSign::Less:
                        return " < ";
                    case NotationSign::LessEqual:
                        return " \\le ";
                    case NotationSign::Greater:
                        return " > ";
                    case NotationSign::GreaterEqual:
                        return " \\ge ";
                    case NotationSign::Cross:
                        return " \\times ";
                    case NotationSign::DoubleDot:
                        return " : ";
                }
                return {};
            }

            /// The text of a symbol or a name: a Greek letter as its command, `_` escaped
            void AppendLetters(StringView text) {
                if (const GreekLetter* greek = FindGreekLetter(text)) {
                    Append(greek->latex);
                    return;
                }
                for (const char c : text) {
                    if (c == '_') {
                        Append("\\_");
                    } else {
                        Append(StringView(&c, 1));
                    }
                }
            }

            void WriteSymbol(const NotationNode& node) {
                // One letter is italic by itself; several would be spaced as a product
                const bool word = node.text.size() > 1 && FindGreekLetter(node.text) == nullptr;
                if (word) {
                    Append("\\mathit{");
                }
                AppendLetters(node.text);
                if (word) {
                    Append("}");
                }
                if (node.subscript.empty()) {
                    return;
                }
                Append("_{");
                StringView rest = node.subscript;
                while (true) {
                    const size_t comma = rest.find(',');
                    const StringView part = rest.substr(0, comma);
                    const bool component = node.hasComponent && comma == StringView::npos;
                    const bool upright = !component && part.size() > 1 && FindGreekLetter(part) == nullptr && HasLetter(part);
                    if (upright) {
                        Append("\\mathrm{");
                    }
                    AppendLetters(part);
                    if (upright) {
                        Append("}");
                    }
                    if (comma == StringView::npos) {
                        break;
                    }
                    Append(",");
                    rest = rest.substr(comma + 1);
                }
                Append("}");
            }

            static bool HasLetter(StringView text) {
                for (const char c : text) {
                    if (AsciiText::IsAlpha(c)) {
                        return true;
                    }
                }
                return false;
            }

            void WriteWord(StringView text) {
                if (text == "%") {
                    Append("\\%");
                    return;
                }
                if (text == kDegree) {
                    Append("{}^{\\circ}");
                    return;
                }
                Append("\\mathrm{");
                // The two letters of a unit that are not ASCII, a prefix or a whole symbol
                constexpr StringView kMicro = "µ";
                constexpr StringView kOhm = "Ω";
                if (text.starts_with(kMicro)) {
                    Append("\\mu");
                    text.remove_prefix(kMicro.size());
                }
                if (text.ends_with(kOhm)) {
                    text.remove_suffix(kOhm.size());
                    Append(text);
                    Append("\\Omega");
                } else {
                    Append(text);
                }
                Append("}");
            }

            void WritePower(const NotationNode& node) {
                const NotationNode& base = node.children[0];
                // The degree is a superscript itself, and LaTeX refuses a second one on it
                const bool grouped = base.kind == NotationKind::Word && base.text == kDegree;
                if (grouped) {
                    Append("{");
                }
                Write(base);
                if (grouped) {
                    Append("}");
                }
                Append("^{");
                Write(node.children[1]);
                Append("}");
            }

            void Open(NotationFence fence) {
                switch (fence) {
                    case NotationFence::Parentheses:
                        Append("\\left(");
                        return;
                    case NotationFence::Bars:
                        Append("\\left|");
                        return;
                    case NotationFence::Floor:
                        Append("\\left\\lfloor");
                        return;
                    case NotationFence::Ceiling:
                        Append("\\left\\lceil");
                        return;
                }
            }

            void Close(NotationFence fence) {
                switch (fence) {
                    case NotationFence::Parentheses:
                        Append("\\right)");
                        return;
                    case NotationFence::Bars:
                        Append("\\right|");
                        return;
                    case NotationFence::Floor:
                        Append("\\right\\rfloor");
                        return;
                    case NotationFence::Ceiling:
                        Append("\\right\\rceil");
                        return;
                }
            }

            void WriteFunction(const NotationNode& node) {
                bool known = false;
                for (const StringView name : kLatexFunctions) {
                    known = known || name == node.text;
                }
                Append(known ? "\\" : "\\operatorname{");
                if (known) {
                    _out.append(node.text.data(), node.text.size());
                } else {
                    AppendLetters(node.text);
                    Append("}");
                }
                if (!node.subscript.empty()) {
                    Append("_{");
                    Append(node.subscript);
                    Append("}");
                }
                Open(NotationFence::Parentheses);
                for (size_t i = 0; i < node.children.size(); ++i) {
                    if (i > 0) {
                        Append(", ");
                    }
                    Write(node.children[i]);
                }
                Close(NotationFence::Parentheses);
            }

            void WriteQuantity(const NotationNode& node) {
                Write(node.children[0]);
                const NotationNode& unit = node.children[1];
                if (!StartsWithDegree(unit)) {
                    Append("\\,");
                }
                Write(unit);
            }

            String _out;
        };

    }  // namespace

    String WriteLatex(const NotationNode& node) {
        LatexWriter writer;
        writer.Write(node);
        return writer.Take();
    }

}  // namespace BECore
