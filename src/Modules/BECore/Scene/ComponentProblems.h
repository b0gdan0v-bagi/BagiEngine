#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentFindings.h>

namespace BECore {

    /// One thing a component finds wrong with where it stands
    struct ComponentProblem {
        ContentSeverity severity = ContentSeverity::Error;
        /// The serialized name of the field, empty for the component as a whole
        String field;
        /// For a person
        String message;
    };

    /// Where IComponent::ReportProblems() puts what it finds
    class ComponentProblems {
    public:
        void Add(ContentSeverity severity, StringView field, StringView message) {
            _problems.push_back({severity, String(field), String(message)});
        }

        [[nodiscard]] const Vector<ComponentProblem>& GetAll() const {
            return _problems;
        }

    private:
        Vector<ComponentProblem> _problems;
    };

}  // namespace BECore
