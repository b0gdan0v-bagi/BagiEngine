#include "ScriptDeclarations.h"

#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIValueText.h>
#include <Luau/Allocator.h>
#include <Luau/Ast.h>
#include <Luau/Parser.h>
#include <LuauHost/ScriptProfiler.h>
#include <LuauHost/ScriptSystem.h>
#include <cmath>

namespace BECore {

    namespace {

        /// A name is a member of `self` and a segment of a property path
        constexpr size_t kMaxFieldNameBytes = 64;
        /// A script of garbage would otherwise report a problem per line
        constexpr size_t kMaxProblems = 32;

        constexpr StringView kFieldsMember = "fields";

        /// Members of an instance that the engine gives or calls, so a field of the name would hide them
        constexpr Array<StringView, 12> kReservedNames = {kFieldsMember, kScriptUnusedName, "component", "find", "on", "node", "spawn", "clone", "emit", "listen", "element", "sceneSystem"};

        bool IsReserved(StringView name) {
            const auto& hooks = EnumUtils<ScriptHook>::Names();
            return eastl::find(hooks.begin(), hooks.end(), name) != hooks.end() || eastl::find(kReservedNames.begin(), kReservedNames.end(), name) != kReservedNames.end();
        }

        bool IsName(StringView name) {
            const auto isLetter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
            if (name.empty() || name.size() > kMaxFieldNameBytes || !isLetter(name.front())) {
                return false;
            }
            for (const char c : name) {
                if (!isLetter(c) && !(c >= '0' && c <= '9')) {
                    return false;
                }
            }
            return true;
        }

        /// The expression inside parentheses and type assertions
        const Luau::AstExpr* Unwrap(const Luau::AstExpr* expr) {
            while (true) {
                if (const auto* group = expr->as<Luau::AstExprGroup>()) {
                    expr = group->expr;
                } else if (const auto* assertion = expr->as<Luau::AstExprTypeAssertion>()) {
                    expr = assertion->expr;
                } else {
                    return expr;
                }
            }
        }

        /// The text of a string literal; nothing for any other expression
        Optional<StringView> TextOf(const Luau::AstExpr* expr) {
            if (expr == nullptr) {
                return std::nullopt;
            }
            const auto* text = Unwrap(expr)->as<Luau::AstExprConstantString>();
            if (text == nullptr) {
                return std::nullopt;
            }
            return StringView(text->value.data, text->value.size);
        }

        /// A finite number literal, negated or not
        Optional<double> NumberOf(const Luau::AstExpr* expr) {
            expr = Unwrap(expr);
            double sign = 1.0;
            if (const auto* unary = expr->as<Luau::AstExprUnary>(); unary != nullptr && unary->op == Luau::AstExprUnary::Op::Minus) {
                sign = -1.0;
                expr = Unwrap(unary->expr);
            }
            const auto* number = expr->as<Luau::AstExprConstantNumber>();
            if (number == nullptr || !std::isfinite(number->value)) {
                return std::nullopt;
            }
            return sign * number->value;
        }

        /// `vector.create(x, y)` or `vector.create(x, y, z)` of number literals
        Optional<Vec3> VectorOf(const Luau::AstExpr* expr) {
            const auto* call = Unwrap(expr)->as<Luau::AstExprCall>();
            if (call == nullptr || call->self || call->args.size < 2 || call->args.size > 3) {
                return std::nullopt;
            }
            const auto* member = call->func->as<Luau::AstExprIndexName>();
            const auto* library = member != nullptr ? member->expr->as<Luau::AstExprGlobal>() : nullptr;
            if (library == nullptr || StringView(library->name.value) != "vector" || StringView(member->index.value) != "create") {
                return std::nullopt;
            }
            Vec3 result;
            float* const components[] = {&result.x, &result.y, &result.z};
            for (size_t i = 0; i < call->args.size; ++i) {
                const Optional<double> number = NumberOf(call->args.data[i]);
                if (!number || !std::isfinite(static_cast<float>(*number))) {
                    return std::nullopt;
                }
                *components[i] = static_cast<float>(*number);
            }
            return result;
        }

        /// The value a literal spells; a colour is a string here, told apart by the `type` of its declaration
        Optional<ScriptFieldValue> ValueOf(const Luau::AstExpr* expr) {
            if (const Optional<double> number = NumberOf(expr)) {
                return ScriptFieldValue(*number);
            }
            if (const auto* flag = Unwrap(expr)->as<Luau::AstExprConstantBool>()) {
                return ScriptFieldValue(flag->value);
            }
            if (const Optional<StringView> text = TextOf(expr)) {
                return ScriptFieldValue(std::in_place_type<String>, text->data(), text->size());
            }
            if (const Optional<Vec3> vector = VectorOf(expr)) {
                return ScriptFieldValue(*vector);
            }
            return std::nullopt;
        }

        /// The type a bare literal of ValueOf() declares
        ScriptFieldType TypeOfLiteral(const ScriptFieldValue& value) {
            if (std::holds_alternative<double>(value)) {
                return ScriptFieldType::Number;
            }
            if (std::holds_alternative<bool>(value)) {
                return ScriptFieldType::Boolean;
            }
            return std::holds_alternative<String>(value) ? ScriptFieldType::String : ScriptFieldType::Vector;
        }

        /// The `options` of a choice into @p out: a list of 1 to kMaxScriptOptions distinct texts written out
        bool ReadOptions(const Luau::AstExpr* expr, Vector<String>& out) {
            const auto* table = expr != nullptr ? Unwrap(expr)->as<Luau::AstExprTable>() : nullptr;
            if (table == nullptr || table->items.size == 0 || table->items.size > kMaxScriptOptions) {
                return false;
            }
            for (const Luau::AstExprTable::Item& item : table->items) {
                const Optional<StringView> text = item.key == nullptr ? TextOf(item.value) : std::nullopt;
                if (!text || eastl::any_of(out.begin(), out.end(), [&text](const String& other) { return StringView(other) == *text; })) {
                    return false;
                }
                out.emplace_back(text->data(), text->size());
            }
            return true;
        }

        ScriptFieldValue ZeroOf(ScriptFieldType type) {
            switch (type) {
                case ScriptFieldType::Number:
                    return 0.0;
                case ScriptFieldType::Boolean:
                    return false;
                case ScriptFieldType::String:
                    return String();
                case ScriptFieldType::Vector:
                    return Vec3{};
                case ScriptFieldType::Color:
                    return kWhite;
                case ScriptFieldType::Node:
                case ScriptFieldType::Choice:
                    return String();
                case ScriptFieldType::Nodes:
                    return Vector<String>();
            }
            return 0.0;
        }

        /// The expression the local @p local of the chunk was declared with; null for one declared with none
        const Luau::AstExpr* InitializerOf(const Luau::AstStatBlock& chunk, const Luau::AstLocal* local) {
            for (const Luau::AstStat* statement : chunk.body) {
                const auto* declaration = statement->as<Luau::AstStatLocal>();
                if (declaration == nullptr) {
                    continue;
                }
                for (size_t i = 0; i < declaration->vars.size && i < declaration->values.size; ++i) {
                    if (declaration->vars.data[i] == local) {
                        return Unwrap(declaration->values.data[i]);
                    }
                }
            }
            return nullptr;
        }

        /// The table literal the chunk returns as the class; null when the class is made some other way
        const Luau::AstExprTable* ClassTableOf(const Luau::AstStatBlock& chunk) {
            if (chunk.body.size == 0) {
                return nullptr;
            }
            const auto* returned = chunk.body.data[chunk.body.size - 1]->as<Luau::AstStatReturn>();
            if (returned == nullptr || returned->list.size == 0) {
                return nullptr;
            }
            const Luau::AstExpr* value = Unwrap(returned->list.data[0]);
            if (const auto* local = value->as<Luau::AstExprLocal>()) {
                value = InitializerOf(chunk, local->local);
            }
            return value != nullptr ? value->as<Luau::AstExprTable>() : nullptr;
        }

        class DeclarationReader {
        public:
            explicit DeclarationReader(ScriptDeclarationSet& out) : _out(out) {}

            void Problem(const Luau::Location& at, String message) {
                if (_out.problems.size() < kMaxProblems) {
                    _out.problems.push_back({static_cast<int32_t>(at.begin.line) + 1, std::move(message)});
                }
            }

            void ReadFields(const Luau::AstExpr& value) {
                const auto* table = Unwrap(&value)->as<Luau::AstExprTable>();
                if (table == nullptr) {
                    Problem(value.location, "'fields' is not a table of declarations, so the script declares no field");
                    return;
                }
                for (const Luau::AstExprTable::Item& item : table->items) {
                    const Optional<StringView> name = TextOf(item.key);
                    if (!name) {
                        Problem(item.value->location, "a field is declared as 'name = value'");
                        continue;
                    }
                    ReadField(*name, item);
                }
            }

        private:
            void ReadField(StringView name, const Luau::AstExprTable::Item& item) {
                const Luau::Location& at = item.key->location;
                const String shown = ShownName(name);
                if (!IsName(name)) {
                    Problem(at, Format("'{}' is no field name: letters, digits and '_', not starting with a digit, {} at most", shown, kMaxFieldNameBytes));
                    return;
                }
                if (IsReserved(name)) {
                    Problem(at, Format("field '{}': the name is taken by the script API", shown));
                    return;
                }
                if (eastl::any_of(_out.fields.begin(), _out.fields.end(), [name](const ScriptFieldDecl& field) { return StringView(field.name) == name; })) {
                    Problem(at, Format("field '{}' is declared twice", shown));
                    return;
                }
                if (_out.fields.size() >= kMaxScriptFields) {
                    Problem(at, Format("field '{}': a script declares at most {} fields", shown, kMaxScriptFields));
                    return;
                }

                ScriptFieldDecl field;
                field.name.assign(name.data(), name.size());
                if (const auto* declaration = Unwrap(item.value)->as<Luau::AstExprTable>()) {
                    if (!ReadDeclaration(*declaration, field)) {
                        return;
                    }
                } else if (Optional<ScriptFieldValue> value = ValueOf(item.value)) {
                    field.type = TypeOfLiteral(*value);
                    field.defaultValue = std::move(*value);
                } else {
                    Problem(at, Format("field '{}': the value must be a number, a string, a boolean, vector.create(x, y, z) or a table with a 'type', written out", shown));
                    return;
                }
                _out.fields.push_back(std::move(field));
            }

            /// Reads `{ type = ..., default = ..., ... }` into @p field; false with a problem when it is not understood
            bool ReadDeclaration(const Luau::AstExprTable& table, ScriptFieldDecl& field) {
                const auto refuse = [this, &field](const Luau::Location& at, StringView why) {
                    Problem(at, Format("field '{}': {}", field.name, why));
                    return false;
                };

                const Luau::AstExpr* type = nullptr;
                const Luau::AstExpr* defaultValue = nullptr;
                const Luau::AstExpr* min = nullptr;
                const Luau::AstExpr* max = nullptr;
                const Luau::AstExpr* tooltip = nullptr;
                const Luau::AstExpr* options = nullptr;
                const Luau::AstExpr* optional = nullptr;
                for (const Luau::AstExprTable::Item& item : table.items) {
                    const Optional<StringView> key = TextOf(item.key);
                    const Luau::AstExpr** slot = !key                 ? nullptr
                                                 : *key == "type"     ? &type
                                                 : *key == "default"  ? &defaultValue
                                                 : *key == "min"      ? &min
                                                 : *key == "max"      ? &max
                                                 : *key == "tooltip"  ? &tooltip
                                                 : *key == "options"  ? &options
                                                 : *key == "optional" ? &optional
                                                                      : nullptr;
                    if (slot == nullptr) {
                        return refuse(item.value->location, "a declaration takes 'type', 'default', 'min', 'max', 'options', 'tooltip' and 'optional' only");
                    }
                    *slot = item.value;
                }

                const Optional<StringView> typeName = TextOf(type);
                const Optional<ScriptFieldType> parsed = typeName ? ParseScriptFieldType(*typeName) : std::nullopt;
                if (!parsed) {
                    return refuse(table.location, "'type' is \"number\", \"boolean\", \"string\", \"vector\", \"color\", \"node\", \"nodes\" or \"choice\"");
                }
                field.type = *parsed;
                field.defaultValue = ZeroOf(field.type);

                if (field.type == ScriptFieldType::Choice) {
                    if (!ReadOptions(options, field.options)) {
                        return refuse(table.location, Format("'options' of a choice is a list of 1 to {} distinct texts written out", kMaxScriptOptions));
                    }
                    field.defaultValue = field.options.front();
                } else if (options != nullptr) {
                    return refuse(options->location, "'options' is of a choice field");
                }

                if (defaultValue != nullptr) {
                    if (field.type == ScriptFieldType::Node || field.type == ScriptFieldType::Nodes) {
                        return refuse(defaultValue->location, "a node field has no default: a link is set on each node");
                    }
                    if (field.type == ScriptFieldType::Choice) {
                        const Optional<StringView> text = TextOf(defaultValue);
                        if (!text || eastl::none_of(field.options.begin(), field.options.end(), [&text](const String& option) { return StringView(option) == *text; })) {
                            return refuse(defaultValue->location, "the default of a choice is one of its 'options'");
                        }
                        field.defaultValue = String(text->data(), text->size());
                    } else if (field.type == ScriptFieldType::Color) {
                        const Optional<StringView> text = TextOf(defaultValue);
                        const Optional<Color> color = text ? UIText::ParseColor(*text) : std::nullopt;
                        if (!color) {
                            return refuse(defaultValue->location, "the default of a colour is a text \"#RRGGBB\" or \"#RRGGBBAA\"");
                        }
                        field.defaultValue = *color;
                    } else {
                        Optional<ScriptFieldValue> value = ValueOf(defaultValue);
                        if (!value || TypeOfLiteral(*value) != field.type) {
                            return refuse(defaultValue->location, Format("the default is not a {} written out", ScriptFieldTypeName(field.type)));
                        }
                        field.defaultValue = std::move(*value);
                    }
                }

                for (const auto& [expr, bound] : {MakePair(min, &field.min), MakePair(max, &field.max)}) {
                    if (expr == nullptr) {
                        continue;
                    }
                    *bound = NumberOf(expr);
                    if (field.type != ScriptFieldType::Number || !*bound) {
                        return refuse(expr->location, "'min' and 'max' are numbers, of a number field");
                    }
                }
                if (field.type == ScriptFieldType::Number) {
                    const double number = std::get<double>(field.defaultValue);
                    if ((field.min && number < *field.min) || (field.max && number > *field.max)) {
                        return refuse(table.location, "the default is not inside 'min' and 'max'");
                    }
                }

                if (optional != nullptr) {
                    const auto* flag = Unwrap(optional)->as<Luau::AstExprConstantBool>();
                    if (flag == nullptr || (field.type != ScriptFieldType::Node && field.type != ScriptFieldType::Nodes)) {
                        return refuse(optional->location, "'optional' is true or false, of a node or nodes field");
                    }
                    field.optional = flag->value;
                }

                if (tooltip != nullptr) {
                    const Optional<StringView> text = TextOf(tooltip);
                    if (!text) {
                        return refuse(tooltip->location, "'tooltip' is a text written out");
                    }
                    field.tooltip.assign(text->data(), text->size());
                }
                return true;
            }

            ScriptDeclarationSet& _out;
        };

    }  // namespace

    ScriptDeclarationSet ParseScriptDeclarations(StringView source) {
        ScriptDeclarationSet result;
        DeclarationReader reader(result);

        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        const Luau::ParseResult parsed = Luau::Parser::parse(source.data(), source.size(), names, allocator);
        if (!parsed.errors.empty() || parsed.root == nullptr) {
            for (const Luau::ParseError& error : parsed.errors) {
                reader.Problem(error.getLocation(), String(error.getMessage().c_str()));
            }
            return result;
        }
        result.parsed = true;

        if (const Luau::AstExprTable* table = ClassTableOf(*parsed.root)) {
            const Luau::AstExpr* fields = nullptr;
            // The last of two equal keys is the one the table holds
            for (const Luau::AstExprTable::Item& item : table->items) {
                if (TextOf(item.key) == kFieldsMember) {
                    fields = item.value;
                }
            }
            if (fields != nullptr) {
                reader.ReadFields(*fields);
            }
        }
        return result;
    }

    class ScriptDeclarations::DeclaredSchema final : public ScriptFieldSchema {
    public:
        explicit DeclaredSchema(String path) : _path(std::move(path)) {
            _watch = CoreManager::GetFileWatcher().WatchFile(StringView(_path), [this](FileChange& /*change*/) { Read(); }, "ScriptDeclarations");
        }

        ~DeclaredSchema() override {
            ScriptDeclarations::GetInstance()._schemas.erase(_path);
        }

        [[nodiscard]] bool WasRead() const {
            return _source.has_value();
        }

        void Read() {
            auto source = ReadScriptSource(StringView(_path));
            // A file that is gone keeps the declarations; who names it says that it is missing
            if (!source) {
                if (!_parsed) {
                    MarkUnread();
                }
                return;
            }
            if (_source && *_source == *source) {
                return;
            }
            _source = std::move(*source);
            ScriptDeclarationSet declared = ParseScriptDeclarations(StringView(*_source));
            if (!declared.parsed) {
                declared.fields = GetFields();
            }
            _parsed = _parsed || declared.parsed;
            Assign(std::move(declared.fields), std::move(declared.problems));
            if (!_parsed) {
                MarkUnread();
            }
        }

    private:
        String _path;
        /// The text the declarations were read from; empty until a read got one
        Optional<String> _source;
        /// Whether a read ever gave declarations: a later failure keeps them
        bool _parsed = false;
        /// Last, so ended first: its callback reads into the members above
        FileWatchHandle _watch;
    };

    IntrusivePtr<ScriptFieldSchema> ScriptDeclarations::Get(StringView path) {
        const String key(path);
        IntrusivePtr<DeclaredSchema> schema;
        if (const auto found = _schemas.find(key); found != _schemas.end()) {
            schema = IntrusivePtr<DeclaredSchema>(found->second);
        } else {
            schema = New<DeclaredSchema>(key);
            _schemas.emplace(key, schema.Get());
        }
        if (!schema->WasRead()) {
            schema->Read();
        }
        return schema;
    }

    void ScriptDeclarations::Refresh(StringView path) {
        if (const auto found = _schemas.find(String(path)); found != _schemas.end()) {
            const IntrusivePtr<DeclaredSchema> held(found->second);
            held->Read();
        }
    }

}  // namespace BECore
