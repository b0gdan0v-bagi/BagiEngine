#include "EditorCommandControl.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Application/EditorRelaunch.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Events/ApplicationEvents.h>
#include <Generated/EditorCommandControl.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/CommandFilter.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/KeyChord.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/PanelAssets/PanelControl.h>
#include <Widgets/PanelAssets/PanelRootControl.h>

namespace BECore {

    namespace {

        constexpr StringView kListMethod = "editor_commands";
        constexpr StringView kRunMethod = "editor_command";
        constexpr StringView kGroupGate = "editor_command_group";

        /// What both handlers read the rows through; shared, because each registered handler owns a copy of the pointer
        struct CommandSource : RefCounted {
            CommandSource(EditorCommandProvider provider, EditorUnsavedProvider unsaved, EditorReadyProvider ready)
                : provider(std::move(provider)), unsaved(std::move(unsaved)), ready(std::move(ready)) {}

            EditorCommandProvider provider;
            EditorUnsavedProvider unsaved;
            EditorReadyProvider ready;
            /// Set when the `editor_command` handler of this registration is gone: a call still waiting must not ask the providers, whose owner may be dead
            bool ended = false;
        };

        using CommandSourcePtr = IntrusivePtr<CommandSource>;

        /// Owned by the registered `editor_command` handler alone, never by a deferred call, so its destructor marks the end of the registration
        struct RegistrationEnd {
            explicit RegistrationEnd(CommandSourcePtr source) : source(std::move(source)) {}
            ~RegistrationEnd() {
                source->ended = true;
            }

            RegistrationEnd(const RegistrationEnd&) = delete;
            RegistrationEnd& operator=(const RegistrationEnd&) = delete;

            CommandSourcePtr source;
        };

        /// Hears whether a command, while it is emitted, asked the application to end the editor: a row that would may refuse by its own state
        class EndRequestListener : public SubscriptionHolder {
        public:
            EndRequestListener() {
                Subscribe<ApplicationEvents::EndEditorRequestEvent, &EndRequestListener::OnEndRequest>(this);
            }

            [[nodiscard]] bool Heard() const {
                return _heard;
            }

        private:
            void OnEndRequest(const ApplicationEvents::EndEditorRequestEvent& /*event*/) {
                _heard = true;
            }

            bool _heard = false;
        };

        const EditorCommand* FindRow(Span<const EditorCommand> rows, StringView id) {
            for (const EditorCommand& row : rows) {
                if (row.id.ToStringView() == id) {
                    return &row;
                }
            }
            return nullptr;
        }

        /// What an open edit group refuses of `editor_command`, by the rule of the row it names. A call that names no row is left to the handler's answer
        Optional<ControlError> AskGroupGate(CommandSource& source, const ControlCall& call) {
            if (call.GetMethod() != kRunMethod) {
                return std::nullopt;
            }
            const Optional<String> id = GetParamString(call.Params(), "id");
            if (!id) {
                return std::nullopt;
            }
            const EditorCommand* const row = FindRow(source.provider(), *id);
            if (row == nullptr || row->sceneGroup == SceneGroupRule::Nothing) {
                return std::nullopt;
            }
            return RefuseInOpenGroup(CoreManager::GetSceneEditHistory(), CoreManager::FindActiveScene(), call, row->sceneGroup);
        }

        /// The panels that own the row as a button: the first open one, else the first of all
        struct ButtonOwners {
            IPanelControl* open = nullptr;
            IPanelControl* first = nullptr;
        };

        ButtonOwners FindButtonOwners(StringView commandId) {
            ButtonOwners owners;
            for (IPanelControl* const panel : PanelControlRegistry::GetInstance().FindOwners(commandId)) {
                if (panel->IsPanelOpen()) {
                    owners.open = panel;
                    break;
                }
                owners.first = owners.first != nullptr ? owners.first : panel;
            }
            return owners;
        }

        /// The panel the row opens, or else the first panel that owns the row as a button and is open (the first one when none is)
        IPanelControl* FindPanelOf(StringView commandId) {
            for (const PanelControlRegistry::Entry& entry : PanelControlRegistry::GetInstance().GetEntries()) {
                if (StringView(entry.panel->GetOpenCommand()) == commandId) {
                    return entry.panel;
                }
            }
            const ButtonOwners owners = FindButtonOwners(commandId);
            return owners.open != nullptr ? owners.open : owners.first;
        }

        /// The first panel that owns the row as a button when every such panel is closed (a button acts only while its panel is open); null when one is open or none owns it
        IPanelControl* FindClosedOwner(StringView commandId) {
            // A command of a document kind is run by the Documents model, whatever panel has a button of it
            if (AppDocuments::FindExistingCommand(commandId) != nullptr) {
                return nullptr;
            }
            const ButtonOwners owners = FindButtonOwners(commandId);
            return owners.open == nullptr ? owners.first : nullptr;
        }

        /// The controls of @p controls an agent sets before it runs @p commandId: those that name it first, then the rest in tree order, at most `kMaxCommandInputs`
        Vector<const PanelControlInfo*> PickInputs(const Vector<PanelControlInfo>& controls, StringView commandId) {
            Vector<const PanelControlInfo*> picked;
            for (const bool namesRow : {true, false}) {
                for (const PanelControlInfo& info : controls) {
                    const bool names = StringView(info.submitCommand) == commandId || StringView(info.commitCommand) == commandId;
                    if (picked.size() < kMaxCommandInputs && IsSettable(info) && names == namesRow) {
                        picked.push_back(&info);
                    }
                }
            }
            return picked;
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
            const Optional<StringView> unavailable = FindEditorCommandUnavailableReason(id);
            const bool available = !unavailable;
            EditorCommandInfoAnswer answer;
            answer.available = available;
            if (unavailable) {
                answer.unavailable = TextView(*unavailable);
            }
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
            for (const EditorLongRow& longRow : GetLongCommands()) {
                if (longRow.id == id) {
                    ArenaVector<TextView> watched;
                    for (const StringView bind : longRow.watch) {
                        watched.push_back(TextView(bind));
                    }
                    answer.watch = std::move(watched);
                    break;
                }
            }
            Vector<PanelControlInfo> controls;
            if (const IPanelControl* const panel = FindPanelOf(id)) {
                controls = CollectAgentControls(*panel);
                EditorCommandPanelAnswer described;
                described.id = TextView(StringView(panel->GetPanelId()));
                described.open = panel->IsPanelOpen();
                described.openCommand = TextView(StringView(panel->GetOpenCommand()));
                described.title = TextView(StringView(panel->GetPanelTitle()));
                answer.panel = described;
            }
            // The views point into @p controls, which lives until the reply is written
            const Vector<const PanelControlInfo*> inputs = PickInputs(controls, id);
            if (!inputs.empty()) {
                ArenaVector<EditorCommandInputAnswer> listed;
                for (const PanelControlInfo* const info : inputs) {
                    EditorCommandInputAnswer input;
                    input.bind = TextView(StringView(info->bindText));
                    if (!info->tooltip.empty()) {
                        input.help = TextView(ClipAtCharacter(info->tooltip, kMaxInputHelpBytes));
                    }
                    input.kind = TextView(PanelKindName(info->kind));
                    listed.push_back(input);
                }
                answer.inputs = std::move(listed);
            }
            call.ReplyObject(answer);
        }

        void HandleList(ControlCall& call, const CommandSource& source) {
            const std::expected<Optional<String>, ControlError> group = ReadOptionalParam<String>(call.Params(), "group");
            if (!group) {
                call.Fail(group.error());
                return;
            }
            const std::expected<Optional<String>, ControlError> query = ReadOptionalParam<String>(call.Params(), "query");
            if (!query) {
                call.Fail(query.error());
                return;
            }
            const std::expected<Optional<String>, ControlError> id = ReadOptionalParam<String>(call.Params(), "id");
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

        /// The largest whole number a double holds exactly: an index or an id above it could not be told from its neighbour
        constexpr double kMaxExactInteger = 9007199254740992.0;

        bool IsWholeInRange(double number) {
            return number >= 0.0 && number <= kMaxExactInteger && number == std::floor(number);
        }

        /// The whole number the text spells (`3`, `3.0`, `3e2`), or nothing for a fraction, a negative, a non-finite or an out-of-range one
        Optional<int64_t> ParseWholeNumber(StringView text) {
            const Optional<double> number = StringUtils::ParseNumber<double>(text);
            if (!number || !IsWholeInRange(*number)) {
                return std::nullopt;
            }
            return static_cast<int64_t>(*number);
        }

        /// The argument as the event carries it: a string, or a number written as text. Nothing when the call has none
        std::expected<Optional<String>, ControlError> ReadArgument(JsonView params) {
            if (!FindGivenParam(params, "argument")) {
                return Optional<String>();
            }
            if (Optional<String> text = GetParamString(params, "argument")) {
                return text;
            }
            if (const Optional<double> number = GetParamNumber(params, "argument")) {
                // A whole number as an integer, so an id never reaches the event in exponent form
                if (IsWholeInRange(*number)) {
                    return Optional<String>(Format("{}", static_cast<int64_t>(*number)));
                }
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
            if (spec->kind == EditorArgumentKind::Number) {
                const Optional<double> number = StringUtils::ParseNumber<double>(StringView(*argument));
                if (!number || !std::isfinite(*number)) {
                    return Format("'argument' of '{}' has to be a finite number: {}", id, spec->meaning);
                }
            }
            if (spec->kind == EditorArgumentKind::Integer && !ParseWholeNumber(StringView(*argument))) {
                return Format("'argument' of '{}' has to be a whole number from 0 to 2^53: {}", id, spec->meaning);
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

        /// The command line that starts an editor like this one, the MCP server on the port it has now
        String MakeStartLine(const ControlService& service) {
            const CommandLine& commandLine = CoreManager::GetCommandLine();
            EditorRelaunch relaunch;
            relaunch.startFolder.assign(commandLine.GetStartFolder().data(), commandLine.GetStartFolder().size());
            if (service.GetMcpStatus().listening) {
                relaunch.mcpPort = service.GetMcpStatus().port;
            }
            const auto program = ResolveExportExecutable(commandLine.GetProgramPath());
            Vector<String> words = MakeRelaunchArguments(commandLine.GetArguments(), relaunch);
            words.insert(words.begin(), program ? *program : String(commandLine.GetProgramPath().data(), commandLine.GetProgramPath().size()));
            String line;
            for (const String& word : words) {
                if (!line.empty()) {
                    line.push_back(' ');
                }
                const bool quoted = word.find(' ') != String::npos;
                line += quoted ? Format("\"{}\"", word) : word;
            }
            return line;
        }

        /// How an agent gets an editor again after the row @p ending
        String MakeReconnect(const ControlService& service, EditorEnding ending) {
            if (ending == EditorEnding::Play) {
                return String("This server stays: editor_command mode.toggle returns to the editor.");
            }
            const bool mcp = service.GetMcpStatus().listening;
            if (ending == EditorEnding::Restart) {
                return String(mcp ? "The same URL and the same token work again: wait a few seconds, then call status." : "Wait a few seconds, connect to the same port again and call status.");
            }
            String text = Format("Start it again with: {}", MakeStartLine(service));
            if (mcp) {
                text += ". Only the token of the mcp-token file works then, not one issued to a client.";
            }
            return text;
        }

        /// The refusal of a row that would end the editor over unsaved edits
        Optional<String> FindUnsavedProblem(StringView id, const CommandSource& source) {
            const Vector<String> unsaved = source.unsaved();
            if (unsaved.empty()) {
                return std::nullopt;
            }
            String ids;
            for (const String& one : unsaved) {
                if (!ids.empty()) {
                    ids += ", ";
                }
                ids += one;
            }
            return Format("'{}' would lose the unsaved edits of {}: save them, or pass discard: true", id, ids);
        }

        /// The sentence quotes the client's argument and the document's own words, so it is cut and cleaned
        String MakeOpenFailure(const AppDocuments& documents) {
            String kinds;
            size_t listed = 0;
            for (const IntrusivePtr<IAppDocument>& document : documents.GetDocuments()) {
                if (listed == kMaxOpenKinds) {
                    kinds += ", ...";
                    break;
                }
                kinds += Format("{}{}", listed == 0 ? "" : ", ", document->GetKind().ToStringView());
                ++listed;
            }
            return Format("{} The argument of document.open is kind/name; the kinds: {}.", Utf8::QuotableText(StringView(documents.GetOpenFailure()), kMaxOpenSentenceBytes),
                          kinds.empty() ? StringView("none") : StringView(kinds));
        }

        /// The answer of a long row: the members of `EditorCommandRanAnswer` in its (alphabetical) order, `job` when the command started a job, then `started` and the
        /// watched values after the frame the command ran in. @p panel is null when it went with the command, which leaves `panel` out and `watch` empty
        void AnswerLongRan(ControlCall& done, StringView command, const Optional<String>& argument, const Optional<String>& job, const IPanelControl* panel, const EditorLongRow& longRow) {
            done.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                if (argument) {
                    writer.Member("argument", StringView(*argument));
                }
                writer.Member("command", command);
                if (job) {
                    writer.Member("job", StringView(*job));
                }
                if (panel != nullptr) {
                    writer.Key("panel");
                    writer.BeginObject();
                    writer.Member("id", StringView(panel->GetPanelId()));
                    writer.Member("open", panel->IsPanelOpen());
                    writer.Member("title", StringView(panel->GetPanelTitle()));
                    writer.EndObject();
                }
                writer.Member("ran", true);
                writer.Member("started", true);
                writer.Key("watch");
                if (panel != nullptr) {
                    WriteBindValues(writer, *panel, longRow.watch);
                } else {
                    writer.BeginArray();
                    writer.EndArray();
                }
                writer.EndObject();
            });
        }

        /// The job kind of a document command that starts an operation, registered under the command's id when @p service does not know it yet, so no order of
        /// start-up matters. Empty for any other row; the text is the pool's
        StringView FindDocumentJobKind(ControlService& service, StringView rowId) {
            AppDocumentCommandEntry* const command = AppDocuments::FindExistingCommand(rowId);
            if (command == nullptr || command->job == nullptr) {
                return {};
            }
            const StringView kind = command->id.ToStringView();
            if (!service.Jobs().GetOperation(kind)) {
                command->jobKind = service.Jobs().RegisterKind(kind, *command->job);
            }
            return kind;
        }

        void HandleRun(ControlService& service, ControlCall& call, const CommandSource& source) {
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
            const std::expected<Optional<bool>, ControlError> discard = ReadOptionalParam<bool>(call.Params(), "discard");
            if (!discard) {
                call.Fail(discard.error());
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
            const EditorEndingRow* const ending = FindEndingRow(rowId, argument->value_or(String()));
            if (ending == nullptr && discard->value_or(false)) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' does not end the editor: it takes no 'discard'", rowId));
                return;
            }
            // `3.0` and `3e0` reach the row as `3`, the text its subscriber reads as an index
            Optional<String> text = *argument;
            if (const EditorCommandArgument* const spec = FindCommandArgument(rowId); spec != nullptr && spec->kind == EditorArgumentKind::Integer && text) {
                text = Format("{}", *ParseWholeNumber(StringView(*text)));
            }
            if (const Optional<StringView> reason = FindEditorCommandUnavailableReason(rowId)) {
                call.Fail(EditorCommandControlErrors::kCommandUnavailable, Format("'{}' is not offered by this editor: {}", rowId, *reason));
                return;
            }
            if (const IPanelControl* const closed = FindClosedOwner(rowId)) {
                const String& opener = closed->GetOpenCommand();
                call.Fail(EditorCommandControlErrors::kPanelClosed,
                          opener.empty() ? Format("'{}' is a button of the panel '{}', which is closed", rowId, closed->GetPanelTitle())
                                         : Format("'{}' is a button of the panel '{}', which is closed: run '{}' to open it, then '{}' again", rowId, closed->GetPanelTitle(), opener, rowId));
                return;
            }
            if (ending != nullptr && !discard->value_or(false)) {
                if (const Optional<String> problem = FindUnsavedProblem(rowId, source)) {
                    call.Fail(EditorCommandControlErrors::kUnsavedChanges, *problem);
                    return;
                }
            }
            // Made before the command runs: the ports are those of the editor that is about to go
            const String reconnect = ending != nullptr ? MakeReconnect(service, ending->ending) : String();
            const String panelId = [&] {
                const IPanelControl* const panel = FindPanelOf(rowId);
                return panel != nullptr ? panel->GetPanelId() : String();
            }();
            const EditorLongRow* const longRow = FindLongCommand(rowId, text.value_or(String()));
            // A job is made for an operation this command started, so the kind's serial is read before the panel hears it. A kind that is not registered (the Play mode, a
            // host without the model) is no job
            const StringView jobKind = longRow != nullptr ? longRow->jobKind : FindDocumentJobKind(service, rowId);
            Optional<uint64_t> operationBefore;
            if (!jobKind.empty()) {
                operationBefore = service.Jobs().GetOperation(jobKind);
            }
            // The command is only emitted, so a failed open is told apart by the count the registry keeps
            Optional<uint64_t> openFailuresBefore;
            if (rowId == EditorCommandIds::kDocumentOpen.View()) {
                openFailuresBefore = AppDocuments::GetInstance().GetOpenFailureCount();
            }
            bool closing = false;
            {
                const EndRequestListener listener;
                // The row's own pool entry: the client's text never reaches the pool
                EditorCommandEvent::Emit(row->id, text.value_or(String()));
                // A switch of the run mode is no request to the application: it waits in the widget manager for the end of the frame
                closing = listener.Heard() || (ending != nullptr && ending->ending == EditorEnding::Play && CoreManager::GetWidgetManager().HasPendingMode());
            }
            if (openFailuresBefore && AppDocuments::GetInstance().GetOpenFailureCount() != *openFailuresBefore) {
                call.Fail(EditorCommandControlErrors::kOpenFailed, MakeOpenFailure(AppDocuments::GetInstance()));
                return;
            }
            const bool failed = ending != nullptr && !closing && !ending->failurePanel.empty();
            call.DeferFrames(1, [&service, client = IntrusivePtr<ControlClient>(call.GetClient()), command = row->id, argument = text, panelId = failed ? String(ending->failurePanel) : panelId,
                                 longRow, jobKind, operationBefore, ending = closing ? ending : nullptr, reconnect](ControlCall& done) {
                const IPanelControl* const panel = panelId.empty() ? nullptr : PanelControlRegistry::GetInstance().Find(panelId);
                Optional<String> job;
                if (operationBefore) {
                    job = service.Jobs().Adopt(jobKind, client, *operationBefore);
                }
                if (longRow != nullptr) {
                    AnswerLongRan(done, command.ToStringView(), argument, job, panel, *longRow);
                    return;
                }
                EditorCommandRanAnswer answer;
                answer.command = TextView(command.ToStringView());
                if (argument) {
                    answer.argument = TextView(StringView(*argument));
                }
                if (job) {
                    answer.job = TextView(StringView(*job));
                }
                if (ending != nullptr) {
                    answer.closing = TextView(ending->closing);
                    answer.reconnect = TextView(StringView(reconnect));
                }
                // The panel may have gone with the command: leave it out then
                if (panel != nullptr) {
                    EditorCommandRanPanelAnswer described;
                    described.id = TextView(StringView(panel->GetPanelId()));
                    described.open = panel->IsPanelOpen();
                    described.title = TextView(StringView(panel->GetPanelTitle()));
                    answer.panel = described;
                }
                done.ReplyObject(answer);
            });
        }

        /// The first frame sets the panels, and would take back what a command before it opened or moved: such a call waits for that frame
        void RunWhenReady(ControlService& service, ControlCall& call, const CommandSourcePtr& source) {
            if (source->ended) {
                call.Fail(EditorControlErrors::kNotEditor, "the editor left before it ran the command");
                return;
            }
            if (source->ready && !source->ready()) {
                call.DeferFrames(1, [&service, source](ControlCall& done) { RunWhenReady(service, done, source); });
                return;
            }
            HandleRun(service, call, *source);
        }

        /// `editor_command` while no editor panel exists, which is the Play run mode: the one row that leads back
        void HandleRunInPlay(ControlCall& call) {
            const std::expected<String, ControlError> id = RequireParamString(call.Params(), "id");
            if (!id) {
                call.Fail(id.error());
                return;
            }
            const StringView toggle = PoolString(EditorCommandIds::kModeToggle).ToStringView();
            if (StringView(*id) != toggle) {
                call.Fail(EditorControlErrors::kNotEditor, Format("in the Play run mode only '{}' runs: it returns to the editor", toggle));
                return;
            }
            if (FindGivenParam(call.Params(), "argument") || FindGivenParam(call.Params(), "discard")) {
                call.Fail(ControlErrors::kInvalidParams, Format("in the Play run mode '{}' takes its 'id' alone", toggle));
                return;
            }
            CoreManager::GetWidgetManager().RequestMode(RunMode::Editor);
            call.DeferFrames(1, [toggle](ControlCall& done) {
                EditorCommandRanAnswer answer;
                answer.command = TextView(toggle);
                done.ReplyObject(answer);
            });
        }

    }  // namespace

    void RegisterEditorCommandControl(ControlService& service, EditorCommandProvider provider, EditorUnsavedProvider unsaved, EditorReadyProvider ready) {
        const CommandSourcePtr source = New<CommandSource>(std::move(provider), std::move(unsaved), std::move(ready));
        service.SetCallGate(kGroupGate, [source](const ControlCall& call) { return AskGroupGate(*source, call); });
        service.RegisterHandler(kListMethod, [source](ControlCall& call) { HandleList(call, *source); });
        service.RegisterHandler(kRunMethod, [&service, end = MakeUnique<RegistrationEnd>(source)](ControlCall& call) { RunWhenReady(service, call, end->source); });
        service.DescribeMethod(kListMethod, {"The commands of the editor's command table, which the menus, the toolbar and the palette run. No argument: the groups with their counts. 'group' or "
                                             "'query' (the palette's search): the rows, at most 50. 'id': one row in full, with its argument, the panel it belongs to, the fields of that panel to set "
                                             "first (inputs), whether it can run now and, for a long row, the panel values (watch) that show its progress",
                                             {{"group", "string", false, "The text of an id before its first dot, such as view or export"},
                                              {"query", "string", false, "Words of a title or an id, as typed in the editor's search"},
                                              {"id", "string", false, "One command's id, such as view.poolStrings"}},
                                             /*quiet=*/true});
        service.DescribeMethod(kRunMethod,
                               {"Runs a command of the table as a click on its menu item or button does, and answers after the frame it ran in. A button of a panel runs only while its panel "
                                "is open: open it with its view.* command first. Rows an agent may not run are refused with the reason. A long row (export, generate) answers started with the "
                                "panel values to watch: read them again with editor_panels. A command that started an operation answers job, which job_status follows. A row that ends the editor "
                                "(file.quit, file.restart, project.open, project.new.create "
                                "with here) is refused over unsaved edits and answers closing and reconnect",
                                {{"id", "string", true, "The command's id, from editor_commands"},
                                 {"argument", "string", false, "The argument the row takes, which editor_commands says with its id"},
                                 {"discard", "boolean", false, "For a row that ends the editor: do it although there are unsaved edits"}}});
    }

    void UnregisterEditorCommandControl(ControlService& service) {
        // The gate reads the rows through what is about to die; `mode.toggle` alone is left, which no group refuses
        service.SetCallGate(kGroupGate, {});
        service.UnregisterHandler(kListMethod);
        service.UnregisterHandler(kRunMethod);
        service.RegisterHandler(kRunMethod, &HandleRunInPlay);
        service.DescribeMethod(kRunMethod, {"Outside the editor: runs mode.toggle alone, which returns from the Play run mode to the editor", {{"id", "string", true, "mode.toggle"}}});
    }

}  // namespace BECore
