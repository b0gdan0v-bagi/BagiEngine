#include "EditorCommandAccess.h"

#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    namespace {

        constexpr StringView kTerminalReason = "The terminal and the chat windows run any program of the person's machine.";
        constexpr StringView kSelfUpdateReason = "It replaces the program and signs in to the person's account.";

        constexpr StringView kGpuSignInReason = "Signing in to the person's GPU machine is theirs: the token comes from their clipboard.";

        constexpr AgentDenial kDenials[] = {
            {"mcpConnect.stop", "Stopping the server drops every issued token, and revoking tokens is the person's."},
            {"mcpConnect.copySetup", "It issues a token of a client, which only the person hands out."},
            {"mcpConnect.revoke", "Revoking a client's token is the person's."},
            {"terminal.", kTerminalReason},
            {"todo.signIn", "Signing in to the person's account is theirs."},
            {"todo.entries.startAgent", "It starts a chat in the terminal, which runs any program of the person's machine."},
            {"help.updateApp", kSelfUpdateReason},
            {"help.cancelUpdate", kSelfUpdateReason},
            {"artgen.pasteToken", kGpuSignInReason},
            {"artgen.signOut", kGpuSignInReason},
            {"project.lists.folder", "The system folder dialog is answered by a person: run project.open with the folder."},
            {"project.lists.openLocal", "It starts a second program, which an agent cannot reach: run project.open with the folder."},
            {"project.lists.openBuild", "It opens a second program, which an agent cannot reach: run project.fetch, then project.open."},
        };

        constexpr StringView kOtherProjectClosing = "The editor restarts on the other project, and its chats and a running export end.";

        constexpr EditorEndingRow kEndingRows[] = {
            {"file.quit", {}, EditorEnding::Quit, "The editor quits, and its servers, its chats and a running export end with it."},
            {"file.restart", {}, EditorEnding::Restart, "The editor restarts, and its chats and a running export end."},
            {"mode.toggle", {}, EditorEnding::Play, "The editor's panels and their commands are gone: the program is in the Play run mode."},
            {"project.open", {}, EditorEnding::Restart, kOtherProjectClosing, "NewAppPanel"},
            {"project.new.create", ProjectCreateArgs::kHere, EditorEnding::Restart, kOtherProjectClosing},
        };

        constexpr StringView kProfilerTraceValues[] = {"record", "restart", "stop", "write", "writeFrames"};
        constexpr StringView kArtGenServiceValues[] = {"start", "disconnect"};
        constexpr StringView kArtGenSetupValues[] = {"plan", "install", "start", "stop", "cancel", "dismiss"};
        constexpr StringView kArtGenPresetValues[] = {"new", "duplicate", "save", "saveAs", "revert", "resetSize", "acceptDefaults", "takeSlot", "removeReference"};
        constexpr StringView kArtGenReferenceValues[] = {"useFile", "clear", "useSprite", "useShape"};
        constexpr StringView kArtGenRunValues[] = {"generate", "cancel"};
        constexpr StringView kArtGenAcceptValues[] = {"image", "sound", "model"};
        constexpr StringView kProjectCreateValues[] = {ProjectCreateArgs::kHere, ProjectCreateArgs::kOnly};

        constexpr EditorCommandArgument Text(StringView meaning) {
            return {EditorArgumentKind::Text, true, meaning, {}};
        }

        /// An argument the row can do without
        constexpr EditorCommandArgument OptionalText(StringView meaning) {
            return {EditorArgumentKind::Text, false, meaning, {}};
        }

        constexpr EditorCommandArgument Number(StringView meaning) {
            return {EditorArgumentKind::Number, true, meaning, {}};
        }

        constexpr EditorCommandArgument Integer(StringView meaning) {
            return {EditorArgumentKind::Integer, true, meaning, {}};
        }

        constexpr EditorCommandArgument Literal(StringView meaning, Span<const StringView> values) {
            return {EditorArgumentKind::Literal, true, meaning, values};
        }

        const EditorArgumentRow kArguments[] = {
            {"play.timeScale", Number("game seconds per real second")},
            {"play.saveState", OptionalText("the path of the file to write, ending in .state.xml; without one quicksave.state.xml in the editor's user folder")},
            {"play.loadState", OptionalText("the path of the file to load, ending in .state.xml; without one quicksave.state.xml in the editor's user folder")},
            {"export.openFolder", OptionalText("the package to show, `Desktop` (the Mac app), `Web` or `Android`; without one the first made")},
            {"export.run", OptionalText("the package to start, `Desktop` (the Mac app), `Web` or `Android`; without one the first that can")},
            {"export.upload", OptionalText("the package to send to the artifacts, `Desktop` (the Mac app), `Web` or `Android`; without one every package made")},
            {"export.runOnDevice", OptionalText("the serial of a device (`serial` of its row in `export.devices`); without one the only ready one")},
            {"profiler.trace", Literal("what the Chrome trace does", kProfilerTraceValues)},
            {"artgen.service", Literal("what the button of the service line does", kArtGenServiceValues)},
            {"artgen.setup", Literal("what the button of the setup section does", kArtGenSetupValues)},
            {"artgen.preset", Literal("what the button of the preset form does", kArtGenPresetValues)},
            {"artgen.reference", Literal("what the button of a reference slot does", kArtGenReferenceValues)},
            {"artgen.run", Literal("what the Generate button does", kArtGenRunValues)},
            {"artgen.accept", Literal("which kind of variant is accepted", kArtGenAcceptValues)},
            {"artInbox.select", Text("the id of an order of the Art Inbox (`id` of its row)")},
            {"artInbox.get", Text("the id of a remote order of the Art Inbox (`id` of its row)")},
            {"artSources.use", Text("the id of a source of the Art Sources panel (`id` of its row): `comfyui` or `gpu`")},
            {"project.open", Text("the full path of the folder of a project, which takes the place of this editor's")},
            {"project.new.chooseFolder", Text("the full path of a folder: an empty one takes the project, any other gets a folder of its own in it")},
            {"project.fetch", Text("the name of a sent project (`project` of its row in `projects.builds`), which is downloaded and not opened")},
            {"project.new.create", Literal("`here` opens the new project in place of this editor, `only` makes it and opens nothing", kProjectCreateValues)},
            {"phone.open", Text("the id of a panel (`panel.id` of its row)")},
            {"view.movePanelLeft", Text("the id of a panel (`id` of its row in `places` of editor_panels)")},
            {"view.movePanelBottom", Text("the id of a panel (`id` of its row in `places` of editor_panels)")},
            {"view.movePanelWindow", Text("the id of a panel (`id` of its row in `places` of editor_panels)")},
            {"view.movePanelRight", Text("the id of a panel (`id` of its row in `places` of editor_panels)")},
            {"view.pinPanel", Text("the id of a panel (`id` of its row in `places` of editor_panels)")},
            {"view.unpinPanel", Text("the id of a panel (`id` of its row in `places` of editor_panels)")},
            {"document.new", Text("the kind of the new document; its name is the `documents.newName` field of the panel")},
            {"document.open", Text("`kind/name` of a document of the app")},
            {"fileChanges.apply", Text("the virtual path of a pending row")},
            {"activity.selectNode", Integer("the runtime id of the node of a row, a whole number")},
            {"history.jump", Integer("the position in the undo history to go to, a whole number")},
            {"history.restore", Integer("the index of a restore point (`point` of its row), a whole number")},
            {"history.restoreFile", Text("the path of a file of the open restore question")},
            {"scenario.run", Text("the name of a scenario (`name` of its row on the Scenarios panel, `scenario_list` gives them)")},
            {"scenario.record", OptionalText("the name of the new scenario; without one the panel's name field")},
            {"particles.applyPreset", Text("the name of a preset of the emitter")},
            {"fieldHelp.select", Text("the name of a field of the chosen class")},
            {"stringTable.select", Text("a string key")},
            {"sheet.select", Text("the name of a sheet (`name` of its row on the Sheet panel)")},
            {"sheet.fill", Text("the path of a report template (`path` of its row on the Sheet panel)")},
            {"themeEditor.setColor", Text("a token and a colour, as in `panel #223344`")},
            {"sceneDialogs.addComponent", Text("the class name of the component")},
            {"spriteLibrary.select", Text("the name of a sprite of the library")},
            {"sceneEditor.addNodeFile", Text("the ref of a node file (`doc_list` kind nodeFile)")},
            {"sceneEditor.selectNode", Text("the path of a node of the active scene, as `scene_tree` lists it")},
            {"sceneEditor.newNodeFile", OptionalText("the ref of the new file, `nodes/Hud`; without one the dialog opens for the selected node")},
            {"scene.open", Text("the name of a loaded scene (`doc_list` kind scene)")},
            {"scene.new", OptionalText("the name of the new scene; without one the scene list's name field")},
            {"scene.delete", Text("the name of a loaded scene that is not the start one (`doc_list` kind scene)")},
            {"layouts.load", Text("the name of a saved layout")},
            {"layouts.delete", Text("the name of a saved layout")},
            {"appPanel.perform", Integer("the index of a row of the app's actions, a whole number")},
            {"appPanel.call", Integer("the index of a row of the app's methods, a whole number")},
            {"configEditor.select", Text("the name of a loaded config")},
            {"preferences.rebind", Text("a command id and its new shortcut, as in `scene.save Ctrl+Alt+S`")},
            {"preferences.clear", Text("the id of a command of the table, whose shortcut is removed")},
            {"preferences.reset", Text("the id of a command of the table, whose default shortcut comes back")},
            {"assetBrowser.reveal", Text("the virtual path of a content file or folder, as `asset_list` gives it")},
            {"assetBrowser.filter", Literal("which kind of file the Files panel lists", EnumUtils<AssetTypeFilter>::Names())},
            {"todo.entries.select", Text("the id of an entry of the Todo panel's list (`id` of its row)")},
            {"todo.sendNow", Text("the id of an entry waiting to be sent (`id` of its row in the Todo panel)")},
            {"todo.edit", Text("the id of a refused entry, which goes back into the form (`id` of its row in the Todo panel)")},
            {"todo.discard", Text("the id of a waiting entry, which is thrown away for good (`id` of its row in the Todo panel)")},
            {"console.showClient", Text("the name of a control client, whose calls the Console then shows")},
            {"mcpConnect.showCalls", Text("the name of a client of the MCP panel (`name` of its row)")},
            {"shaders.open", Text("the file and line of a problem (`location` of its row on the Shader Problems panel)")},
        };

        constexpr StringView kExportStartWatch[] = {"export.status", "export.countsText", "export.canCancel", "export.hasResult"};
        constexpr StringView kExportUploadWatch[] = {"export.status", "export.staleUpload", "export.canCancel", "export.pageUrl"};
        constexpr StringView kExportDeviceListWatch[] = {"export.deviceNote", "export.hasDevices"};
        constexpr StringView kExportDeviceRunWatch[] = {"export.status", "export.deviceSummary", "export.canCancel"};
        constexpr StringView kExportCheckWatch[] = {"export.checked", "export.checkSummary"};
        constexpr StringView kArtGenRunWatch[] = {"art.run.state", "art.run.progress", "art.run.doneText", "art.run.failedText", "art.run.requestError"};
        constexpr StringView kArtGenSetupWatch[] = {"art.setup.busy", "art.setup.current", "art.setup.progress", "art.setup.failed", "art.setup.error"};

        constexpr StringView kProjectFetchWatch[] = {"projects.status", "projects.progress", "projects.ready"};

        constexpr StringView kProjectSendWatch[] = {"send.status", "send.progress", "send.sent"};

        constexpr StringView kScenarioWatch[] = {"scenarios.status", "scenarios.error", "scenarios.report"};

        constexpr EditorLongRow kLongRows[] = {
            {"export.start", {}, kExportStartWatch, "export"},
            {"export.check", {}, kExportCheckWatch, {}},
            {"export.upload", {}, kExportUploadWatch, "export"},
            {"export.uploadAnyway", {}, kExportUploadWatch, "export"},
            {"export.listDevices", {}, kExportDeviceListWatch, {}},
            {"export.runOnDevice", {}, kExportDeviceRunWatch, "export"},
            {"artgen.run", "generate", kArtGenRunWatch, "artgen.run"},
            {"artgen.setup", "install", kArtGenSetupWatch, "artgen.setup"},
            {"artgen.setup", "start", kArtGenSetupWatch, "artgen.setup"},
            {"project.fetch", {}, kProjectFetchWatch, {}},
            {"project.send.start", {}, kProjectSendWatch, {}},
            {"scenario.run", {}, kScenarioWatch, "scenario"},
            {"scenario.runAll", {}, kScenarioWatch, "scenario"},
            {"scenario.record", {}, kScenarioWatch, {}},
            {"scenario.stopRecording", {}, kScenarioWatch, {}},
        };

        bool Matches(StringView entry, StringView id) {
            return entry.ends_with('.') ? id.starts_with(entry) : id == entry;
        }

    }  // namespace

    StringView GetCommandGroup(StringView id) {
        return id.substr(0, id.find('.'));
    }

    const EditorEndingRow* FindEndingRow(StringView id, StringView argument) {
        for (const EditorEndingRow& row : kEndingRows) {
            if (row.id == id && (row.argument.empty() || row.argument == argument)) {
                return &row;
            }
        }
        return nullptr;
    }

    Optional<StringView> FindAgentRefusal(StringView id) {
        for (const AgentDenial& denial : kDenials) {
            if (Matches(denial.entry, id)) {
                return denial.reason;
            }
        }
        return std::nullopt;
    }

    const EditorCommandArgument* FindCommandArgument(StringView id) {
        for (const EditorArgumentRow& row : kArguments) {
            if (row.id == id) {
                return &row.argument;
            }
        }
        const AppDocumentCommandEntry* const command = AppDocuments::FindExistingCommand(id);
        return command != nullptr && !command->meaning.empty() ? &command->argument : nullptr;
    }

    const EditorLongRow* FindLongCommand(StringView id, StringView argument) {
        for (const EditorLongRow& row : kLongRows) {
            if (row.id == id && (row.argument.empty() || row.argument == argument)) {
                return &row;
            }
        }
        return nullptr;
    }

    Span<const EditorLongRow> GetLongCommands() {
        return kLongRows;
    }

    Span<const AgentDenial> GetAgentDenials() {
        return kDenials;
    }

    Span<const EditorArgumentRow> GetCommandArguments() {
        return kArguments;
    }

}  // namespace BECore
