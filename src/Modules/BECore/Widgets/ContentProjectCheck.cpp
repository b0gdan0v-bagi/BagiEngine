#include "ContentProjectCheck.h"

#include <EASTL/algorithm.h>

namespace BECore {

    void ContentProjectCheck::Add(StringView document, ContentFindings& findings) {
        ++_checked;
        _errors += findings.GetErrorCount();
        _warnings += findings.GetWarningCount();
        for (ContentFinding& finding : findings.TakeKept()) {
            if (IsRepeatedUnchecked(finding)) {
                --_warnings;
                continue;
            }
            finding.document = String(document);
            Vector<ContentFinding>& kept = finding.severity == ContentSeverity::Error ? _errorFindings : _warningFindings;
            if (kept.size() < ContentFindingLimits::kMaxFindings) {
                kept.push_back(eastl::move(finding));
            }
        }
    }

    void ContentProjectCheck::AddUnchecked(StringView message) {
        ContentFindings findings;
        findings.AddUnchecked(message);
        const uint32_t checked = _checked;
        Add({}, findings);
        _checked = checked;
    }

    bool ContentProjectCheck::IsRepeatedUnchecked(const ContentFinding& finding) {
        if (finding.kind != ContentFindingKind::Unchecked) {
            return false;
        }
        if (eastl::find(_uncheckedSeen.begin(), _uncheckedSeen.end(), finding.message) != _uncheckedSeen.end()) {
            return true;
        }
        _uncheckedSeen.push_back(finding.message);
        return false;
    }

    size_t ContentProjectCheck::CountKept() const {
        return eastl::min(_errorFindings.size() + _warningFindings.size(), ContentFindingLimits::kMaxFindings);
    }

    bool ContentProjectCheck::IsTruncated() const {
        return _errors + _warnings > CountKept();
    }

    Vector<ContentFinding> ContentProjectCheck::TakeKept() {
        Vector<ContentFinding> kept = eastl::move(_errorFindings);
        for (ContentFinding& warning : _warningFindings) {
            if (kept.size() >= ContentFindingLimits::kMaxFindings) {
                break;
            }
            kept.push_back(eastl::move(warning));
        }
        _errorFindings.clear();
        _warningFindings.clear();
        return kept;
    }

}  // namespace BECore
