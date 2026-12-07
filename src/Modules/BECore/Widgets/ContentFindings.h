#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    namespace ContentFindingLimits {
        /// The findings one check keeps; the counts go on past it
        inline constexpr size_t kMaxFindings = 200;
    }  // namespace ContentFindingLimits

    CORE_ENUM(ContentSeverity, uint8_t, Error, Warning)

    /// What a finding is about: `.claude/rules/control-validate-api.md`
    CORE_ENUM(ContentFindingKind, uint8_t, Reference, Read, Dropped, SaveNote, Layout, RoundTrip, Cook, Unchecked, Component)

    /// One thing a check of content found wrong, or could not check. A text is empty, and `id` 0, where nothing applies
    struct ContentFinding {
        BE_CLASS(ContentFinding)

        /// The type name of the component
        BE_REFLECT_FIELD String component;
        /// The property path below the component or the document; the element's name in a finding of the layout
        BE_REFLECT_FIELD String field;
        /// The runtime id of the node
        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD ContentFindingKind kind = ContentFindingKind::Reference;
        BE_REFLECT_FIELD String message;
        /// The path of the node in its scene (SceneNodePath.h)
        BE_REFLECT_FIELD String node;
        BE_REFLECT_FIELD ContentSeverity severity = ContentSeverity::Error;
    };

    /// The findings of one check: every one is counted, the first `ContentFindingLimits::kMaxFindings` are kept
    class ContentFindings {
    public:
        void Add(ContentFinding finding);

        /// A warning of the kind `Unchecked`: what the check had to leave out, and why
        void AddUnchecked(StringView message);

        [[nodiscard]] uint32_t GetErrorCount() const {
            return _errors;
        }

        [[nodiscard]] uint32_t GetWarningCount() const {
            return _warnings;
        }

        /// Whether a finding was counted and not kept
        [[nodiscard]] bool IsTruncated() const {
            return _truncated;
        }

        [[nodiscard]] const Vector<ContentFinding>& GetKept() const {
            return _kept;
        }

        /// Hands the kept findings over; the counts stay
        [[nodiscard]] Vector<ContentFinding> TakeKept() {
            return eastl::move(_kept);
        }

    private:
        Vector<ContentFinding> _kept;
        uint32_t _errors = 0;
        uint32_t _warnings = 0;
        bool _truncated = false;
    };

}  // namespace BECore
