#include "MigrationStep.h"

#include <BECore/Migrate/XmlTextDocument.h>

namespace BECore::Migrate {

    namespace {

        /// Made on first use: the registrars run during static initialisation, in no order between their files
        Vector<MigrationStep>& Registered() {
            static Vector<MigrationStep> steps;
            return steps;
        }

        MigrationNote MakeNote(const XmlTextElement* element, StringView text) {
            return MigrationNote{element != nullptr ? element->Line() : 0, String(text)};
        }

    }  // namespace

    void MigrationContext::Report(const XmlTextElement* element, StringView text) {
        _notes.push_back(MakeNote(element, text));
    }

    void MigrationContext::Fail(const XmlTextElement* element, StringView reason) {
        _failures.push_back(MakeNote(element, reason));
    }

    MigrationStepRegistrar::MigrationStepRegistrar(const MigrationStep& step) {
        Registered().push_back(step);
    }

    Span<const MigrationStep> RegisteredMigrationSteps() {
        return Registered();
    }

}  // namespace BECore::Migrate
