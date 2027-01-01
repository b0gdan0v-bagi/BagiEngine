#include "SheetEvaluate.h"

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Values/Formulas/NamedFormulas.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/Programs/ExprParser.h>
#include <BECore/Values/Programs/ProgramCompiler.h>
#include <BECore/Values/Units/UnitCheck.h>
#include <BECore/Values/Units/UnitText.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr StringView kPiName = "pi";

        enum : uint32_t { kNotVisited, kVisiting, kVisited };

        struct Row {
            int32_t index = 0;
            StringView name;
            StringView symbol;
            StringView title;
            StringView unitText;
            StringView expr;
            StringView min;
            StringView max;
            int32_t digits = 0;
            bool isFormula = false;
            /// How a message names the row
            String label;
            /// Empty when the unit text is refused
            Optional<Unit> unit;
            /// In `unit`
            double value = 0.0;
            /// The value is the sheet's. Until then, and after an error, formulas read a placeholder, so that their own mistakes are still found
            bool good = false;
            /// The rows the formula reads
            Vector<uint32_t> reads;
            /// The formula parses and reads only names that exist
            bool readable = false;
            uint32_t visit = kNotVisited;
        };

        class Evaluation {
        public:
            explicit Evaluation(const SheetDocument& document) {
                _rows.reserve(document.inputs.size() + document.formulas.size());
                for (const SheetInput& input : document.inputs) {
                    Row& row = AddRow(input, "input");
                    row.value = input.value;
                }
                for (const SheetFormula& formula : document.formulas) {
                    Row& row = AddRow(formula, "formula");
                    row.expr = formula.expr;
                    row.isFormula = true;
                }
            }

            std::expected<Vector<SheetRow>, Vector<SheetError>> Run() {
                CheckRows();
                // `pi` first, so that no row can stand in for it; the constant of the row `i` is at `i + 1`
                _constants.push_back(CompileConstant{kPiName, std::numbers::pi});
                for (const Row& row : _rows) {
                    _constants.push_back(CompileConstant{row.name, 1.0});
                }
                for (uint32_t i = 0; i < _rows.size(); ++i) {
                    Row& row = _rows[i];
                    if (!row.isFormula) {
                        SetInput(i);
                    } else if (auto reads = ReadNames(row, row.label, row.expr)) {
                        row.reads = std::move(*reads);
                        row.readable = true;
                    }
                }
                for (uint32_t i = 0; i < _rows.size(); ++i) {
                    Visit(i);
                }
                // After every value, so that a bound may read any row, its own included
                Vector<SheetRow> result;
                result.reserve(_rows.size());
                for (const Row& row : _rows) {
                    SheetRow& out = result.emplace_back();
                    out.name = String(row.name);
                    out.symbol = String(row.symbol);
                    out.title = String(row.title);
                    out.unit = String(row.unitText);
                    out.expr = String(row.expr);
                    out.value = row.value;
                    out.digits = row.digits;
                    out.min = Limit(row, row.min, "min", false);
                    out.max = Limit(row, row.max, "max", true);
                }
                if (!_errors.empty()) {
                    return std::unexpected(std::move(_errors));
                }
                return result;
            }

        private:
            template <typename TWritten>
            Row& AddRow(const TWritten& written, StringView kind) {
                Row& row = _rows.emplace_back();
                row.index = static_cast<int32_t>(_rows.size() - 1);
                row.name = written.name;
                row.symbol = written.symbol;
                row.title = written.title;
                row.unitText = written.unit;
                row.min = written.min;
                row.max = written.max;
                row.digits = written.digits;
                row.label = row.name.empty() ? Format("{} #{}", kind, _rows.size()) : Format("{} '{}'", kind, row.name);
                return row;
            }

            void Report(const Row& row, StringView where, const ProgramError& error) {
                _errors.push_back({error.column == 0 ? Format("{}: {}", where, error.message) : Format("{}, column {}: {}", where, error.column, error.message), row.index});
            }

            void Report(const Row& row, StringView where, StringView message) {
                _errors.push_back({Format("{}: {}", where, message), row.index});
            }

            [[nodiscard]] Optional<uint32_t> Find(StringView name) const {
                for (uint32_t i = 0; i < _rows.size(); ++i) {
                    if (_rows[i].name == name) {
                        return i;
                    }
                }
                return std::nullopt;
            }

            [[nodiscard]] String NameProblem(uint32_t index) const {
                const StringView name = _rows[index].name;
                if (name.empty()) {
                    return "a row needs a name";
                }
                if (!IsOneName(name)) {
                    return Format("'{}' cannot name a row: a name is letters, digits and '_' and does not start with a digit", name);
                }
                // The parser reads these two as the literals
                if (name == "true" || name == "false") {
                    return Format("'{}' cannot name a row: it is a literal", name);
                }
                if (name == kPiName) {
                    return Format("'{}' cannot name a row: it is the number pi", name);
                }
                if (const String problem = ReservedWordProblem(name); !problem.empty()) {
                    return Format("the row needs another name: {}", problem);
                }
                if (*Find(name) != index) {
                    return Format("there is a row '{}' already", name);
                }
                return {};
            }

            void CheckRows() {
                for (uint32_t i = 0; i < _rows.size(); ++i) {
                    Row& row = _rows[i];
                    if (const String problem = NameProblem(i); !problem.empty()) {
                        Report(row, row.label, problem);
                    }
                    if (const auto unit = ParseUnit(row.unitText)) {
                        row.unit = *unit;
                    } else {
                        Report(row, Format("{}, unit '{}'", row.label, row.unitText), unit.error());
                    }
                    if (row.digits < 1 || row.digits > SheetLimits::kMaxDigits) {
                        Report(row, row.label, Format("digits is {}, and it is from 1 to {}", row.digits, SheetLimits::kMaxDigits));
                    }
                    if (!row.symbol.empty()) {
                        if (const auto symbol = ParseSymbol(row.symbol); !symbol.has_value()) {
                            Report(row, row.label, Format("symbol: {}", symbol.error()));
                        }
                    }
                }
            }

            void SetInput(uint32_t index) {
                Row& row = _rows[index];
                const double si = row.unit.has_value() ? row.value * row.unit->factor : row.value;
                if (!std::isfinite(si)) {
                    Report(row, row.label, "the value is not a finite number");
                    return;
                }
                _constants[index + 1].value = si;
                row.good = row.unit.has_value();
            }

            /// The rows @p text reads; nullopt with the errors reported when it does not parse or names what a sheet does not have
            Optional<Vector<uint32_t>> ReadNames(const Row& reader, StringView where, StringView text) {
                const ScratchScope scratch;
                const auto ast = ParseExpression(text);
                if (!ast.has_value()) {
                    Report(reader, where, ast.error());
                    return std::nullopt;
                }
                Vector<uint32_t> reads;
                bool known = true;
                for (const ExprNode& node : ast->nodes) {
                    // An operation of an app may read the context, which a sheet does not have: refused before the compile would make a program of it
                    if (node.kind == ExprNodeKind::Call && !ProgramDomain::FindOperations(node.text).empty()) {
                        Report(reader, where, ProgramError{Format("'{}' is an operation of an app: a sheet computes with the functions of the language", node.text), node.column});
                        known = false;
                    }
                    if (node.kind != ExprNodeKind::Name) {
                        continue;
                    }
                    const StringView path = node.text;
                    const StringView name = path.substr(0, path.find('.'));
                    if (name == kPiName) {
                        continue;
                    }
                    if (const Optional<uint32_t> row = Find(name)) {
                        reads.push_back(*row);
                    } else if (ReservedWordProblem(name).empty()) {
                        Vector<String> names{String(kPiName)};
                        for (const Row& other : _rows) {
                            names.push_back(String(other.name));
                        }
                        Report(
                            reader, where,
                            ProgramError{Format("unknown name '{}'{}; a formula reads the inputs and formulas of its sheet by name, and pi", name, IDeserializer::MakeDidYouMeanHint(name, {&names})),
                                         node.column});
                        known = false;
                    }
                }
                if (!known) {
                    return std::nullopt;
                }
                return reads;
            }

            /// Computes the formula of the row and, before it, every formula it reads
            void Visit(uint32_t index) {
                Row& row = _rows[index];
                if (!row.isFormula || row.visit == kVisited) {
                    return;
                }
                if (row.visit == kVisiting) {
                    String cycle;
                    for (auto link = std::find(_chain.begin(), _chain.end(), index); link != _chain.end(); ++link) {
                        cycle += String(_rows[*link].name);
                        cycle += " -> ";
                    }
                    cycle += String(row.name);
                    Report(row, row.label, Format("the formulas make a cycle: {}", cycle));
                    return;
                }
                row.visit = kVisiting;
                _chain.push_back(index);
                for (const uint32_t read : row.reads) {
                    Visit(read);
                }
                _chain.pop_back();
                row.visit = kVisited;
                if (!row.readable) {
                    return;
                }
                if (const Optional<double> value = Compute(row.label, row, row.expr, row.reads)) {
                    _constants[index + 1].value = *value * row.unit->factor;
                    row.value = *value;
                    row.good = true;
                }
            }

            /**
             * What @p text, a formula of the dimension of @p row, computes in the unit of the row. Nullopt when there is no value: an error of its own, which is reported, or one of a
             * row it reads or of the unit, which was
             */
            Optional<double> Compute(StringView where, const Row& row, StringView text, const Vector<uint32_t>& reads) {
                CompileOptions options;
                options.constants = Span<const CompileConstant>(_constants.data(), _constants.size());
                const auto compiled = CompileExpression(text, _declaration, DescribeType<double>(), options);
                if (!compiled.has_value()) {
                    Report(row, where, compiled.error());
                    return std::nullopt;
                }
                if (compiled->kind != CompiledKind::Constant) {
                    Report(row, where, "the formula does not compute a number from the sheet alone");
                    return std::nullopt;
                }
                const bool unitsKnown = std::all_of(reads.begin(), reads.end(), [this](uint32_t read) { return _rows[read].unit.has_value(); });
                if (!row.unit.has_value() || !unitsKnown || !CheckUnits(where, row, text)) {
                    return std::nullopt;
                }
                if (!std::all_of(reads.begin(), reads.end(), [this](uint32_t read) { return _rows[read].good; })) {
                    return std::nullopt;
                }
                double si = 0.0;
                std::memcpy(&si, compiled->constant.bytes.data(), sizeof(si));
                const double value = si / row.unit->factor;
                if (!std::isfinite(value)) {
                    Report(row, where, "the value is not a finite number");
                    return std::nullopt;
                }
                return value;
            }

            bool CheckUnits(StringView where, const Row& row, StringView text) {
                const ScratchScope scratch;
                const auto ast = ParseExpression(text);
                const auto dimension = CheckDimensions(*ast, [this](StringView name) -> Optional<Dimension> {
                    if (name == kPiName) {
                        return Dimension{};
                    }
                    const Optional<uint32_t> read = Find(name);
                    return read.has_value() ? Optional<Dimension>(_rows[*read].unit->dimension) : std::nullopt;
                });
                if (!dimension.has_value()) {
                    Report(row, where, dimension.error());
                    return false;
                }
                if (*dimension != row.unit->dimension) {
                    const String given = dimension->IsNone() ? String("no unit") : DimensionText(*dimension);
                    const String wanted = row.unitText.empty() ? String("the row has no unit") : Format("the unit of the row is '{}'", row.unitText);
                    Report(row, where, ProgramError{Format("the formula gives {}, but {}", given, wanted), (*ast)[ast->root].column});
                    return false;
                }
                return true;
            }

            Optional<SheetLimit> Limit(const Row& row, StringView text, StringView key, bool isMaximum) {
                if (text.empty()) {
                    return std::nullopt;
                }
                const String where = Format("{}, {}", row.label, key);
                Optional<double> bound = StringUtils::ParseNumber<double>(text);
                // `inf` and `nan` are names a row may have
                if (!bound.has_value() || !std::isfinite(*bound)) {
                    const Optional<Vector<uint32_t>> reads = ReadNames(row, where, text);
                    bound = reads.has_value() ? Compute(where, row, text, *reads) : std::nullopt;
                }
                if (!bound.has_value() || !row.good) {
                    return std::nullopt;
                }
                SheetLimit limit;
                limit.bound = *bound;
                limit.margin = isMaximum ? *bound - row.value : row.value - *bound;
                if (!std::isfinite(limit.margin)) {
                    Report(row, where, "the margin is not a finite number");
                    return std::nullopt;
                }
                limit.ok = limit.margin >= 0.0;
                if (row.value > 0.0 && *bound > 0.0) {
                    const double factor = isMaximum ? *bound / row.value : row.value / *bound;
                    if (std::isfinite(factor)) {
                        limit.factor = factor;
                    }
                }
                return limit;
            }

            Vector<Row> _rows;
            Vector<CompileConstant> _constants;
            /// The formulas being computed, the outermost first
            Vector<uint32_t> _chain;
            Vector<SheetError> _errors;
            /// A sheet reads no context
            ContextDecl _declaration;
        };

    }  // namespace

    std::expected<Vector<SheetRow>, Vector<SheetError>> EvaluateSheet(const SheetDocument& document) {
        const size_t count = document.inputs.size() + document.formulas.size();
        if (count > SheetLimits::kMaxRows) {
            return std::unexpected(Vector<SheetError>{{Format("the sheet has {} rows, and there are at most {}", count, SheetLimits::kMaxRows)}});
        }
        return Evaluation(document).Run();
    }

}  // namespace BECore
