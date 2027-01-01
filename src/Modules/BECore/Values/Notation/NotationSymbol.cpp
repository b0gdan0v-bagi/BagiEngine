#include "NotationSymbol.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kMicroSign = "µ";

        constexpr GreekLetter kGreekLetters[] = {
            {"alpha", "α", "\\alpha"},   {"beta", "β", "\\beta"},       {"gamma", "γ", "\\gamma"},   {"delta", "δ", "\\delta"}, {"epsilon", "ε", "\\varepsilon"},
            {"zeta", "ζ", "\\zeta"},     {"eta", "η", "\\eta"},         {"theta", "θ", "\\theta"},   {"iota", "ι", "\\iota"},   {"kappa", "κ", "\\kappa"},
            {"lambda", "λ", "\\lambda"}, {"mu", "μ", "\\mu"},           {"nu", "ν", "\\nu"},         {"xi", "ξ", "\\xi"},       {"omicron", "ο", "o"},
            {"pi", "π", "\\pi"},         {"rho", "ρ", "\\rho"},         {"sigma", "σ", "\\sigma"},   {"tau", "τ", "\\tau"},     {"upsilon", "υ", "\\upsilon"},
            {"phi", "φ", "\\varphi"},    {"chi", "χ", "\\chi"},         {"psi", "ψ", "\\psi"},       {"omega", "ω", "\\omega"}, {"Gamma", "Γ", "\\Gamma"},
            {"Delta", "Δ", "\\Delta"},   {"Theta", "Θ", "\\Theta"},     {"Lambda", "Λ", "\\Lambda"}, {"Xi", "Ξ", "\\Xi"},       {"Pi", "Π", "\\Pi"},
            {"Sigma", "Σ", "\\Sigma"},   {"Upsilon", "Υ", "\\Upsilon"}, {"Phi", "Φ", "\\Phi"},       {"Psi", "Ψ", "\\Psi"},     {"Omega", "Ω", "\\Omega"},
        };

        bool IsLetters(StringView text) {
            for (const char c : text) {
                if (!AsciiText::IsAlpha(c)) {
                    return false;
                }
            }
            return !text.empty();
        }

        bool IsLettersAndDigits(StringView text) {
            for (const char c : text) {
                if (!AsciiText::IsAlpha(c) && !AsciiText::IsDigit(c)) {
                    return false;
                }
            }
            return !text.empty();
        }

        void AppendPart(String& out, StringView part) {
            const GreekLetter* greek = FindGreekLetter(part);
            const StringView shown = greek != nullptr ? greek->letter : part;
            out.append(shown.data(), shown.size());
        }

        /// The part of @p text before the first @p separator, taken off it with the separator
        StringView TakePart(StringView& text, char separator) {
            const size_t at = text.find(separator);
            const StringView part = text.substr(0, at);
            text = at == StringView::npos ? StringView{} : text.substr(at + 1);
            return part;
        }

    }  // namespace

    const GreekLetter* FindGreekLetter(StringView text) {
        if (text == kMicroSign) {
            return FindGreekLetter("mu");
        }
        for (const GreekLetter& letter : kGreekLetters) {
            if (letter.name == text || letter.letter == text) {
                return &letter;
            }
        }
        return nullptr;
    }

    std::expected<NotationNode, String> ParseSymbol(StringView text) {
        if (text.size() > SymbolLimits::kMaxTextBytes) {
            return std::unexpected(Format("a symbol is at most {} bytes long", SymbolLimits::kMaxTextBytes));
        }
        const size_t underscore = text.find('_');
        const StringView base = text.substr(0, underscore);
        NotationNode symbol;
        symbol.kind = NotationKind::Symbol;
        if (FindGreekLetter(base) == nullptr && !IsLetters(base)) {
            return std::unexpected(String("a symbol is 'base' or 'base_sub', and the base is ASCII letters or one Greek letter, by its name or as itself"));
        }
        AppendPart(symbol.text, base);
        if (underscore == StringView::npos) {
            return symbol;
        }
        StringView rest = text.substr(underscore + 1);
        // A part follows every comma, so a trailing one leaves an empty part
        for (bool more = true; more;) {
            more = rest.find(',') != StringView::npos;
            const StringView part = TakePart(rest, ',');
            if (FindGreekLetter(part) == nullptr && !IsLettersAndDigits(part)) {
                return std::unexpected(String("the subscript of a symbol is letters and digits, in parts separated by ','; a symbol has one '_'"));
            }
            if (!symbol.subscript.empty()) {
                symbol.subscript.push_back(',');
            }
            AppendPart(symbol.subscript, part);
        }
        return symbol;
    }

    NotationNode NameSymbol(StringView name) {
        NotationNode symbol;
        symbol.kind = NotationKind::Symbol;
        for (StringView rest = name; !rest.empty();) {
            const StringView part = TakePart(rest, '_');
            if (part.empty()) {
                continue;
            }
            if (symbol.text.empty()) {
                AppendPart(symbol.text, part);
                continue;
            }
            if (!symbol.subscript.empty()) {
                symbol.subscript.push_back(',');
            }
            AppendPart(symbol.subscript, part);
        }
        // A name of nothing but '_'
        if (symbol.text.empty()) {
            symbol.text = String(name);
        }
        return symbol;
    }

}  // namespace BECore
