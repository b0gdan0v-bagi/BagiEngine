#include "EditorCommandAccess.h"

#include <Widgets/AppDocuments/AppDocuments.h>

namespace BECore {

    namespace {

        constexpr StringView kShortcutsReason = "Shortcuts are the person's to rebind.";
        constexpr StringView kTerminalReason = "The chat windows run programs of the person's machine.";
        constexpr StringView kSelfUpdateReason = "It replaces the program and signs in to the person's account.";

        constexpr AgentDenial kDenials[] = {
            {"file.quit", "An agent does not end the editor it works in."},
            {"mode.toggle", "An agent does not leave the editor for the Play mode: the MCP server does not run there."},
            {"editLayer.", "Exporting or discarding the edits of a browser page is the person's decision."},
            {"project.", "A native dialog is refused in a headless editor and Open Project replaces the running program; the launcher's project_new makes a project."},
            {"mcpConnect.", "The MCP panel's rows start and stop the MCP server and issue tokens of clients; an agent never stops its own server nor issues a token."},
            {"view.mcpConnect", "The MCP panel is the person's: its rows start and stop the MCP server and issue tokens."},
            {"preferences.rebind", kShortcutsReason},
            {"preferences.clear", kShortcutsReason},
            {"preferences.reset", kShortcutsReason},
            {"preferences.resetAll", kShortcutsReason},
            {"preferences.swap", kShortcutsReason},
            {"preferences.cancelRebind", kShortcutsReason},
            {"terminal.", kTerminalReason},
            {"todo.signIn", "Signing in opens the person's browser to their account."},
            {"todo.entries.openDashboard", "It opens the person's browser."},
            {"todo.entries.startAgent", "It starts an agent program of the person's machine."},
            {"remote.", "Attach and Detach link the editor to a program of the person's choosing and end the link it works through."},
            {"shaders.open", "It starts the person's own editor program."},
            {"help.openRelease", "It opens the person's browser."},
            {"help.updateApp", kSelfUpdateReason},
            {"help.cancelUpdate", kSelfUpdateReason},
            {"help.getEditor", "It opens the person's browser."},
            {"export.openFolder", "It opens the person's file manager."},
            {"export.run", "It starts the exported program, or a server and the person's browser."},
        };

        constexpr StringView kProfilerTraceValues[] = {"record", "restart", "stop", "write", "writeFrames"};
        constexpr StringView kArtGenServiceValues[] = {"start", "disconnect"};
        constexpr StringView kArtGenSetupValues[] = {"plan", "install", "start", "stop", "cancel", "dismiss"};
        constexpr StringView kArtGenPresetValues[] = {"new", "duplicate", "save", "saveAs", "revert", "resetSize", "acceptDefaults", "takeSlot", "removeReference"};
        constexpr StringView kArtGenReferenceValues[] = {"useFile", "clear", "useSprite", "useShape"};
        constexpr StringView kArtGenRunValues[] = {"generate", "cancel"};
        constexpr StringView kArtGenAcceptValues[] = {"image", "sound", "model"};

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
            {"profiler.trace", Literal("what the Chrome trace does", kProfilerTraceValues)},
            {"artgen.service", Literal("what the button of the service line does", kArtGenServiceValues)},
            {"artgen.setup", Literal("what the button of the setup section does", kArtGenSetupValues)},
            {"artgen.preset", Literal("what the button of the preset form does", kArtGenPresetValues)},
            {"artgen.reference", Literal("what the button of a reference slot does", kArtGenReferenceValues)},
            {"artgen.run", Literal("what the Generate button does", kArtGenRunValues)},
            {"artgen.accept", Literal("which kind of variant is accepted", kArtGenAcceptValues)},
            {"phone.open", Text("the id of a panel (`panel.id` of its row)")},
            {"document.new", Text("the kind of the new document; its name is the `documents.newName` field of the panel")},
            {"document.open", Text("`kind/name` of a document of the app")},
            {"fileChanges.apply", Text("the virtual path of a pending row")},
            {"activity.selectNode", Integer("the runtime id of the node of a row, a whole number")},
            {"history.jump", Integer("the position in the undo history to go to, a whole number")},
            {"particles.applyPreset", Text("the name of a preset of the emitter")},
            {"fieldHelp.select", Text("the name of a field of the chosen class")},
            {"stringTable.select", Text("a string key")},
            {"themeEditor.setColor", Text("a token and a colour, as in `panel #223344`")},
            {"sceneDialogs.addComponent", Text("the class name of the component")},
            {"sceneEditor.addNodeFile", Text("the ref of a node file (`doc_list` kind nodeFile)")},
            {"sceneEditor.newNodeFile", OptionalText("the ref of the new file, `nodes/Hud`; without one the dialog opens for the selected node")},
            {"scene.open", Text("the name of a loaded scene (`doc_list` kind scene)")},
            {"scene.new", OptionalText("the name of the new scene; without one the Scenes panel's name field")},
            {"scene.delete", Text("the name of a loaded scene that is not the start one (`doc_list` kind scene)")},
            {"layouts.load", Text("the name of a saved layout")},
            {"layouts.delete", Text("the name of a saved layout")},
            {"appPanel.perform", Integer("the index of a row of the app's actions, a whole number")},
            {"appPanel.call", Integer("the index of a row of the app's methods, a whole number")},
            {"configEditor.select", Text("the name of a loaded config")},
        };

        constexpr StringView kExportStartWatch[] = {"export.status", "export.countsText", "export.canCancel", "export.hasResult"};
        constexpr StringView kExportCheckWatch[] = {"export.checked", "export.checkSummary"};
        constexpr StringView kArtGenRunWatch[] = {"art.run.state", "art.run.progress", "art.run.doneText", "art.run.failedText", "art.run.requestError"};
        constexpr StringView kArtGenSetupWatch[] = {"art.setup.busy", "art.setup.current", "art.setup.progress", "art.setup.failed", "art.setup.error"};

        constexpr EditorLongRow kLongRows[] = {
            {"export.start", {}, kExportStartWatch, "export"},
            {"export.check", {}, kExportCheckWatch, {}},
            {"artgen.run", "generate", kArtGenRunWatch, "artgen.run"},
            {"artgen.setup", "install", kArtGenSetupWatch, "artgen.setup"},
            {"artgen.setup", "start", kArtGenSetupWatch, "artgen.setup"},
        };

        bool Matches(StringView entry, StringView id) {
            return entry.ends_with('.') ? id.starts_with(entry) : id == entry;
        }

    }  // namespace

    StringView GetCommandGroup(StringView id) {
        return id.substr(0, id.find('.'));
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
