#include "EditorCommandControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <Generated/EditorCommandControl.gen.hpp>
#include <Widgets/EditorLayout/CommandFilter.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/KeyChord.h>
#include <Widgets/PanelAssets/PanelControl.h>

namespace BECore {

    namespace {

        constexpr StringView kListMethod = "editor_commands";
        constexpr StringView kRunMethod = "editor_command";

        /// What both handlers read the rows through; shared, because each registered handler owns a copy of the pointer
        struct CommandSource : RefCounted {
            explicit CommandSource(EditorCommandProvider provider) : provider(std::move(provider)) {}

            EditorCommandProvider provider;
        };

        using CommandSourcePtr = IntrusivePtr<CommandSource>;

        const EditorCommand* FindRow(Span<const EditorCommand> rows, StringView id) {
            for (const EditorCommand& row : rows) {
                if (row.id.ToStringView() == id) {
                    return &row;
                }
            }
            return nullptr;
        }

        /// The panel the row opens, or else the first panel that owns the row as a button and is open (the first one when none is)
        IPanelControl* FindPanelOf(StringView commandId) {
            const PanelControlRegistry& registry = PanelControlRegistry::GetInstance();
            for (const PanelControlRegistry::Entry& entry : registry.GetEntries()) {
                if (StringView(entry.panel->GetOpenCommand()) == commandId) {
                    return entry.panel;
                }
            }
            IPanelControl* first = nullptr;
            for (IPanelControl* const panel : registry.FindOwners(commandId)) {
                if (panel->IsPanelOpen()) {
                    return panel;
                }
                first = first != nullptr ? first : panel;
            }
            return first;
        }

        /// The first panel that owns the row as a button when every such panel is closed (a button acts only while its panel is open); null when one is open or none owns it
        IPanelControl* FindClosedOwner(StringView commandId) {
            IPanelControl* first = nullptr;
            for (IPanelControl* const panel : PanelControlRegistry::GetInstance().FindOwners(commandId)) {
                if (panel->IsPanelOpen()) {
                    return nullptr;
                }
                first = first != nullptr ? first : panel;
            }
            return first;
        }

        /// The rows a listing shows: the ones this host offers, minus those an agent may not run
        Vector<const EditorCommand*> ListableRows(StringView query, Span<const EditorCommand> rows) {
            Vector<const EditorCommand*> listed = FilterCommands(query, rows);
            eastl::erase_if(listed, [](const EditorCommand* row) { return FindAgentRefusal(row->id.ToStringView()).has_value(); });
            return listed;
        }

        void AnswerGroups(ControlCall& call, Span<const EditorCommand> rows) {
            struct Counted {
                StringView group;
                uint64_t count = 0;
            };
            Vector<Counted> counted;
            uint64_t total = 0;
            for (const EditorCommand* const row : ListableRows({}, rows)) {
                const StringView group = GetCommandGroup(row->id.ToStringView());
                const auto at = std::ranges::find_if(counted, [group](const Counted& entry) { return entry.group == group; });
                if (at == counted.end()) {
                    counted.push_back({group, 1});
                } else {
                    ++at->count;
                }
                ++total;
            }
            EditorCommandGroupsAnswer answer;
            answer.total = total;
            for (const Counted& entry : counted) {
                EditorCommandGroupAnswer group;
                group.count = entry.count;
                group.group = TextView(entry.group);
                answer.groups.push_back(group);
            }
            call.ReplyObject(answer);
        }

        void AnswerRows(ControlCall& call, Span<const EditorCommand> rows, const Optional<String>& group, const Optional<String>& query) {
            EditorCommandRowsAnswer answer;
            bool truncated = false;
            for (const EditorCommand* const row : ListableRows(query ? StringView(*query) : StringView(), rows)) {
                const StringView id = row->id.ToStringView();
                if (group && GetCommandGroup(id) != StringView(*group)) {
                    continue;
                }
                if (answer.rows.size() == kMaxCommandRows) {
                    truncated = true;
                    break;
                }
                EditorCommandRowAnswer entry;
                entry.id = TextView(id);
                entry.label = TextView(row->title);
                answer.rows.push_back(entry);
            }
            if (truncated) {
                answer.truncated = true;
            }
            call.ReplyObject(answer);
        }

        void AnswerInfo(ControlCall& call, const EditorCommand& row) {
            const StringView id = row.id.ToStringView();
            const Optional<StringView> refusal = FindAgentRefusal(id);
            const bool available = IsEditorCommandAvailable(id);
            EditorCommandInfoAnswer answer;
            answer.available = available;
            answer.enabled = available && !refusal && FindClosedOwner(id) == nullptr;
            answer.group = TextView(GetCommandGroup(id));
            answer.id = TextView(id);
            answer.label = TextView(row.title);
            if (refusal) {
                answer.denied = TextView(*refusal);
            }
            String chord;
            if (row.defaultChord) {
                chord = ToString(*row.defaultChord);
                answer.chord = TextView(StringView(chord));
            }
            if (const EditorCommandArgument* const argument = FindCommandArgument(id)) {
                EditorCommandArgumentAnswer described;
                described.kind = argument->kind;
                described.meaning = TextView(argument->meaning);
                described.required = argument->required;
                for (const StringView value : argument->values) {
                    described.values.push_back(TextView(value));
                }
                answer.argument = std::move(described);
            }
            if (const IPanelControl* const panel = FindPanelOf(id)) {
                EditorCommandPanelAnswer described;
                described.id = TextView(StringView(panel->GetPanelId()));
                described.open = panel->IsPanelOpen();
                described.openCommand = TextView(StringView(panel->GetOpenCommand()));
                described.title = TextView(StringView(panel->GetPanelTitle()));
                answer.panel = described;
            }
            call.ReplyObject(answer);
        }

        /// A string member that may be absent; a member of another type is the caller's mistake
        std::expected<Optional<String>, ControlError> ReadOptionalString(JsonView params, StringView key) {
            if (!FindParam(params, key)) {
                return Optional<String>();
            }
            Optional<String> text = GetParamString(params, key);
            if (!text) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to be a string", key)));
            }
            return text;
        }

        void HandleList(ControlCall& call, const CommandSource& source) {
            const std::expected<Optional<String>, ControlError> group = ReadOptionalString(call.Params(), "group");
            if (!group) {
                call.Fail(group.error());
                return;
            }
            const std::expected<Optional<String>, ControlError> query = ReadOptionalString(call.Params(), "query");
            if (!query) {
                call.Fail(query.error());
                return;
            }
            const std::expected<Optional<String>, ControlError> id = ReadOptionalString(call.Params(), "id");
            if (!id) {
                call.Fail(id.error());
                return;
            }
            const Span<const EditorCommand> rows = source.provider();
            if (*id) {
                if (*group || *query) {
                    call.Fail(ControlErrors::kInvalidParams, "'id' reads one row: leave out 'group' and 'query'");
                    return;
                }
                const EditorCommand* const row = FindRow(rows, **id);
                if (row == nullptr) {
                    call.Fail(EditorCommandControlErrors::kUnknownCommand, Format("no command '{}': editor_commands with a 'query' finds one", ShownClientText(**id)));
                    return;
                }
                AnswerInfo(call, *row);
                return;
            }
            if (*group || *query) {
                AnswerRows(call, rows, *group, *query);
                return;
            }
            AnswerGroups(call, rows);
        }

        /// The argument as the event carries it: a string, or a number written as text. Nothing when the call has none
        std::expected<Optional<String>, ControlError> ReadArgument(JsonView params) {
            const Optional<JsonView> member = FindParam(params, "argument");
            if (!member) {
                return Optional<String>();
            }
            if (Optional<String> text = GetParamString(params, "argument")) {
                return text;
            }
            if (const Optional<double> number = GetParamNumber(params, "argument")) {
                return Optional<String>(Format("{}", *number));
            }
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'argument' has to be a string or a number"));
        }

        /// What is wrong with @p argument for the row @p id, or nothing. A row that takes none refuses one: the editor would take it for the text of a field
        Optional<String> CheckArgument(StringView id, const Optional<String>& argument) {
            const EditorCommandArgument* const spec = FindCommandArgument(id);
            if (spec == nullptr) {
                return argument ? Optional<String>(Format("'{}' takes no argument", id)) : Optional<String>();
            }
            if (!argument || argument->empty()) {
                return spec->required ? Optional<String>(Format("'{}' needs an 'argument': {}", id, spec->meaning)) : Optional<String>();
            }
            if (spec->kind == EditorArgumentKind::Number && !StringUtils::ParseNumber<double>(StringView(*argument))) {
                return Format("'argument' of '{}' has to be a number: {}", id, spec->meaning);
            }
            if (spec->kind == EditorArgumentKind::Literal && std::ranges::find(spec->values, StringView(*argument)) == spec->values.end()) {
                String values;
                for (const StringView value : spec->values) {
                    if (!values.empty()) {
                        values.append(", ");
                    }
                    values.append(value.data(), value.size());
                }
                return Format("'argument' of '{}' has to be one of: {}", id, values);
            }
            return std::nullopt;
        }

        void HandleRun(ControlCall& call, const CommandSource& source) {
            const std::expected<String, ControlError> id = RequireParamString(call.Params(), "id");
            if (!id) {
                call.Fail(id.error());
                return;
            }
            const std::expected<Optional<String>, ControlError> argument = ReadArgument(call.Params());
            if (!argument) {
                call.Fail(argument.error());
                return;
            }
            const EditorCommand* const row = FindRow(source.provider(), *id);
            if (row == nullptr) {
                call.Fail(EditorCommandControlErrors::kUnknownCommand, Format("no command '{}': editor_commands with a 'query' finds one", ShownClientText(*id)));
                return;
            }
            const StringView rowId = row->id.ToStringView();
            if (const Optional<StringView> refusal = FindAgentRefusal(rowId)) {
                call.Fail(EditorCommandControlErrors::kCommandDenied, *refusal);
                return;
            }
            if (const Optional<String> problem = CheckArgument(rowId, *argument)) {
                call.Fail(ControlErrors::kInvalidParams, *problem);
                return;
            }
            if (!IsEditorCommandAvailable(rowId)) {
                call.Fail(EditorCommandControlErrors::kCommandUnavailable, Format("'{}' is not offered by this editor (a browser page or a program without the tool it needs)", rowId));
                return;
            }
            if (const IPanelControl* const closed = FindClosedOwner(rowId)) {
                const String& opener = closed->GetOpenCommand();
                call.Fail(EditorCommandControlErrors::kPanelClosed,
                          opener.empty() ? Format("'{}' is a button of the panel '{}', which is closed", rowId, closed->GetPanelTitle())
                                         : Format("'{}' is a button of the panel '{}', which is closed: run '{}' to open it, then '{}' again", rowId, closed->GetPanelTitle(), opener, rowId));
                return;
            }
            const String panelId = [&] {
                const IPanelControl* const panel = FindPanelOf(rowId);
                return panel != nullptr ? panel->GetPanelId() : String();
            }();
            // The row's own pool entry: the client's text never reaches the pool
            EditorCommandEvent::Emit(row->id, argument->value_or(String()));
            call.DeferFrames(1, [command = row->id, argument = *argument, panelId](ControlCall& done) {
                EditorCommandRanAnswer answer;
                answer.command = TextView(command.ToStringView());
                if (argument) {
                    answer.argument = TextView(StringView(*argument));
                }
                // The panel may have gone with the command: leave it out then
                if (!panelId.empty()) {
                    if (const IPanelControl* const panel = PanelControlRegistry::GetInstance().Find(panelId)) {
                        EditorCommandRanPanelAnswer described;
                        described.id = TextView(StringView(panel->GetPanelId()));
                        described.open = panel->IsPanelOpen();
                        described.title = TextView(StringView(panel->GetPanelTitle()));
                        answer.panel = described;
                    }
                }
                done.ReplyObject(answer);
            });
        }

    }  // namespace

    void RegisterEditorCommandControl(ControlService& service, EditorCommandProvider provider) {
        const CommandSourcePtr source = New<CommandSource>(std::move(provider));
        service.RegisterHandler(kListMethod, [source](ControlCall& call) { HandleList(call, *source); });
        service.RegisterHandler(kRunMethod, [source](ControlCall& call) { HandleRun(call, *source); });
        service.DescribeMethod(kListMethod, {"The commands of the editor's command table, which the menus, the toolbar and the palette run. No argument: the groups with their counts. 'group' or "
                                             "'query' (the palette's search): the rows, at most 50. 'id': one row in full, with its argument, the panel it belongs to and whether it can run now",
                                             {{"group", "string", false, "The text of an id before its first dot, such as view or export"},
                                              {"query", "string", false, "Words of a title or an id, as typed in the command palette"},
                                              {"id", "string", false, "One command's id, such as view.poolStrings"}},
                                             /*quiet=*/true});
        service.DescribeMethod(
            kRunMethod, {"Runs a command of the table as a click on its menu item or button does, and answers after the frame it ran in. A button of a panel runs only while its panel "
                         "is open: open it with its view.* command first. Rows an agent may not run are refused with the reason",
                         {{"id", "string", true, "The command's id, from editor_commands"}, {"argument", "string", false, "The argument the row takes, which editor_commands says with its id"}}});
    }

    void UnregisterEditorCommandControl(ControlService& service) {
        service.UnregisterHandler(kListMethod);
        service.UnregisterHandler(kRunMethod);
    }

}  // namespace BECore
