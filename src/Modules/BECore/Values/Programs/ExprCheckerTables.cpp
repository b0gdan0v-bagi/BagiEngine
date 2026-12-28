#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Values/Programs/ExprCheckerImpl.h>
#include <cmath>

namespace BECore {

    namespace ExprImpl {

        TypedResult Checker::CheckTableIndex(ExprNodeId indexSource, const String& subject) {
            const TypedResult index = Check(indexSource, ProgramType::Int32);
            if (!index.has_value() || TypeOf(*index) == ProgramType::Int32) {
                return index;
            }
            const String convert = IsNumberType(TypeOf(*index).program) ? "; convert it with int(x)" : "";
            return Refuse(_ast[indexSource].column, Format("{} needs an int as its index, but it is {}{}", subject, Typed(TypeOf(*index)), convert));
        }

        TypedResult Checker::CheckTable(const ExprNode& node, Optional<ExprType> hint) {
            const String subject = Format("the function '{}'", kTableFunction);
            if (node.argumentCount < 2) {
                return Refuse(node.column, Format("{} takes an index and at least one entry, as at(i, e0, e1, ...), but {} {} given", subject, node.argumentCount,
                                                  node.argumentCount == 1 ? "argument is" : "arguments are"));
            }
            const size_t entryCount = node.argumentCount - 1;
            if (entryCount > kMaxTableEntries) {
                return Refuse(node.column, Format("{} has {} entries, but a table has at most {}", subject, entryCount, kMaxTableEntries));
            }
            const ExprNodeId indexSource = _ast.arguments[node.firstArgument];
            const TypedResult index = CheckTableIndex(indexSource, subject);
            if (!index.has_value()) {
                return index;
            }
            ArenaVector<ExprNodeId> sources;
            sources.reserve(entryCount);
            for (size_t i = 0; i < entryCount; ++i) {
                sources.push_back(_ast.arguments[node.firstArgument + 1 + i]);
            }
            auto entries = CheckSameType(sources, hint, subject);
            if (!entries.has_value()) {
                return std::unexpected(entries.error());
            }
            TypedNode table;
            table.kind = TypedNodeKind::Operation;
            table.type = TypeOf((*entries)[0]);
            table.opcode = Opcode::LoadTable;
            table.column = node.column;
            table.operands[table.operandCount++] = *index;
            table.entries = std::move(*entries);
            return Emit(std::move(table));
        }

        std::expected<RegisterImage, String> Checker::NamedTableEntry(StringView name, size_t index, double value, ProgramType type) {
            const auto refuse = [&](StringView why) { return std::unexpected(Format("the table '{}' holds {} at entry {}, which is {}", name, value, index, why)); };
            switch (type) {
                case ProgramType::Double:
                    return ImageOf<double>(value);
                case ProgramType::Float:
                    if (std::isfinite(value) && std::abs(value) > static_cast<double>(std::numeric_limits<float>::max())) {
                        return refuse("out of the range of a float");
                    }
                    return ImageOf<float>(static_cast<float>(value));
                case ProgramType::Int32:
                case ProgramType::Int64: {
                    // 2^31 and 2^63 are the first values past the range, and exact in a double
                    const double limit = type == ProgramType::Int32 ? static_cast<double>(kInt32MagnitudeLimit) : static_cast<double>(kInt64MagnitudeLimit);
                    if (!std::isfinite(value) || std::trunc(value) != value) {
                        return refuse(Format("no whole number, and {} needs one; round it in the table or ask for a float", Typed(type)));
                    }
                    if (value < -limit || value >= limit) {
                        return refuse(Format("out of the range of {}", Typed(type)));
                    }
                    return type == ProgramType::Int32 ? ImageOf<int32_t>(static_cast<int32_t>(value)) : ImageOf<int64_t>(static_cast<int64_t>(value));
                }
                default:
                    return std::unexpected(String("not a number type"));
            }
        }

        TypedResult Checker::CheckNamedTable(const ExprNode& node, Optional<ExprType> hint) {
            const String subject = Format("the function '{}'", kNamedTableFunction);
            if (node.argumentCount != 2) {
                return Refuse(node.column, Format("{} takes the name of a table and an index, as {}('Name', i), but {} {} given", subject, kNamedTableFunction, node.argumentCount,
                                                  node.argumentCount == 1 ? "argument is" : "arguments are"));
            }
            const ExprNodeId nameSource = _ast.arguments[node.firstArgument];
            const ExprNodeId indexSource = _ast.arguments[node.firstArgument + 1];
            if (_ast[nameSource].kind != ExprNodeKind::String) {
                return Refuse(_ast[nameSource].column, Format("{} needs the name of the table as a 'text' literal, as {}('Name', i)", subject, kNamedTableFunction));
            }
            const String name(_ast[nameSource].text.data(), _ast[nameSource].text.size());
            if (hint.has_value() && !IsNumberType(hint->program)) {
                return Refuse(node.column, Format("{} gives a number, but {} is needed here: a named table holds numbers, use at(i, ...) for other types", subject, Typed(*hint)));
            }
            const ProgramType type = hint.has_value() ? hint->program : ProgramType::Double;
            if (_options.tables == nullptr) {
                return Refuse(node.column,
                              Format("the table '{}' is named, but no tables are declared where this formula is read: open a ValueLinkScope with UseTables, or pass CompileOptions::tables", name));
            }
            const Optional<Span<const double>> found = _options.tables->Find(name);
            if (!found.has_value()) {
                Vector<String> known;
                _options.tables->Names(known);
                const String hintText = IDeserializer::MakeDidYouMeanHint(name, {&known});
                return Refuse(_ast[nameSource].column, Format("there is no table '{}'{}; the tables are: {}", name, hintText, known.empty() ? String("none") : StringUtils::Join(known, ", ")));
            }
            if (found->empty()) {
                return Refuse(_ast[nameSource].column, Format("the table '{}' is empty", name));
            }
            if (found->size() > kMaxTableEntries) {
                return Refuse(_ast[nameSource].column, Format("the table '{}' has {} entries, but a table has at most {}", name, found->size(), kMaxTableEntries));
            }
            const TypedResult index = CheckTableIndex(indexSource, subject);
            if (!index.has_value()) {
                return index;
            }
            TypedNode table;
            table.kind = TypedNodeKind::Operation;
            table.type = type;
            table.opcode = Opcode::LoadTable;
            table.column = node.column;
            table.operands[table.operandCount++] = *index;
            table.entries.reserve(found->size());
            for (size_t i = 0; i < found->size(); ++i) {
                const auto image = NamedTableEntry(name, i, (*found)[i], type);
                if (!image.has_value()) {
                    return Refuse(_ast[nameSource].column, image.error());
                }
                TypedNode entry;
                entry.type = type;
                entry.constant = *image;
                entry.column = node.column;
                table.entries.push_back(Emit(std::move(entry)));
            }
            return Emit(std::move(table));
        }

    }  // namespace ExprImpl

}  // namespace BECore
