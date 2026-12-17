#include "ContentFindings.h"

#include <EASTL/algorithm.h>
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
            return;
        }
        _truncated = true;
        if (finding.severity == ContentSeverity::Error) {
            const auto lastWarning = eastl::find_if(_kept.rbegin(), _kept.rend(), [](const ContentFinding& kept) { return kept.severity == ContentSeverity::Warning; });
            if (lastWarning != _kept.rend()) {
                _kept.erase(eastl::next(lastWarning).base());
                _kept.push_back(eastl::move(finding));
            }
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
