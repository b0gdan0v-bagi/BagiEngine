#include "PanelRootControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/PanelAccess.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>

namespace BECore {

    namespace {

        constexpr StringView kReadMethod = "editor_panels";
        constexpr StringView kSetMethod = "editor_panel_set";

        constexpr uint64_t kFnvOffset = 14695981039346656037ULL;
        constexpr uint64_t kFnvPrime = 1099511628211ULL;
        constexpr size_t kUtf8ContinuationMask = 0xC0;
        constexpr size_t kUtf8ContinuationBits = 0x80;

        /// What the handlers share: one surface, so its compiled paths are made once. Each registered handler owns a copy of the pointer
        struct PanelControlState : RefCounted {
            PanelControlSurface surface;
        };

        using StatePtr = IntrusivePtr<PanelControlState>;

        /// 0 a control, 1 a read-out or a table, 2 a state: the lower one stands for a binding the asset names more than once
        int Rank(const PanelControlInfo& info) {
            if (IsSettable(info)) {
                return 0;
            }
            return info.kind == PanelControlKind::State ? 2 : 1;
        }

        const PanelControlInfo* FindInfo(const Vector<PanelControlInfo>& infos, StringView bind, bool writableOnly) {
            for (const PanelControlInfo& info : infos) {
                if (StringView(info.bindText) == bind && (!writableOnly || IsSettable(info))) {
                    return &info;
                }
            }
            return nullptr;
        }

        String VersionOf(StringView text) {
            uint64_t hash = kFnvOffset;
            for (const char c : text) {
                hash ^= static_cast<uint8_t>(c);
                hash *= kFnvPrime;
            }
            return Format("{:016x}", hash);
        }

        /// A text value as an answer carries it: cut at @p cap, `clipped` told by the caller
        StringView ShownText(const PanelValue& value, size_t cap, bool& clipped) {
            const StringView shown = ClipAtCharacter(value.text, cap);
            clipped = shown.size() < value.text.size();
            return shown;
        }

        void WriteScalar(JsonWriter& writer, const PanelValue& value, size_t cap) {
            switch (value.kind) {
                case PanelValueKind::Text:
                    writer.Value(ClipAtCharacter(value.text, cap));
                    return;
                case PanelValueKind::Bool:
                    writer.Value(value.flag);
                    return;
                case PanelValueKind::Number:
                    if (value.integer) {
                        writer.Value(static_cast<int64_t>(value.number));
                    } else {
                        writer.Value(value.number);
                    }
                    return;
                case PanelValueKind::None:
                case PanelValueKind::Rows:
                    writer.Null();
                    return;
            }
        }

        /// The panels' own message when a panel or a binding of it is refused, or nothing
        Optional<StringView> Refusal(const IPanelControl& panel, StringView bind = {}) {
            if (const Optional<StringView> reason = FindPanelRefusal(panel)) {
                return reason;
            }
            if (!bind.empty()) {
                return FindBindingRefusal(panel.GetPanelId(), bind);
            }
            return std::nullopt;
        }

        void FailUnknownPanel(ControlCall& call, StringView id) {
            call.Fail(PanelRootControlErrors::kUnknownPanel, Format("no panel '{}': editor_panels with no argument lists the ones you may use", ShownClientText(id)));
        }

        /// The panel an agent may use, or null with the call answered
        IPanelControl* ResolvePanel(ControlCall& call, StringView id) {
            IPanelControl* const panel = PanelControlRegistry::GetInstance().Find(id);
            if (panel == nullptr) {
                FailUnknownPanel(call, id);
                return nullptr;
            }
            if (const Optional<StringView> reason = FindPanelRefusal(*panel)) {
                call.Fail(PanelRootControlErrors::kPanelDenied, *reason);
                return nullptr;
            }
            return panel;
        }

        bool HasControls(const IPanelControl& panel) {
            for (const PanelControlInfo& info : CollectAgentControls(panel)) {
                if (info.kind != PanelControlKind::State) {
                    return true;
                }
            }
            return false;
        }

        /// The members of one row of the list of all panels; what does not apply to it is left out
        void WritePlace(JsonWriter& writer, const PanelListRow& row) {
            writer.BeginObject();
            if (!row.command.empty()) {
                writer.Member("command", StringView(row.command));
            }
            if (row.front) {
                writer.Member("front", *row.front);
            }
            writer.Member("id", row.id);
            writer.Member("open", row.open);
            if (row.pinned) {
                writer.Member("pinned", *row.pinned);
            }
            if (row.place) {
                writer.Member("place", EnumUtils<PanelPlace>::ToPoolString(*row.place).ToStringView());
            }
            writer.Member("title", StringView(row.title));
            writer.EndObject();
        }

        /// The member `layout`: what a workspace sets, as the dock has it now
        void WriteLayout(JsonWriter& writer, const PanelShellModel& model) {
            writer.Key("layout");
            writer.BeginObject();
            writer.Member("bottomHeight", model.GetBottomHeight());
            writer.Member("chatShown", model.IsChatShown());
            writer.Member("leftWidth", model.GetLeftWidth());
            writer.Key("rail");
            writer.BeginArray();
            for (const PoolString id : model.GetRail()) {
                writer.Value(id.ToStringView());
            }
            writer.EndArray();
            writer.Member("rightBottomHeight", model.GetRightBottomHeight());
            writer.Member("rightWidth", model.GetChatWidth());
            writer.Member("workspace", model.GetPreset().ToStringView());
            writer.EndObject();
        }

        void AnswerList(ControlCall& call) {
            call.Reply([](JsonWriter& writer) {
                uint64_t total = 0;
                writer.BeginObject();
                writer.Key("panels");
                writer.BeginArray();
                for (const PanelControlRegistry::Entry& entry : PanelControlRegistry::GetInstance().GetEntries()) {
                    const IPanelControl& panel = *entry.panel;
                    if (FindPanelRefusal(panel) || !HasControls(panel)) {
                        continue;
                    }
                    writer.BeginObject();
                    writer.Member("id", StringView(panel.GetPanelId()));
                    writer.Member("open", panel.IsPanelOpen());
                    writer.Member("title", StringView(panel.GetPanelTitle()));
                    writer.EndObject();
                    ++total;
                }
                writer.EndArray();
                IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
                if (const PanelShellModel* const model = host != nullptr ? host->GetPanelShellModel() : nullptr) {
                    WriteLayout(writer, *model);
                }
                // Every panel a person sees in the list of all panels, also one whose fields are refused to an agent: it holds no binding and no value
                writer.Key("places");
                writer.BeginArray();
                if (host != nullptr) {
                    for (const PanelListRow& row : host->GetPanelPlaces()) {
                        WritePlace(writer, row);
                    }
                }
                writer.EndArray();
                writer.Member("total", total);
                writer.EndObject();
            });
        }

        /// Everything the full answer says except the version, as the object's members. Sets @p truncated when a list was cut
        void WriteBody(JsonWriter& writer, PanelControlSurface& surface, const IPanelControl& panel, const Vector<PanelControlInfo>& infos, bool& truncated) {
            const PanelDataSources& sources = panel.GetPanelSources();
            writer.Key("controls");
            writer.BeginArray();
            for (const PanelControlInfo& info : infos) {
                if (!IsSettable(info)) {
                    continue;
                }
                const PanelValue value = surface.Read(info, sources);
                writer.BeginObject();
                writer.Member("bind", StringView(info.bindText));
                bool clipped = false;
                if (value.kind == PanelValueKind::Text) {
                    ShownText(value, kMaxPanelTextBytes, clipped);
                }
                if (clipped) {
                    writer.Member("clipped", true);
                }
                const String& command = !info.submitCommand.empty() ? info.submitCommand : info.commitCommand;
                if (!command.empty()) {
                    writer.Member("command", StringView(command));
                }
                writer.Member("enabled", surface.IsEnabled(info, sources));
                if (!info.tooltip.empty()) {
                    writer.Member("help", StringView(info.tooltip));
                }
                writer.Member("kind", PanelKindName(info.kind));
                writer.Member("label", StringView(info.label));
                if (info.kind == PanelControlKind::Number && info.min < info.max) {
                    writer.Member("max", info.max);
                    writer.Member("min", info.min);
                }
                writer.Member("shown", surface.IsShown(info, sources));
                writer.Key("value");
                WriteScalar(writer, value, kMaxPanelTextBytes);
                if (info.kind == PanelControlKind::Choice) {
                    Vector<String> choices;
                    const size_t total = surface.Choices(info, sources, kMaxPanelChoices, choices);
                    truncated = truncated || total > choices.size();
                    writer.Key("values");
                    writer.BeginArray();
                    for (const String& choice : choices) {
                        writer.Value(StringView(choice));
                    }
                    writer.EndArray();
                }
                writer.EndObject();
            }
            writer.EndArray();
            writer.Member("id", StringView(panel.GetPanelId()));
            writer.Member("open", panel.IsPanelOpen());

            const auto writeReadouts = [&](PanelControlKind kind, StringView key) {
                size_t count = 0;
                writer.Key(key);
                writer.BeginArray();
                for (const PanelControlInfo& info : infos) {
                    if (info.kind != kind) {
                        continue;
                    }
                    if (++count > kMaxPanelReadouts) {
                        truncated = true;
                        break;
                    }
                    const PanelValue value = surface.Read(info, sources);
                    writer.BeginObject();
                    writer.Member("bind", StringView(info.bindText));
                    writer.Key("value");
                    WriteScalar(writer, value, kMaxPanelTextBytes);
                    writer.EndObject();
                }
                writer.EndArray();
            };
            writeReadouts(PanelControlKind::Readout, "readouts");
            writeReadouts(PanelControlKind::State, "state");

            writer.Key("tables");
            writer.BeginArray();
            for (const PanelControlInfo& info : infos) {
                if (info.kind != PanelControlKind::Table) {
                    continue;
                }
                const PanelValue rows = surface.Read(info, sources, 0);
                writer.BeginObject();
                writer.Member("bind", StringView(info.bindText));
                writer.Key("columns");
                writer.BeginArray();
                for (const PanelColumnRef& column : info.columns) {
                    writer.Value(StringView(column.id));
                }
                writer.EndArray();
                writer.Key("count");
                if (rows.kind == PanelValueKind::Rows) {
                    writer.Value(static_cast<uint64_t>(rows.count));
                } else {
                    writer.Null();
                }
                writer.EndObject();
            }
            writer.EndArray();
            writer.Member("title", StringView(panel.GetPanelTitle()));
            if (truncated) {
                writer.Member("truncated", true);
            }
        }

        /// The full answer without its version, as the JSON text of one object
        String PanelBodyText(PanelControlState& state, const IPanelControl& panel) {
            const Vector<PanelControlInfo> infos = CollectAgentControls(panel);
            String text;
            JsonWriter writer(text);
            bool truncated = false;
            writer.BeginObject();
            WriteBody(writer, state.surface, panel, infos, truncated);
            writer.EndObject();
            return text;
        }

        /// The hash of the full answer without its version: it moves with any value, flag or choice a caller could see change
        String VersionOfPanel(PanelControlState& state, const IPanelControl& panel) {
            return VersionOf(PanelBodyText(state, panel));
        }

        /// The body is read once: its text is hashed and then sent with the version as its last member, so the two never differ
        void WriteFull(JsonWriter& writer, PanelControlState& state, const IPanelControl& panel) {
            const String body = PanelBodyText(state, panel);
            const StringView members = StringView(body).substr(0, body.size() - 1);
            writer.Raw(Format("{},\"version\":\"{}\"}}", members, VersionOf(body)));
        }

        void AnswerChanged(ControlCall& call, StringView id, StringView version) {
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("changed", false);
                writer.Member("id", id);
                writer.Member("version", version);
                writer.EndObject();
            });
        }

        /// Defers one frame at a time while @p since is still the version: the bounded wait. A panel that vanishes meanwhile ends it
        void Wait(ControlCall& call, StatePtr state, String id, String since, uint32_t waited) {
            call.DeferFrames(1, [state, id, since, waited](ControlCall& done) {
                const IPanelControl* const panel = PanelControlRegistry::GetInstance().Find(id);
                if (panel == nullptr) {
                    FailUnknownPanel(done, id);
                    return;
                }
                if (FindPanelRefusal(*panel)) {
                    done.Fail(PanelRootControlErrors::kPanelDenied, "the panel is no longer offered");
                    return;
                }
                const String version = VersionOfPanel(*state, *panel);
                if (version != since) {
                    done.Reply([&](JsonWriter& writer) { WriteFull(writer, *state, *panel); });
                } else if (waited + 1 >= kMaxPanelWaitFrames) {
                    AnswerChanged(done, id, version);
                } else {
                    Wait(done, state, id, since, waited + 1);
                }
            });
        }

        void AnswerBinding(ControlCall& call, PanelControlState& state, const IPanelControl& panel, StringView bind) {
            if (const Optional<StringView> reason = FindBindingRefusal(panel.GetPanelId(), bind)) {
                call.Fail(PanelRootControlErrors::kPanelDenied, *reason);
                return;
            }
            const Vector<PanelControlInfo> infos = CollectAgentControls(panel);
            const PanelControlInfo* const info = FindInfo(infos, bind, false);
            if (info == nullptr) {
                call.Fail(PanelRootControlErrors::kUnknownBinding, Format("the panel '{}' names no binding '{}': editor_panels with its 'id' lists them", panel.GetPanelId(), ShownClientText(bind)));
                return;
            }
            const PanelValue value = state.surface.Read(*info, panel.GetPanelSources(), PanelControlSurface::kDefaultMaxRows);
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("bind", StringView(info->bindText));
                if (value.kind == PanelValueKind::Rows) {
                    writer.Key("columns");
                    writer.BeginArray();
                    for (const PanelColumnRef& column : info->columns) {
                        writer.Value(StringView(column.id));
                    }
                    writer.EndArray();
                    writer.Member("count", static_cast<uint64_t>(value.count));
                    writer.Key("rows");
                    writer.BeginArray();
                    for (const Vector<String>& row : value.rows) {
                        writer.BeginArray();
                        for (const String& cell : row) {
                            writer.Value(StringView(ClipAtCharacter(cell, kMaxPanelTextBytes)));
                        }
                        writer.EndArray();
                    }
                    writer.EndArray();
                    if (value.count > value.rows.size()) {
                        writer.Member("truncated", true);
                    }
                } else {
                    bool clipped = false;
                    if (value.kind == PanelValueKind::Text) {
                        ShownText(value, kMaxPanelBindingBytes, clipped);
                    }
                    if (clipped) {
                        writer.Member("clipped", true);
                    }
                    writer.Key("value");
                    WriteScalar(writer, value, kMaxPanelBindingBytes);
                }
                writer.EndObject();
            });
        }

        void HandleRead(ControlCall& call, const StatePtr& state) {
            const Optional<JsonView> idMember = FindParam(call.Params(), "id");
            const Optional<JsonView> bindMember = FindParam(call.Params(), "bind");
            const Optional<JsonView> sinceMember = FindParam(call.Params(), "since");
            const Optional<String> id = GetParamString(call.Params(), "id");
            const Optional<String> bind = GetParamString(call.Params(), "bind");
            const Optional<String> since = GetParamString(call.Params(), "since");
            if ((idMember && !id) || (bindMember && !bind) || (sinceMember && !since)) {
                call.Fail(ControlErrors::kInvalidParams, "'id', 'bind' and 'since' have to be strings");
                return;
            }
            if (!id) {
                if (bind || since) {
                    call.Fail(ControlErrors::kInvalidParams, "'bind' and 'since' need the 'id' of a panel");
                    return;
                }
                AnswerList(call);
                return;
            }
            if (bind && since) {
                call.Fail(ControlErrors::kInvalidParams, "'bind' reads one binding and 'since' waits for the panel: use one of them");
                return;
            }
            const IPanelControl* const panel = ResolvePanel(call, *id);
            if (panel == nullptr) {
                return;
            }
            if (bind) {
                AnswerBinding(call, *state, *panel, *bind);
                return;
            }
            if (since && VersionOfPanel(*state, *panel) == *since) {
                Wait(call, state, *id, *since, 0);
                return;
            }
            call.Reply([&](JsonWriter& writer) { WriteFull(writer, *state, *panel); });
        }

        /// The value of a call as the control takes it: the JSON type is what the control holds, checked by the surface
        Optional<PanelValue> ReadValueParam(JsonView params) {
            const Optional<JsonView> member = FindParam(params, "value");
            if (!member) {
                return std::nullopt;
            }
            if (member->IsString()) {
                String text;
                member->ReadText(text);
                return PanelValue::OfText(text);
            }
            if (const Optional<bool> flag = member->AsBool()) {
                return PanelValue::OfBool(*flag);
            }
            if (const Optional<double> number = member->AsDouble()) {
                return PanelValue::OfNumber(*number);
            }
            return std::nullopt;
        }

        const char* ValueTypeName(PanelControlKind kind) {
            switch (kind) {
                case PanelControlKind::Bool:
                    return "a boolean";
                case PanelControlKind::Number:
                    return "a number";
                default:
                    return "a string";
            }
        }

        String BadValueMessage(PanelControlSurface& surface, const PanelControlInfo& info, const PanelDataSources& sources, PanelWriteStatus status) {
            if (status == PanelWriteStatus::WrongType) {
                return Format("'{}' holds {}: 'value' has to be {}", info.bindText, PanelKindName(info.kind), ValueTypeName(info.kind));
            }
            if (info.kind == PanelControlKind::Choice) {
                Vector<String> choices;
                const size_t total = surface.Choices(info, sources, kMaxPanelChoices, choices);
                String list;
                for (size_t i = 0; i < choices.size(); ++i) {
                    AppendFormat(list, "{}{}", i == 0 ? "" : ", ", choices[i]);
                }
                return Format("'{}' takes one of: {}{}", info.bindText, list, total > choices.size() ? ", ..." : "");
            }
            if (info.kind == PanelControlKind::Number) {
                return Format("'{}' takes a finite number", info.bindText);
            }
            return Format("'{}' takes a text of at most {} bytes with no control character (a line break only in a multiline field)", info.bindText, kPanelInputMaxBytes);
        }

        void AnswerSet(ControlCall& done, PanelControlState& state, StringView id, StringView bind) {
            const IPanelControl* const panel = PanelControlRegistry::GetInstance().Find(id);
            if (panel == nullptr) {
                FailUnknownPanel(done, id);
                return;
            }
            const Vector<PanelControlInfo> infos = CollectAgentControls(*panel);
            const PanelControlInfo* const info = FindInfo(infos, bind, true);
            const PanelValue value = info != nullptr ? state.surface.Read(*info, panel->GetPanelSources()) : PanelValue();
            done.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("bind", bind);
                writer.Member("id", id);
                writer.Key("value");
                WriteScalar(writer, value, kMaxPanelBindingBytes);
                writer.Member("version", StringView(VersionOfPanel(state, *panel)));
                writer.EndObject();
            });
        }

        void HandleSet(ControlCall& call, const StatePtr& state) {
            const std::expected<String, ControlError> id = RequireParamString(call.Params(), "id");
            if (!id) {
                call.Fail(id.error());
                return;
            }
            const std::expected<String, ControlError> bind = RequireParamString(call.Params(), "bind");
            if (!bind) {
                call.Fail(bind.error());
                return;
            }
            const Optional<PanelValue> value = ReadValueParam(call.Params());
            if (!value) {
                call.Fail(ControlErrors::kInvalidParams, "'value' is required and has to be a string, a boolean or a number");
                return;
            }
            IPanelControl* const panel = ResolvePanel(call, *id);
            if (panel == nullptr) {
                return;
            }
            if (const Optional<StringView> reason = FindBindingRefusal(panel->GetPanelId(), *bind)) {
                call.Fail(PanelRootControlErrors::kPanelDenied, *reason);
                return;
            }
            if (!panel->IsPanelOpen()) {
                const String& opener = panel->GetOpenCommand();
                call.Fail(PanelRootControlErrors::kPanelClosed,
                          opener.empty() ? Format("the panel '{}' is not open", panel->GetPanelTitle())
                                         : Format("the panel '{}' is not open: run '{}' with editor_command to open it, then set the field again", panel->GetPanelTitle(), opener));
                return;
            }
            const Vector<PanelControlInfo> infos = CollectAgentControls(*panel);
            const PanelControlInfo* const info = FindInfo(infos, *bind, true);
            if (info == nullptr) {
                if (FindInfo(infos, *bind, false) != nullptr) {
                    call.Fail(PanelRootControlErrors::kNotEditable, Format("'{}' is shown by the panel and no field of it sets it: read it with editor_panels", ShownClientText(*bind)));
                } else {
                    call.Fail(PanelRootControlErrors::kUnknownBinding,
                              Format("the panel '{}' names no field '{}': editor_panels with its 'id' lists them", panel->GetPanelId(), ShownClientText(*bind)));
                }
                return;
            }
            const PanelDataSources& sources = panel->GetPanelSources();
            StringView blockedBy;
            if (!state->surface.IsShown(*info, sources, &blockedBy)) {
                call.Fail(PanelRootControlErrors::kControlHidden, Format("'{}' is not shown now: the panel shows it only while '{}' holds", info->bindText, blockedBy));
                return;
            }
            if (!state->surface.IsEnabled(*info, sources, &blockedBy)) {
                call.Fail(PanelRootControlErrors::kControlDisabled, Format("'{}' is disabled now: the panel enables it only while '{}' holds", info->bindText, blockedBy));
                return;
            }
            const PanelWriteResult result = state->surface.Write(*info, sources, *value);
            switch (result.status) {
                case PanelWriteStatus::Ok:
                    break;
                case PanelWriteStatus::NotWritable:
                    call.Fail(PanelRootControlErrors::kNotEditable, Format("'{}' is not a field to set", info->bindText));
                    return;
                case PanelWriteStatus::NotShown:
                    call.Fail(PanelRootControlErrors::kControlHidden, Format("'{}' is not shown now", info->bindText));
                    return;
                case PanelWriteStatus::NotEnabled:
                    call.Fail(PanelRootControlErrors::kControlDisabled, Format("'{}' is disabled now", info->bindText));
                    return;
                case PanelWriteStatus::Unreadable:
                    call.Fail(PanelRootControlErrors::kUnknownBinding, Format("the panel's model holds no field for '{}' now", info->bindText));
                    return;
                case PanelWriteStatus::WrongType:
                case PanelWriteStatus::BadValue:
                    call.Fail(PanelRootControlErrors::kBadValue, BadValueMessage(state->surface, *info, sources, result.status));
                    return;
            }
            panel->OnOutsideWrite(info->bindText);
            // The model derives its state in its own Update: the answer waits for the frame and reads the value back
            call.DeferFrames(1, [state, panelId = *id, bindText = *bind](ControlCall& done) { AnswerSet(done, *state, panelId, bindText); });
        }

    }  // namespace

    Vector<PanelControlInfo> CollectAgentControls(const IPanelControl& panel) {
        const PanelAsset* const asset = panel.GetPanelAsset();
        if (asset == nullptr || FindPanelRefusal(panel)) {
            return {};
        }
        Vector<PanelControlInfo> infos = CollectPanelControls(*asset);
        eastl::erase_if(infos, [&](const PanelControlInfo& info) { return FindBindingRefusal(panel.GetPanelId(), info.bindText).has_value(); });
        // One entry per binding: the best-ranked, first in tree order
        HashMap<String, size_t> best;
        for (size_t index = 0; index < infos.size(); ++index) {
            const auto found = best.find(infos[index].bindText);
            if (found == best.end()) {
                best.emplace(infos[index].bindText, index);
            } else if (Rank(infos[index]) < Rank(infos[found->second])) {
                found->second = index;
            }
        }
        Vector<PanelControlInfo> unique;
        for (size_t index = 0; index < infos.size(); ++index) {
            if (best.find(infos[index].bindText)->second == index) {
                unique.push_back(std::move(infos[index]));
            }
        }
        return unique;
    }

    void WriteBindValues(JsonWriter& writer, const IPanelControl& panel, Span<const StringView> binds) {
        PanelControlSurface surface;
        const Vector<PanelControlInfo> infos = CollectAgentControls(panel);
        writer.BeginArray();
        for (const StringView bind : binds) {
            const PanelControlInfo* const info = FindInfo(infos, bind, false);
            if (info == nullptr) {
                continue;
            }
            writer.BeginObject();
            writer.Member("bind", StringView(info->bindText));
            writer.Key("value");
            WriteScalar(writer, surface.Read(*info, panel.GetPanelSources()), kMaxPanelTextBytes);
            writer.EndObject();
        }
        writer.EndArray();
    }

    bool IsSettable(const PanelControlInfo& info) {
        return info.kind != PanelControlKind::Readout && info.kind != PanelControlKind::Table && info.kind != PanelControlKind::State;
    }

    StringView PanelKindName(PanelControlKind kind) {
        switch (kind) {
            case PanelControlKind::Text:
                return "text";
            case PanelControlKind::Bool:
                return "bool";
            case PanelControlKind::Number:
                return "number";
            case PanelControlKind::Choice:
                return "choice";
            case PanelControlKind::Table:
                return "table";
            case PanelControlKind::Readout:
                return "readout";
            case PanelControlKind::State:
                return "state";
        }
        return {};
    }

    StringView ClipAtCharacter(StringView text, size_t maxBytes) {
        if (text.size() <= maxBytes) {
            return text;
        }
        size_t end = maxBytes;
        while (end > 0 && (static_cast<uint8_t>(text[end]) & kUtf8ContinuationMask) == kUtf8ContinuationBits) {
            --end;
        }
        return text.substr(0, end);
    }

    void RegisterPanelRootControl(ControlService& service) {
        const StatePtr state = New<PanelControlState>();
        service.RegisterHandler(kReadMethod, [state](ControlCall& call) { HandleRead(call, state); });
        service.RegisterHandler(kSetMethod, [state](ControlCall& call) { HandleSet(call, state); });
        service.DescribeMethod(kReadMethod, {"The panels of the editor and the fields their assets name, which a person sees and edits in the panel's window. No argument: the panels you may use, and "
                                             "`places`: every panel of the editor with "
                                             "whether it is open, pinned and in front, where it stands (Left, Bottom, Right, Window) and the command that opens it; and `layout`: the workspace shown, "
                                             "the chat column, the sizes as shares of the dock and the ids of the tabs in their order. 'id': one "
                                             "panel's controls (bind, kind, value, enabled, shown, help, choices), its read-outs and a version. 'id' and 'bind': one binding, a table's rows too. "
                                             "'id' and 'since': waits a few frames until the version moves",
                                             {{"id", "string", false, "A panel's id, from the list"},
                                              {"bind", "string", false, "A binding of the panel, such as strings.keyInput (needs 'id')"},
                                              {"since", "string", false, "The version a call answered, to wait for a change (needs 'id')"}},
                                             /*quiet=*/true});
        service.DescribeMethod(kSetMethod, {"Sets one field of an open panel as typing in it does, and answers after the frame it took effect in, with the value read back. Buttons are run with "
                                            "editor_command. A panel or a field the person alone may use is refused with the reason",
                                            {{"id", "string", true, "A panel's id, from editor_panels"},
                                             {"bind", "string", true, "The field's binding, from editor_panels with the panel's id"},
                                             {"value", "string", true, "A string for a text or a choice, a boolean for a check box, a number for a number"}}});
    }

    void UnregisterPanelRootControl(ControlService& service) {
        service.UnregisterHandler(kReadMethod);
        service.UnregisterHandler(kSetMethod);
    }

}  // namespace BECore
