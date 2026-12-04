#include "ContentFindings.h"

#include <Generated/ContentFindings.gen.hpp>

namespace BECore {

    void ContentFindings::Add(ContentFinding finding) {
        if (finding.severity == ContentSeverity::Error) {
            ++_errors;
        } else {
            ++_warnings;
        }
        if (_kept.size() < ContentFindingLimits::kMaxFindings) {
            _kept.push_back(eastl::move(finding));
        } else {
            _truncated = true;
        }
    }

    void ContentFindings::AddUnchecked(StringView message) {
        ContentFinding finding;
        finding.kind = ContentFindingKind::Unchecked;
        finding.severity = ContentSeverity::Warning;
        finding.message = String(message);
        Add(eastl::move(finding));
    }

}  // namespace BECore
