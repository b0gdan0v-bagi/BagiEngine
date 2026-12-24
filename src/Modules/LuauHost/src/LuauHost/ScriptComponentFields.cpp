#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scripting/ScriptValue.h>
#include <EASTL/algorithm.h>
#include <LuauHost/ScriptComponent.h>
#include <LuauHost/ScriptDeclarations.h>
#include <LuauHost/ScriptSystem.h>

namespace BECore {

    namespace {

        constexpr StringView kScriptField = "script";
        constexpr StringView kValuesField = "values";

        /// Views the text of @p value, which has to live as long as the result
        ScriptValue ToScriptValue(const ScriptFieldValue& value) {
            return std::visit(
                [](const auto& held) -> ScriptValue {
                    using T = std::remove_cvref_t<decltype(held)>;
                    if constexpr (std::is_same_v<T, String>) {
                        return StringView(held.data(), held.size());
                    } else if constexpr (std::is_same_v<T, Vector<String>>) {
                        return std::monostate{};
                    } else {
                        return held;
                    }
                },
                value);
        }

        bool SameValue(const ScriptFieldValue& a, const ScriptFieldValue& b) {
            return a.index() == b.index() && std::visit(
                                                 [&b](const auto& held) {
                                                     using T = std::remove_cvref_t<decltype(held)>;
                                                     if constexpr (std::is_same_v<T, Color>) {
                                                         return ColorsEqual(held, std::get<Color>(b));
                                                     } else {
                                                         return held == std::get<T>(b);
                                                     }
                                                 },
                                                 a);
        }

    }  // namespace

    void ScriptComponent::ApplyFields() {
        const IntrusivePtr<ScriptInstance> instance = _instance;
        const ScriptFieldSchema* const schema = _values.GetSchema();
        if (!instance || _failed || schema == nullptr) {
            return;
        }
        for (const ScriptFieldDecl& field : schema->GetFields()) {
            // A link and a choice have no member of `self`
            if (field.type == ScriptFieldType::Node || field.type == ScriptFieldType::Nodes || field.type == ScriptFieldType::Choice) {
                continue;
            }
            ScriptFieldValue value = _values.Effective(field);
            const auto applied = eastl::find_if(_applied.begin(), _applied.end(), [&field](const AppliedField& entry) { return entry.name == field.name; });
            if (applied != _applied.end() && SameValue(applied->value, value)) {
                continue;
            }
            if (const auto set = instance->SetMember(StringView(field.name), ToScriptValue(value)); !set) {
                Fail(instance.Get(), instance->GetPath(), set.error());
                return;
            }
            if (applied == _applied.end()) {
                _applied.push_back({.name = field.name, .value = std::move(value)});
            } else {
                applied->value = std::move(value);
            }
        }
    }

    void ScriptComponent::WarnUnusedValues(StringView path) const {
        String unused;
        _values.ForEachUnused([&unused](StringView line) {
            if (!unused.empty()) {
                unused += "; ";
            }
            unused.append(line.data(), line.size());
        });
        if (!unused.empty()) {
            LOG_WARNING("Script '{}' of node '{}': {}", path, GetNode().GetName().ToStringView(), unused);
        }
    }

    void ScriptComponent::AttachSchema() {
        if (_values.GetSchema() != nullptr && _schemaPath == _script) {
            return;
        }
        _schemaPath = _script;
        // With no script the stored values are still listed, so that they can be removed
        _values.SetSchema(_script.empty() ? New<ScriptFieldSchema>() : ScriptDeclarations::GetInstance().Get(StringView(_script)));
    }

    void ScriptComponent::ReportFieldProblems(StringView source, ComponentProblems& problems) const {
        // Read from the text in hand: a check says what the file holds now, watched or not
        ScriptDeclarationSet declared = ParseScriptDeclarations(source);
        const auto schema = New<ScriptFieldSchema>();
        schema->Assign(std::move(declared.fields), std::move(declared.problems));

        ScriptFieldValues values;
        values.SetEntries(_values.GetEntries());
        values.SetSchema(schema);
        for (const ScriptFieldProblem& problem : schema->GetProblems()) {
            const String message = FormatScriptFieldProblem(problem);
            problems.Add(ContentSeverity::Warning, kScriptField, message);
        }
        values.ForEachUnused([&problems](StringView message) { problems.Add(ContentSeverity::Warning, kValuesField, message); });
    }

}  // namespace BECore
