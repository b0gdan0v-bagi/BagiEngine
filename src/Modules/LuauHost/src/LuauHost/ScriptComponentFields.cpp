#include <BECore/Scene/ComponentProblems.h>
#include <LuauHost/ScriptComponent.h>
#include <LuauHost/ScriptDeclarations.h>

namespace BECore {

    namespace {

        constexpr StringView kScriptField = "script";
        constexpr StringView kValuesField = "values";

    }  // namespace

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
