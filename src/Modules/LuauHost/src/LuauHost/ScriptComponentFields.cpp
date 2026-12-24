#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/ObjectRef.h>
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

        /// Views the text of @p value, which has to live as long as the result; a node list is no one value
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

        /// The node the link @p text of a component of @p from names, as a script may hold it: null for none and for one being removed
        SceneNode* FindLinkedNode(const SceneNode& from, StringView text) {
            SceneNode* const node = text.empty() ? nullptr : FindReferencedNode(from, text);
            return node != nullptr && !node->IsPendingRemoval() ? node : nullptr;
        }

        /// Sets the member of `self` of @p field to what @p value, of the field's type, stands for
        std::expected<void, String> SetFieldMember(ScriptInstance& instance, const SceneNode& node, const ScriptFieldDecl& field, const ScriptFieldValue& value) {
            const StringView name(field.name);
            if (field.type == ScriptFieldType::Node) {
                return instance.SetNodeMember(name, FindLinkedNode(node, StringView(std::get<String>(value))));
            }
            if (field.type == ScriptFieldType::Nodes) {
                Vector<SceneNode*> targets;
                for (const String& text : std::get<Vector<String>>(value)) {
                    if (SceneNode* const target = FindLinkedNode(node, StringView(text))) {
                        targets.push_back(target);
                    }
                }
                return instance.SetNodeListMember(name, targets);
            }
            return instance.SetMember(name, ToScriptValue(value));
        }

    }  // namespace

    void ScriptComponent::ApplyFields() {
        const IntrusivePtr<ScriptInstance> instance = _instance;
        const ScriptFieldSchema* const schema = _values.GetSchema();
        if (!instance || _failed || schema == nullptr) {
            return;
        }
        for (const ScriptFieldDecl& field : schema->GetFields()) {
            ScriptFieldValue value = _values.Effective(field);
            const auto applied = eastl::find_if(_applied.begin(), _applied.end(), [&field](const AppliedField& entry) { return entry.name == field.name; });
            if (applied != _applied.end() && SameValue(applied->value, value)) {
                continue;
            }
            if (const auto set = SetFieldMember(*instance, GetNode(), field, value); !set) {
                Fail(instance.Get(), instance->GetPath(), set.error());
                return;
            }
            // An error line for who moved the app, and no failure: the script runs on with what it was given
            const auto say = [&](StringView problem) { LOG_ERROR("Script '{}' of node '{}': {}", instance->GetPath(), GetNode().GetName().ToStringView(), problem); };
            _values.ForEachUnsetLink(field, say);
            _values.ForEachBrokenLink(field, GetNode(), say);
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
        // A link that names no node is a finding of the check of references already
        for (const ScriptFieldDecl& field : schema->GetFields()) {
            const String place = "{}.{}"_format(kValuesField, field.name);
            values.ForEachUnsetLink(field, [&](StringView message) { problems.Add(ContentSeverity::Warning, StringView(place), message); });
        }
    }

}  // namespace BECore
