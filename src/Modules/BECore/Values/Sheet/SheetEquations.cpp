#include "SheetEquations.h"

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Programs/ExprParser.h>
#include <BECore/Values/Sheet/SheetLibrary.h>

namespace BECore {

    namespace {

        /// A symbol as written, or the one the name gives: a sheet with errors may hold a text that is none
        NotationNode SymbolOf(StringView name, StringView symbol) {
            if (!symbol.empty()) {
                if (auto parsed = ParseSymbol(symbol); parsed.has_value()) {
                    return std::move(*parsed);
                }
            }
            return NameSymbol(name);
        }

        NotationNode Quantity(double value, const SheetRow& row) {
            const String number = FormatSheetNumber(value, row.digits);
            Optional<NotationNode> quantity = MakeQuantity(number, row.unit);
            return quantity ? std::move(*quantity) : MakeNumber(number);
        }

        NotationNode Related(const NotationNode& left, NotationSign sign, NotationNode right) {
            return MakeRow({left, MakeSign(sign), std::move(right)});
        }

        /// The builder fences inside a formula only, and `x = a < b` would read as a chain
        bool IsLooserThanEquals(const ExprNode& node) {
            if (node.kind != ExprNodeKind::Binary) {
                return false;
            }
            switch (node.operation) {
                case ProgramOperation::Eq:
                case ProgramOperation::Ne:
                case ProgramOperation::Lt:
                case ProgramOperation::Le:
                case ProgramOperation::Gt:
                case ProgramOperation::Ge:
                case ProgramOperation::And:
                case ProgramOperation::Or:
                    return true;
                default:
                    return false;
            }
        }

        void SetFormula(SheetEquation& out, StringView expr, const SheetDocument& document, Span<const SheetRow> rows) {
            const ScratchScope scratch;
            const auto ast = ParseExpression(expr);
            if (!ast.has_value()) {
                return;
            }
            const auto symbol = [&document](StringView name) {
                for (const SheetInput& input : document.inputs) {
                    if (StringView(input.name) == name) {
                        return SymbolOf(name, input.symbol);
                    }
                }
                for (const SheetFormula& formula : document.formulas) {
                    if (StringView(formula.name) == name) {
                        return SymbolOf(name, formula.symbol);
                    }
                }
                return NameSymbol(name);
            };
            Optional<NotationNode> written = BuildNotation(*ast, symbol);
            if (!written) {
                return;
            }
            if (IsLooserThanEquals((*ast)[ast->root])) {
                NotationNode fence;
                fence.kind = NotationKind::Fence;
                fence.children.push_back(std::move(*written));
                written = std::move(fence);
            }
            out.equation = Related(out.symbol, NotationSign::Equal, std::move(*written));
            if (rows.empty()) {
                return;
            }
            out.numbers = BuildNotation(*ast, [&rows, &symbol](StringView name) {
                for (const SheetRow& row : rows) {
                    if (StringView(row.name) == name) {
                        return Quantity(row.value, row);
                    }
                }
                return symbol(name);
            });
        }

        Optional<SheetLimitEquation> LimitOf(const Optional<SheetLimit>& limit, bool isMaximum, const NotationNode& symbol, const SheetRow& row) {
            if (!limit.has_value()) {
                return std::nullopt;
            }
            const NotationSign kept = isMaximum ? NotationSign::LessEqual : NotationSign::GreaterEqual;
            const NotationSign broken = isMaximum ? NotationSign::Greater : NotationSign::Less;
            SheetLimitEquation out;
            out.relation = Related(symbol, limit->ok ? kept : broken, Quantity(limit->bound, row));
            out.margin = Quantity(limit->margin, row);
            if (limit->factor.has_value()) {
                out.factor = MakeNumber(FormatSheetNumber(*limit->factor, row.digits));
            }
            out.ok = limit->ok;
            return out;
        }

    }  // namespace

    Vector<SheetEquation> BuildSheetEquations(const SheetDocument& document, Span<const SheetRow> rows) {
        const size_t count = document.inputs.size() + document.formulas.size();
        ASSERT(rows.empty() || rows.size() == count);
        Vector<SheetEquation> equations;
        equations.reserve(count);
        const auto add = [&](StringView name, StringView symbol, const String* expr) {
            const size_t index = equations.size();
            SheetEquation& out = equations.emplace_back();
            out.symbol = SymbolOf(name, symbol);
            if (expr != nullptr) {
                SetFormula(out, *expr, document, rows);
            }
            if (index < rows.size()) {
                const SheetRow& row = rows[index];
                out.value = Quantity(row.value, row);
                out.min = LimitOf(row.min, false, out.symbol, row);
                out.max = LimitOf(row.max, true, out.symbol, row);
            }
        };
        for (const SheetInput& input : document.inputs) {
            add(input.name, input.symbol, nullptr);
        }
        for (const SheetFormula& formula : document.formulas) {
            add(formula.name, formula.symbol, &formula.expr);
        }
        return equations;
    }

}  // namespace BECore
