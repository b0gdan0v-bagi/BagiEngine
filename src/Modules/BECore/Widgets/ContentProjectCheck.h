#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentFindings.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * @brief The findings of the scenes and the documents of a whole project, merged into the one answer of `content_validate {project}`
     *
     * Each scene or document is checked into a ContentFindings of its own and added here. Every finding is counted; the kept ones are the errors
     * first and then the warnings, up to `ContentFindingLimits::kMaxFindings`, each with the id of what it stands in. An `Unchecked` finding that
     * the checks of several documents repeat (the same reason) is kept and counted once.
     */
    class ContentProjectCheck {
    public:
        /// Adds the findings of the scene or document @p document, which counts as checked; @p findings are handed over
        void Add(StringView document, ContentFindings& findings);

        /// A warning of the kind `Unchecked` of the project as a whole: no scene or document is behind it, so it is not counted as checked
        void AddUnchecked(StringView message);

        [[nodiscard]] uint32_t GetChecked() const {
            return _checked;
        }

        [[nodiscard]] uint32_t GetErrorCount() const {
            return _errors;
        }

        [[nodiscard]] uint32_t GetWarningCount() const {
            return _warnings;
        }

        /// Whether a finding was counted and not kept; asked before TakeKept()
        [[nodiscard]] bool IsTruncated() const;

        /// The kept findings, the errors first; hands them over
        [[nodiscard]] Vector<ContentFinding> TakeKept();

    private:
        /// How many findings TakeKept() gives
        [[nodiscard]] size_t CountKept() const;

        /// Whether @p finding is an `Unchecked` one that was seen before; otherwise remembers it
        bool IsRepeatedUnchecked(const ContentFinding& finding);

        Vector<ContentFinding> _errorFindings;
        Vector<ContentFinding> _warningFindings;
        Vector<String> _uncheckedSeen;
        uint32_t _checked = 0;
        uint32_t _errors = 0;
        uint32_t _warnings = 0;
    };

}  // namespace BECore
