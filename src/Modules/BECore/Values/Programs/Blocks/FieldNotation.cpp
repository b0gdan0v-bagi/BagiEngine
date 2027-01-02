#include "FieldNotation.h"

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Programs/ExprParser.h>

namespace BECore {

    Optional<NotationNode> NotateFieldFormula(const FieldLanguage& language, StringView text, FunctionRef<NotationNode(StringView)> symbol,
                                              FunctionRef<Optional<NotationNode>(StringView name, StringView argument)> operatorNotation) {
        const ScratchScope scope;
        const std::expected<ExprAst, ProgramError> ast = ParseExpression(text);
        if (!ast.has_value()) {
            return std::nullopt;
        }
        const auto isName = [&](StringView name) {
            const auto isVariable = [&](const FieldVariable& variable) { return variable.name == name; };
            const auto isConstant = [&](const CompileConstant& constant) { return constant.name == name; };
            return std::any_of(language.variables.begin(), language.variables.end(), isVariable) || std::any_of(language.constants.begin(), language.constants.end(), isConstant);
        };
        const auto called = [&](StringView name, StringView argument) -> Optional<NotationNode> {
            const auto isCalled = [&](const FieldOperator& call) { return call.name == name && call.argument == argument; };
            if (std::none_of(language.operators.begin(), language.operators.end(), isCalled)) {
                return std::nullopt;
            }
            if (Optional<NotationNode> given = operatorNotation(name, argument)) {
                return given;
            }
            NotationNode function;
            function.kind = NotationKind::Function;
            function.text = String(name);
            if (!argument.empty()) {
                function.children.push_back(symbol(argument));
            }
            return function;
        };
        return BuildFieldNotation(*ast, symbol, isName, called);
    }

    Optional<NotationNode> NotateFieldFormula(const FieldLanguage& language, StringView text) {
        return NotateFieldFormula(language, text, [](StringView name) { return NameSymbol(name); }, [](StringView, StringView) -> Optional<NotationNode> { return std::nullopt; });
    }

}  // namespace BECore
