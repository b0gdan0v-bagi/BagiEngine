#include "AgentChangesControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <EASTL/algorithm.h>
#include <Generated/AgentChangesControl.gen.hpp>
#include <Widgets/Feedback/AgentChanges.h>

namespace BECore {

    namespace {

        constexpr StringView kListMethod = "editor_changes";
        constexpr StringView kSettleMethod = "editor_change_settle";

        constexpr StringView kKeep = "keep";
        constexpr StringView kRevert = "revert";

        constexpr StringView kMixedWarning = "An edit of the person is inside: a revert takes it back too.";
        constexpr StringView kSavedWarning = "The saved file holds some of it: a revert changes the editor's content alone until a save.";

        String CardId(AgentChangeId id) {
            return Format("{}-{}", id.first, id.last);
        }

        String FileId(uint64_t id) {
            return Format("f{}", id);
        }

        void AddRow(AgentChangeGroupAnswer& group, const AgentChangeRow& row) {
            AgentChangeRowAnswer& entry = group.rows.emplace_back();
            entry.action = TextView(EnumUtils<EditAction>::ToString(row.action));
            if (row.hasValues) {
                entry.after = TextView(StringView(row.after));
                entry.before = TextView(StringView(row.before));
            }
            if (!row.component.empty()) {
                entry.component = TextView(row.component);
                if (row.componentIndex > 0) {
                    entry.componentIndex = row.componentIndex;
                }
            }
            if (row.cut) {
                entry.cut = true;
            }
            if (!row.field.empty()) {
                entry.field = TextView(StringView(row.field));
            }
            if (!row.label.empty()) {
                entry.label = TextView(StringView(row.label));
            }
            if (!row.nodePath.empty()) {
                entry.node = TextView(StringView(row.nodePath));
            }
        }

        constexpr StringView kKeptText = "It is kept.";

        void AddGroup(AgentChangesAnswer& answer, const AgentChangeGroup& group, bool kept, Vector<String>& ids) {
            AgentChangeGroupAnswer& entry = answer.groups.emplace_back();
            entry.author = TextView(StringView(group.author));
            if (!group.document.empty()) {
                entry.document = TextView(StringView(group.document));
            }
            entry.id = TextView(StringView(ids.emplace_back(CardId(group.id))));
            entry.revert.possible = !kept && group.block == AgentRevertBlock::None;
            if (kept) {
                entry.kept = true;
                entry.revert.why = TextView(kKeptText);
            } else if (!entry.revert.possible) {
                entry.revert.why = TextView(AgentRevertBlockText(group.block));
            }
            entry.total = group.rows.size();
            for (size_t i = 0; i < eastl::min(group.rows.size(), kMaxChangeRows); ++i) {
                AddRow(entry, group.rows[i]);
            }
            // The warnings are about a revert, which a kept card has none of
            if (group.mixed && !kept) {
                entry.warnings.push_back(TextView(kMixedWarning));
            }
            if (group.saved && !kept) {
                entry.warnings.push_back(TextView(kSavedWarning));
            }
        }

        void AddFile(AgentChangesAnswer& answer, const AgentFileChange& file, bool kept, Vector<String>& ids) {
            AgentChangeFileAnswer& entry = answer.files.emplace_back();
            entry.author = TextView(StringView(file.author));
            entry.id = TextView(StringView(ids.emplace_back(FileId(file.id))));
            if (kept) {
                entry.kept = true;
            }
            entry.path = TextView(StringView(file.path));
        }

        void HandleList(ControlCall& call, AgentChanges& changes) {
            changes.Update();
            const Span<const AgentChangeGroup> groups = changes.GetGroups();
            const Span<const AgentFileChange> files = changes.GetFiles();
            const Span<const AgentChangeGroup> keptGroups = changes.GetKeptGroups();
            const Span<const AgentFileChange> keptFiles = changes.GetKeptFiles();
            // What waits comes first, so a cap cuts the kept ones
            const size_t groupCount = eastl::min(groups.size(), kMaxChangeGroups);
            const size_t fileCount = eastl::min(files.size(), kMaxChangeFiles);
            const size_t keptGroupCount = eastl::min(keptGroups.size(), kMaxChangeGroups - groupCount);
            const size_t keptFileCount = eastl::min(keptFiles.size(), kMaxChangeFiles - fileCount);

            // The answer views the ids, so the list of them never grows past what is reserved here
            Vector<String> ids;
            ids.reserve(groupCount + fileCount + keptGroupCount + keptFileCount);

            AgentChangesAnswer answer;
            if (changes.IsAutoKeep()) {
                answer.autoKeep = true;
            }
            answer.total = groups.size() + keptGroups.size();
            if (groupCount < groups.size() || fileCount < files.size() || keptGroupCount < keptGroups.size() || keptFileCount < keptFiles.size()) {
                answer.truncated = true;
            }
            for (const AgentChangeGroup& group : groups.first(groupCount)) {
                AddGroup(answer, group, false, ids);
            }
            for (const AgentChangeGroup& group : keptGroups.first(keptGroupCount)) {
                AddGroup(answer, group, true, ids);
            }
            for (const AgentFileChange& file : files.first(fileCount)) {
                AddFile(answer, file, false, ids);
            }
            for (const AgentFileChange& file : keptFiles.first(keptFileCount)) {
                AddFile(answer, file, true, ids);
            }
            call.ReplyObject(answer);
        }

        void ReplySettled(ControlCall& call, StringView id, StringView action) {
            AgentChangeSettledAnswer answer;
            answer.action = TextView(action);
            answer.id = TextView(id);
            call.ReplyObject(answer);
        }

        /// Settles the file row @p id names; false when no file row has that id
        bool SettleFile(ControlCall& call, AgentChanges& changes, StringView id, bool revert) {
            const Span<const AgentFileChange> files = changes.GetFiles();
            const auto* const file = eastl::find_if(files.begin(), files.end(), [id](const AgentFileChange& known) { return StringView(FileId(known.id)) == id; });
            if (file == files.end()) {
                return false;
            }
            if (revert) {
                call.Fail(AgentChangesControlErrors::kRevertBlocked, "A file that was made, rewritten or deleted can only be kept.");
            } else {
                changes.KeepFile(file->id);
                ReplySettled(call, id, kKeep);
            }
            return true;
        }

        void HandleKeepAll(ControlCall& call, AgentChanges& changes) {
            const std::expected<String, ControlError> action = RequireParamString(call.Params(), "action");
            if (!action) {
                call.Fail(action.error());
                return;
            }
            if (FindParam(call.Params(), "id") || StringView(*action) != kKeep) {
                call.Fail(ControlErrors::kInvalidParams, "'all' goes with \"keep\" alone and takes no 'id'");
                return;
            }
            AgentChangesKeptAnswer answer;
            answer.action = TextView(kKeep);
            answer.kept = changes.KeepAll();
            call.ReplyObject(answer);
        }

        void HandleSettle(ControlCall& call, AgentChanges& changes) {
            const Optional<bool> all = GetParamBool(call.Params(), "all");
            if (!all && FindParam(call.Params(), "all")) {
                call.Fail(ControlErrors::kInvalidParams, "'all' has to be a boolean");
                return;
            }
            if (all.value_or(false)) {
                HandleKeepAll(call, changes);
                return;
            }
            const std::expected<String, ControlError> id = RequireParamString(call.Params(), "id");
            if (!id) {
                call.Fail(id.error());
                return;
            }
            const std::expected<String, ControlError> action = RequireParamString(call.Params(), "action");
            if (!action) {
                call.Fail(action.error());
                return;
            }
            const bool revert = StringView(*action) == kRevert;
            if (!revert && StringView(*action) != kKeep) {
                call.Fail(ControlErrors::kInvalidParams, "'action' has to be \"keep\" or \"revert\"");
                return;
            }

            changes.Update();
            const Span<const AgentChangeGroup> groups = changes.GetGroups();
            const auto* const group = eastl::find_if(groups.begin(), groups.end(), [&id](const AgentChangeGroup& known) { return CardId(known.id) == *id; });
            if (group == groups.end()) {
                if (!SettleFile(call, changes, StringView(*id), revert)) {
                    call.Fail(AgentChangesControlErrors::kUnknownChange, "no card or file row has that id now: editor_changes lists them");
                }
                return;
            }
            // Read ahead of the settling, which reads the cards again
            const AgentChangeId card = group->id;
            const AgentRevertBlock block = group->block;
            if (!revert) {
                changes.Keep(card);
                ReplySettled(call, StringView(*id), kKeep);
                return;
            }
            switch (changes.Revert(card)) {
                case AgentSettleResult::Done:
                    ReplySettled(call, StringView(*id), kRevert);
                    return;
                case AgentSettleResult::Blocked:
                    // An open group is refused as `undo` refuses it
                    call.Fail(block == AgentRevertBlock::OpenGroup ? SceneControlErrors::kEditOpen : AgentChangesControlErrors::kRevertBlocked, AgentRevertBlockText(block));
                    return;
                case AgentSettleResult::Stale:
                case AgentSettleResult::Failed:
                    call.Fail(AgentChangesControlErrors::kRevertBlocked, "The history did not take the revert: the file changed since, or a step no longer fits.");
                    return;
            }
        }

    }  // namespace

    void RegisterAgentChangesControl(ControlService& service, AgentChanges& changes) {
        service.RegisterHandler(kListMethod, [&changes](ControlCall& call) { HandleList(call, changes); });
        service.RegisterHandler(kSettleMethod, [&changes](ControlCall& call) { HandleSettle(call, changes); });
        service.DescribeMethod(kListMethod, {"What agents changed and nobody has kept or reverted yet: a card per run of one author's steps of the scene or of a document, newest first, "
                                             "and the files an agent made, rewritten or deleted; with autoKeep the person keeps them without asking, and they say kept",
                                             {},
                                             /*quiet=*/true});
        service.DescribeMethod(kSettleMethod,
                               {"Keeps or reverts one card or file row of editor_changes, or with all keeps every one. A revert takes only the newest card of a history; a file row can only be kept",
                                {{"id", "string", false, "The id of a card or a file row; left out with all"},
                                 {"action", "string", true, "keep or revert"},
                                 {"all", "boolean", false, "Every card and file row, with keep alone"}}});
    }

    void UnregisterAgentChangesControl(ControlService& service) {
        service.UnregisterHandler(kListMethod);
        service.UnregisterHandler(kSettleMethod);
    }

}  // namespace BECore
