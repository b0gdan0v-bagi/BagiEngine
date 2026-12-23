#include "AppEditorCommands.h"

#include <Apps/AppEditorTools.h>
#include <Widgets/AppDocuments/AppDocuments.h>

namespace BECore {

    namespace {

        String PanelViewCommand(StringView prefix, StringView panelId) {
            return Format("{}.view.{}", prefix, panelId);
        }

    }  // namespace

    PoolString MakeAppWorkspaceCommandId(PoolString name) {
        const String id = Format("{}{}", kAppWorkspaceCommandPrefix, name.ToStringView());
        return PoolString::Intern(StringView(id.data(), id.size()));
    }

    IntrusivePtr<AppToolPanelEntry> FindPanelOfViewCommand(const AppEditorTools& tools, StringView id) {
        const String& prefix = tools.GetPrefix();
        for (const IntrusivePtr<AppToolPanelEntry>& entry : tools.GetPanels()) {
            const String view = PanelViewCommand(StringView(prefix.data(), prefix.size()), StringView(entry->panel.id.data(), entry->panel.id.size()));
            if (StringView(view.data(), view.size()) == id) {
                return entry;
            }
        }
        return {};
    }

    void AppEditorCommands::SetWorkspaces(Span<const WorkspaceId> workspaces) {
        _workspaces.clear();
        for (const WorkspaceId& workspace : workspaces) {
            _workspaces.push_back(workspace.name);
        }
        _workspacesChanged = true;
    }

    void AppEditorCommands::Sync(const AppEditorTools* tools) {
        const uint64_t toolsVersion = tools != nullptr ? tools->GetVersion() : 0;
        const AppDocuments* documents = AppDocuments::IsInstanceCreated() ? &AppDocuments::GetInstance() : nullptr;
        const uint64_t documentsVersion = documents != nullptr ? documents->GetCommandsVersion() : 0;
        if (documentsVersion == 0) {
            documents = nullptr;
        }
        if (!_workspacesChanged && tools == _tools && toolsVersion == _toolsVersion && documents == _documents && documentsVersion == _documentsVersion) {
            return;
        }
        _tools = tools;
        _toolsVersion = toolsVersion;
        _documents = documents;
        _documentsVersion = documentsVersion;
        _workspacesChanged = false;
        ++_version;
        _titles.clear();
        _rows.clear();

        Vector<PoolString> ids;
        for (const PoolString name : _workspaces) {
            ids.push_back(MakeAppWorkspaceCommandId(name));
            _titles.push_back(Format("Workspace: {}", name.ToStringView()));
        }
        if (documents != nullptr) {
            for (const UniquePtr<AppDocumentCommandEntry>& command : documents->GetCommands()) {
                ids.push_back(command->id);
                _titles.push_back(command->title);
            }
        }
        const auto add = [this, &ids, documents](const String& id, String title) {
            const StringView text(id.data(), id.size());
            if (FindEditorCommand(text) != nullptr || (documents != nullptr && documents->FindCommand(text) != nullptr)) {
                LOG_WARNING("[AppEditorCommands] '{}' is a command of the editor or of a document, so the palette does not list the app's", id);
                return;
            }
            ids.push_back(PoolString::Intern(text));
            _titles.push_back(std::move(title));
        };
        if (tools != nullptr) {
            const StringView app = tools->GetAppName().ToStringView();
            for (const IntrusivePtr<AppToolCommandEntry>& entry : tools->GetCommands()) {
                add(entry->method, Format("{}: {}", app, entry->command.title));
            }
            const StringView prefix(tools->GetPrefix().data(), tools->GetPrefix().size());
            for (const IntrusivePtr<AppToolPanelEntry>& entry : tools->GetPanels()) {
                add(PanelViewCommand(prefix, StringView(entry->panel.id.data(), entry->panel.id.size())), Format("{}: Panel {}", app, entry->panel.title));
            }
        }
        if (ids.empty()) {
            return;
        }

        const Span<const EditorCommand> table = GetEditorCommands();
        _rows.reserve(table.size() + ids.size());
        _rows.insert(_rows.end(), table.begin(), table.end());
        // Only now: a row views its title, and a growing _titles would move the text
        for (size_t i = 0; i < ids.size(); ++i) {
            const EditorCommandCategory category = i < _workspaces.size() ? EditorCommandCategory::View : EditorCommandCategory::App;
            _rows.push_back(EditorCommand{ids[i], category, StringView(_titles[i].data(), _titles[i].size()), std::nullopt, false, false});
        }
    }

    Span<const EditorCommand> AppEditorCommands::GetCommands() const {
        if (_rows.empty()) {
            return GetEditorCommands();
        }
        return Span<const EditorCommand>(_rows.data(), _rows.size());
    }

}  // namespace BECore
