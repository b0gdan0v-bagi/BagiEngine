#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentFindings.h>

namespace BECore {

    class FileSystem;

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
        /// @p files is the file system of the content that is checked: what a component's files are looked up in. Null when the check has none
        explicit ComponentProblems(const FileSystem* files = nullptr) : _files(files) {}

        [[nodiscard]] const FileSystem* GetFiles() const {
            return _files;
        }

        void Add(ContentSeverity severity, StringView field, StringView message) {
            _problems.push_back({severity, String(field), String(message)});
        }

        /// An error of @p field unless @p value is finite and not negative; @p what names the number at the start of the message
        void RequireNotNegative(float value, StringView field, StringView what);
        /// As RequireNotNegative(), for a number that has to be above 0
        void RequirePositive(float value, StringView field, StringView what);

        [[nodiscard]] const Vector<ComponentProblem>& GetAll() const {
            return _problems;
        }

    private:
        const FileSystem* _files = nullptr;
        Vector<ComponentProblem> _problems;
    };

}  // namespace BECore
