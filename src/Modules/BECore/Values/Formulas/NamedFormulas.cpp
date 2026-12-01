#include "NamedFormulas.h"

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Programs/ExprLexer.h>

namespace BECore {

    namespace {

        /// Whether a formula's text reads @p text as one name and nothing else
        bool IsOneName(StringView text) {
            const ScratchScope scratch;
            const auto tokens = LexExpression(text);
            // The last token is the end of the text; the text of the first is the whole of @p text only when nothing surrounds it
            return tokens.has_value() && tokens->size() == 2 && tokens->front().kind == ExprTokenKind::Name && tokens->front().text == text;
        }

    }  // namespace

    std::expected<void, String> NamedFormulas::Add(StringView name, StringView expr) {
        if (name.empty()) {
            return std::unexpected(String("a named formula needs a name"));
        }
        if (!IsOneName(name)) {
            return std::unexpected(Format("'{}' cannot name a formula: a name is letters, digits and '_' and does not start with a digit", name));
        }
        // The parser reads these two names as the literals
        if (name == "true" || name == "false") {
            return std::unexpected(Format("'{}' cannot name a formula: it is a literal", name));
        }
        if (Find(name) != nullptr) {
            return std::unexpected(Format("there is a named formula '{}' already", name));
        }
        if (_entries.size() >= kMaxNamedFormulas) {
            return std::unexpected(Format("'{}' is one named formula too many: there are at most {}", name, kMaxNamedFormulas));
        }
        _entries.push_back(NamedFormula{String(name), String(expr)});
        return {};
    }

    const NamedFormula* NamedFormulas::Find(StringView name) const {
        const auto found = std::find_if(_entries.begin(), _entries.end(), [name](const NamedFormula& formula) { return StringView(formula.name) == name; });
        return found == _entries.end() ? nullptr : &*found;
    }

}  // namespace BECore
