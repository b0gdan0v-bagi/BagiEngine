#include "Workspaces.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/EditorLayout/EditorUserFile.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/ImGuiLayoutText.h>

namespace BECore {

    namespace {

        constexpr int kFileVersion = 1;

        constexpr StringView kVersionKey = "version";
        constexpr StringView kActiveKey = "active";
        constexpr StringView kWorkspacesKey = "workspaces";
        constexpr StringView kLayoutKey = "layout";
        constexpr StringView kOpenKey = "open";

        template <typename T>
        void SetValue(JsonMemberMap& map, StringView key, T value) {
            map.SetWith(key, [&](JsonWriter& writer) { writer.Value(value); });
        }

        void WarnWrongType(StringView key, StringView expected) {
            LOG_WARNING("Editor settings: '{}' in {} is not {}; using the default", key, kWorkspacesFileName, expected);
        }

        void ReadOpenStates(JsonView object, WorkspacePanelStates& open) {
            String id;
            for (const JsonMember member : object.Members()) {
                member.key.ReadText(id);
                if (const Optional<bool> value = member.value.AsBool()) {
                    // Of two equal keys the first counts, as for every read of the tape
                    open.insert(MakePair(PoolString::Intern(StringView(id)), *value));
                } else {
                    WarnWrongType(StringView(id), "true or false");
                }
            }
        }

    }  // namespace

    Workspaces::Workspaces(Path userDirectory, WorkspaceCatalog catalog) : _directory(std::move(userDirectory)), _catalog(std::move(catalog)) {
        _records.resize(_catalog.GetIds().size());
    }

    void Workspaces::Load(WorkspaceId firstStart) {
        _records.clear();
        _records.resize(_catalog.GetIds().size());
        _extra.Clear();
        _extraWorkspaces.Clear();
        _active = _catalog.FindIndex(firstStart) ? firstStart : WorkspaceId(EditorWorkspace::Scene);
        _pending = false;
        _unreadable = false;
        if (_directory.Empty()) {
            return;
        }

        String fileText;
        JsonTape tape;
        if (!ReadEditorJsonFile(_directory / kWorkspacesFileName, fileText, tape, _unreadable)) {
            return;
        }
        const JsonView content(tape, 0);
        _extra.Assign(content, {kVersionKey, kActiveKey, kWorkspacesKey});

        String text;
        if (const Optional<JsonView> active = FindParam(content, kActiveKey)) {
            active->ReadText(text);
            if (const Optional<WorkspaceId> workspace = _catalog.Find(StringView(text)); active->IsString() && workspace) {
                _active = *workspace;
            } else {
                WarnWrongType(kActiveKey, "the name of a workspace");
            }
        }

        const Optional<JsonView> workspaces = FindParam(content, kWorkspacesKey);
        if (!workspaces) {
            return;
        }
        if (!workspaces->IsObject()) {
            WarnWrongType(kWorkspacesKey, "an object");
            return;
        }
        _extraWorkspaces.Assign(*workspaces, {});
        const Span<const WorkspaceId> ids = _catalog.GetIds();
        for (size_t i = 0; i < ids.size(); ++i) {
            const StringView name = ids[i].name.ToStringView();
            _extraWorkspaces.Erase(name);
            const Optional<JsonView> entry = FindParam(*workspaces, name);
            if (!entry) {
                continue;
            }
            if (!entry->IsObject()) {
                WarnWrongType(name, "an object");
                continue;
            }
            Record& record = _records[i];
            record.extra.Assign(*entry, {kLayoutKey, kOpenKey});
            WorkspaceState state;
            bool stored = false;
            if (const Optional<JsonView> layout = FindParam(*entry, kLayoutKey)) {
                if (layout->IsString()) {
                    layout->ReadText(state.layout);
                    stored = true;
                } else {
                    WarnWrongType(kLayoutKey, "a text");
                }
            }
            if (const Optional<JsonView> open = FindParam(*entry, kOpenKey)) {
                if (open->IsObject()) {
                    ReadOpenStates(*open, state.open);
                    stored = true;
                } else {
                    WarnWrongType(kOpenKey, "an object");
                }
            }
            if (stored) {
                record.state = std::move(state);
            }
        }
    }

    bool Workspaces::Save() {
        if (_directory.Empty()) {
            return false;
        }
        JsonMemberMap workspaces = _extraWorkspaces;
        const Span<const WorkspaceId> ids = _catalog.GetIds();
        for (size_t i = 0; i < ids.size(); ++i) {
            const Record& record = _records[i];
            if (!record.state && record.extra.Empty()) {
                continue;
            }
            JsonMemberMap entry = record.extra;
            if (record.state) {
                if (!record.state->layout.empty()) {
                    SetValue(entry, kLayoutKey, StringView(record.state->layout));
                }
                JsonMemberMap open;
                for (const auto& [panel, isOpen] : record.state->open) {
                    SetValue(open, panel.ToStringView(), isOpen);
                }
                entry.SetWith(kOpenKey, [&](JsonWriter& writer) { open.Write(writer); });
            }
            workspaces.SetWith(ids[i].name.ToStringView(), [&](JsonWriter& writer) { entry.Write(writer); });
        }
        JsonMemberMap content = _extra;
        SetValue(content, kVersionKey, kFileVersion);
        SetValue(content, kActiveKey, _active.name.ToStringView());
        content.SetWith(kWorkspacesKey, [&](JsonWriter& writer) { workspaces.Write(writer); });

        const std::expected<void, String> written = WriteEditorJsonFile(_directory / kWorkspacesFileName, content, _unreadable, &_copyDue);
        if (!written) {
            LOG_ERROR("Editor settings: {}", written.error());
            return false;
        }
        return true;
    }

    const WorkspaceState* Workspaces::FindStored(WorkspaceId workspace) const {
        const Optional<size_t> index = _catalog.FindIndex(workspace);
        if (!index) {
            return nullptr;
        }
        const Optional<WorkspaceState>& state = _records[*index].state;
        return state ? &*state : nullptr;
    }

    Optional<WorkspaceState> Workspaces::SwitchTo(WorkspaceId target, const WorkspaceState* shown) {
        if (target == _active || !_catalog.FindIndex(target)) {
            return std::nullopt;
        }
        if (!_pending && shown != nullptr) {
            // Merged: a panel that is not alive now keeps what was stored of it
            WorkspaceState& left = ActiveState();
            left.layout = shown->layout;
            for (const auto& [panel, open] : shown->open) {
                left.open[panel] = open;
            }
        }
        _active = target;
        _pending = true;
        return Answer(target);
    }

    WorkspaceState Workspaces::Reset() {
        ActiveRecord().state.reset();
        _pending = true;
        return _catalog.MakeReadyState(_active);
    }

    void Workspaces::LoadLayout(StringView text) {
        ActiveState().layout = String(text);
        _pending = true;
    }

    WorkspaceState Workspaces::Restore() {
        _pending = true;
        return Answer(_active);
    }

    void Workspaces::StoreLayout(StringView text) {
        if (!_pending) {
            ActiveState().layout = String(text);
        }
    }

    bool Workspaces::NoteOpen(PoolString panel, bool open) {
        if (_pending) {
            return false;
        }
        WorkspacePanelStates& states = ActiveState().open;
        const auto found = states.find(panel);
        if (found == states.end()) {
            states.insert(MakePair(panel, open));
            return false;
        }
        if (found->second == open) {
            return false;
        }
        found->second = open;
        return true;
    }

    Workspaces::Record& Workspaces::ActiveRecord() {
        return _records[_catalog.FindIndex(_active).value_or(0)];
    }

    WorkspaceState& Workspaces::ActiveState() {
        Optional<WorkspaceState>& state = ActiveRecord().state;
        if (!state) {
            state.emplace();
        }
        return *state;
    }

    void Workspaces::OpenUnlistedDocumentPanels(WorkspaceId workspace, WorkspaceState& state) const {
        if (_catalog.IsDeclared(workspace)) {
            return;
        }
        // An engine workspace lists no document panel, so one an app's workspace closed would stay closed there and be noted as this one's choice
        for (const PoolString panel : _catalog.GetNamedPanels()) {
            if (_catalog.IsDocumentPanel(panel)) {
                state.open.insert(MakePair(panel, true));
            }
        }
    }

    WorkspaceState Workspaces::Answer(WorkspaceId workspace) const {
        const WorkspaceState* const stored = FindStored(workspace);
        if (stored != nullptr && !stored->layout.empty()) {
            // ImGui drops the dock tree before it reads one, so such a text must never reach it
            if (!LooksLikeLayoutText(StringView(stored->layout))) {
                LOG_WARNING("Editor: the stored layout of the workspace {} has no dock tree; the ready one is used", workspace.name.ToStringView());
                return _catalog.MakeReadyState(workspace);
            }
            WorkspaceState shown{MigrateLegacyWindowNames(StringView(stored->layout)), stored->open};
            // A document's panel may not have existed while the workspace was on screen: what it did not note is as the ready state has it
            for (const auto& [panel, open] : _catalog.MakeReadyState(workspace).open) {
                if (_catalog.IsDocumentPanel(panel)) {
                    shown.open.insert(MakePair(panel, open));
                }
            }
            OpenUnlistedDocumentPanels(workspace, shown);
            return shown;
        }
        WorkspaceState state = _catalog.MakeReadyState(workspace);
        if (stored != nullptr) {
            for (const auto& [panel, open] : stored->open) {
                state.open[panel] = open;
            }
        }
        OpenUnlistedDocumentPanels(workspace, state);
        return state;
    }

}  // namespace BECore
