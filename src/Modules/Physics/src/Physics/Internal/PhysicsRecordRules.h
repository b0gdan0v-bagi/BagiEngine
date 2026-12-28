#pragma once

#include <BECore/Logger/Logger.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Internal/PhysicsRules.h>

/**
 * @file PhysicsRecordRules.h
 * @brief What both worlds do with their records and that names no solver: when a fault is logged and what a write makes stale
 */

namespace BECore {

    /// Of a body: its values out of range are said once, until a write of a field clears `reported`
    template <typename Record>
    void ReportOnce(Record& record, const ComponentProblems& problems) {
        if (!record.reported && !problems.GetAll().empty()) {
            record.reported = true;
            LogPhysicsProblems(*record.component, problems);
        }
    }

    /// Of a collider: said as it appears, and again when it comes back after a try that found nothing
    template <typename Record>
    void ReportWhileFound(Record& record, const ComponentProblems& problems) {
        const bool found = !problems.GetAll().empty();
        if (found && !record.reported) {
            LogPhysicsProblems(*record.component, problems);
        }
        record.reported = found;
    }

    /// Takes why @p record has no body, None where it has one, and logs a refusal as it appears
    template <typename Record>
    void NoteBodyRefusal(Record& record, PhysicsBodyRefusal refusal) {
        if (refusal != PhysicsBodyRefusal::None && refusal != record.refused) {
            const SceneNode& node = record.component->GetNode();
            LOG_ERROR("Physics: no body for the node '{}': {}", PhysicsNodePath(node), DescribeBodyRefusal(refusal, node));
        }
        record.refused = refusal;
    }

    /// Takes why @p record has no joint, None where the fault is not the joint's, and logs a refusal as it appears
    template <typename Record>
    void NoteJointRefusal(Record& record, PhysicsJointRefusal refusal) {
        if (refusal != PhysicsJointRefusal::None && refusal != record.refused) {
            ComponentProblems problems;
            ReportPhysicsJointRefusal(refusal, *record.component, problems);
            LogPhysicsProblems(*record.component, problems);
        }
        record.refused = refusal;
    }

    /// Why one of the two targets of a joint is not to be joined, that of side A first; None where both are
    [[nodiscard]] inline PhysicsJointRefusal FirstMissedTarget(const PhysicsJointTargets& targets) {
        return targets.refusalA != PhysicsJointRefusal::None ? targets.refusalA : targets.refusalB;
    }

    /// The length a distance joint holds its anchors at
    template <typename Record>
    [[nodiscard]] float JointRestLength(const Record& record) {
        return record.values.length > 0.0f ? record.values.length : record.measuredLength;
    }

    /**
     * @brief Calls @p give with a setting that a write changed and takes it into @p applied
     *
     * A write that names its field gives that one, changed or not; one that names none gives every setting that differs from @p applied.
     */
    template <typename Settings, typename Value, typename Give>
    void ForWrittenField(StringView field, const Settings& settings, Settings& applied, StringView name, Value Settings::* member, Give&& give) {
        if (field.empty() ? !(settings.*member == applied.*member) : field == name) {
            applied.*member = settings.*member;
            give(settings.*member);
        }
    }

    template <typename Record>
    void MarkColliderChanged(Record& record) {
        record.stale = true;
        record.reported = false;
    }

    /// A write of a path may name other bodies, which only a read of the structure finds
    template <typename Record>
    void MarkJointChanged(Record& record, StringView field, bool& structureStale) {
        record.stale = true;
        record.refused = PhysicsJointRefusal::None;
        if (field.empty() || field == "bodyA" || field == "bodyB") {
            structureStale = true;
        }
    }

    /**
     * @brief The type of a body says what may stand below it, and a body that is refused for its type may now be made
     *
     * @p type is compared with the one the structure was last read with, not with what a body took, since a body never made has taken nothing.
     */
    template <typename Record>
    void MarkBodyTypeWritten(const Record& record, RigidBodyType type, StringView field, bool& structureStale) {
        if (field.empty() ? type != record.type : field == "bodyType") {
            structureStale = true;
        }
    }

}  // namespace BECore
