#include "EditorHost.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectTemplates.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Utils/EngineTools.h>
#include <Widgets/ArtGen/ArtGenLaunch.h>
#include <Widgets/Artifacts/BagiCi.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Export/Device/ExportAdb.h>
#include <Widgets/Export/ExportApp.h>
#include <Widgets/Export/ExportLaunch.h>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace BECore {

    namespace {

#if defined(__EMSCRIPTEN__)
        constexpr EditorHostKind kBuildHost = EditorHostKind::Browser;
#elif defined(__ANDROID__) || (defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
        constexpr EditorHostKind kBuildHost = EditorHostKind::Phone;
#else
        constexpr EditorHostKind kBuildHost = EditorHostKind::Desktop;
#endif

        /// What neither a browser nor a phone can do: a command id, or with a trailing dot every command whose id starts so.
        /// Generate, the Art Inbox and the Art Sources need the art service and ComfyUI as processes, Export the build tools as processes, a new game a second program on a new folder,
        /// File changes a watch of the project's files, the Chrome trace a file to open, Shaders a compiler and another program, a page opens no control
        /// link to attach with, a saved picture of the viewport would be gone at the next reload, chat windows need a PTY and a shell of the machine, MCP a socket to serve,
        /// the Todo tab has no browser transport until editor-todo-web, the Agents workspace is that panel and the Viewport, the Chat workspace is the chat windows, and a page replaces no program;
        /// the files of a state dump were not checked on a page or a phone
        constexpr StringView kNotInBrowser[] = {"view.generate",    "artgen.",    "view.artInbox",     "artInbox.",      "view.artSources", "artSources.",   "view.export",      "export.",
                                                "view.fileChanges", "project.",   "fileChanges.",      "profiler.trace", "view.attach",     "remote.",       "viewport.capture", "view.shaders",
                                                "shaders.",         "terminal.",  "view.todo",         "todo.",          "view.mcpConnect", "mcpConnect.",   "workspace.agents", "workspace.chat",
                                                "help.updateApp",   "view.agent", "help.cancelUpdate", "file.restart",   "play.saveState",  "play.loadState"};

        /// What needs a template to copy, matched like kNotInBrowser
        constexpr StringView kNeedsTemplates[] = {"project."};

        /// What downloads or sends a project, which only `bagi-ci` can, matched like kNotInBrowser
        constexpr StringView kNeedsBagiCi[] = {"project.fetch", "project.lists.openBuild", "project.send", "project.send.start"};

        /// What runs a Python tool of the engine, matched like kNotInBrowser
        constexpr StringView kNeedsExportScript[] = {"view.export", "export."};
        /// What sends a package to the artifacts, which only `bagi-ci` does
        constexpr StringView kNeedsUploadTool[] = {"export.openPage", "export.upload", "export.uploadAnyway"};
        /// What runs `adb` (`Export/Device`)
        constexpr StringView kNeedsAdb[] = {"export.listDevices", "export.runOnDevice"};
        /// What only the generation service does, which the editor runs from the engine's bridge script
        constexpr StringView kNeedsArtGenBridge[] = {"artgen.setup", "artgen.service"};
        /// The rest of Generate, the Art Inbox and the Art Sources work over the service or over "My GPU machine", which takes sockets and no script
        constexpr StringView kNeedsArtGen[] = {"view.generate", "artgen.", "view.artInbox", "artInbox.", "view.artSources", "artSources."};
        constexpr bool kHasGpuTarget = BE_WITH_REMOTE_CONTROL;

        struct UnofferedRow {
            StringView id;
            StringView reason;
        };

        constexpr StringView kNoTodoTransportReason = "The Todo tab cannot reach the todo store from a browser page\n"
                                                      "or a phone yet: it has no transport there.";
        constexpr StringView kNoMcpSocketReason = "A browser page or a phone serves no MCP:\n"
                                                  "the server needs a socket to listen on.";
        constexpr StringView kUncheckedStateDumpReason = "State dump files were not checked on a browser page\n"
                                                         "or a phone, so they are off there.";

        /// The rows of kNotInBrowser with a cause of their own, matched like it
        constexpr UnofferedRow kNotInBrowserBecause[] = {
            {"view.todo", kNoTodoTransportReason},         {"todo.", kNoTodoTransportReason},   {"workspace.agents", kNoTodoTransportReason},
            {"view.mcpConnect", kNoMcpSocketReason},       {"mcpConnect.", kNoMcpSocketReason}, {"play.saveState", kUncheckedStateDumpReason},
            {"play.loadState", kUncheckedStateDumpReason},
        };

        /// What a phone cannot do on top of kNotInBrowser, each row with why
        constexpr UnofferedRow kNotOnPhone[] = {
            {"mode.toggle", "Play mode has no ImGui, so on a phone only a keyboard\nwould lead back from it."},
            {"editLayer.export", "Nothing on a phone hands a file out of the app's storage."},
            {"help.getEditor", "The editor that makes apps does not run on a phone."},
        };

        /// What needs an edit layer, a folder of the editor's own that keeps the saves, matched like kNotInBrowser
        constexpr StringView kNeedsEditLayer[] = {"editLayer."};

        /// What sends a person to the editor that makes games, matched like kNotInBrowser: of no use where this one can
        constexpr StringView kOnlyWithoutProjects[] = {"help.getEditor"};

        // The reasons are read by an agent and, broken into lines, by a person in a menu
        constexpr StringView kNoTemplatesReason = "This program ships no project templates,\nso it makes and opens no projects.";
        constexpr StringView kDeveloperCheckoutReason = "This program is not a downloaded editor,\nso it sends nobody to download one.";
        constexpr StringView kMakesAppsReason = "This editor makes new apps itself.";
        constexpr StringView kNoEditLayerReason = "This editor saves into the content's own files:\nthere is no layer of edits to export or discard.";
        constexpr StringView kNoBagiCiReason = "This computer has no bagi-ci, the program that keeps sent\n"
                                               "artifacts: install it and sign it in.";
        constexpr StringView kNoUploadToolReason = "This computer has no bagi-ci,\nso nothing is uploaded.";
        constexpr StringView kNoArtGenReason = "Generate Art needs Python and the engine's tools,\nwhich this program does not carry.";
        constexpr StringView kNoExportToolReason = "This editor carries no export tool. The downloaded editor\n"
                                                   "for a Mac exports a project, and a build of the engine's\n"
                                                   "sources does with this one command:\n"
                                                   "python3 tools/export/export.py build --project <folder>\n"
                                                   "--config release --app --play\n"
                                                   "(or --platform web or --platform android for --app --play).";
        constexpr StringView kNoExportNoProjectsReason = "This editor has no export tool and no projects.\n"
                                                         "Make an app of your own in the plain BagiEngine editor\n"
                                                         "(File > Get the editor to make an app...).";
        constexpr StringView kNoExportHereReason = "No program can be started here, so nothing is exported.\n"
                                                   "Export with the downloaded editor for a Mac, or with\n"
                                                   "a build of the engine's sources.";
        constexpr StringView kNotInBrowserReason = "A browser page or a phone cannot do this: it needs a program,\n"
                                                   "a file watch or a file to take away.";

        bool IsNamedBy(StringView entry, StringView commandId) {
            return entry.ends_with('.') ? commandId.starts_with(entry) : commandId == entry;
        }

        template <size_t N>
        bool IsListed(const StringView (&table)[N], StringView commandId) {
            return std::ranges::any_of(table, [commandId](StringView entry) { return IsNamedBy(entry, commandId); });
        }

        Optional<bool>& TemplatesOfTest() {
            static Optional<bool> shipped;
            return shipped;
        }

        bool ShipsTemplates() {
            if (const Optional<bool> shipped = TemplatesOfTest()) {
                return *shipped;
            }
            return CoreManager::IsInstanceCreated() && !ProjectTemplateFolders(CoreManager::GetFileSystem()).empty();
        }

        Optional<bool>& SealedPackageOfTest() {
            static Optional<bool> sealed;
            return sealed;
        }

        Optional<bool>& EngineToolsOfTest() {
            static Optional<bool> shipped;
            return shipped;
        }

        Optional<bool>& ExportPackageOfTest() {
            static Optional<bool> present;
            return present;
        }

        bool HasExportPackage() {
            if (const Optional<bool> present = ExportPackageOfTest()) {
                return *present;
            }
            return GetExportPackage().has_value();
        }

        /// Whether the script of every tool that @p commandId cannot do without lies below a content root, which a package's content does not.
        /// An export needs no script in a package that exports by itself
        bool HasEngineTool(StringView commandId) {
            const bool exports = IsListed(kNeedsExportScript, commandId);
            const bool bridged = IsListed(kNeedsArtGenBridge, commandId) || (!kHasGpuTarget && IsListed(kNeedsArtGen, commandId));
            if (!exports && !bridged) {
                return true;
            }
            if (exports && HasExportPackage()) {
                return true;
            }
            if (const Optional<bool> shipped = EngineToolsOfTest()) {
                return *shipped;
            }
            if (!CoreManager::IsInstanceCreated()) {
                return false;
            }
            const FileSystem& files = CoreManager::GetFileSystem();
            return (exports ? FindProgramScript(files, kExportScript) : FindArtGenBridge(files)).has_value();
        }

        EditorHostKind& CurrentHost() {
            static EditorHostKind host = kBuildHost;
            return host;
        }

    }  // namespace

    EditorHostKind GetEditorHost() {
        return CurrentHost();
    }

    void SetEditorHost(EditorHostKind host) {
        CurrentHost() = host;
    }

    void SetEditorProjectTemplates(Optional<bool> shipped) {
        TemplatesOfTest() = shipped;
    }

    void SetEditorEngineTools(Optional<bool> shipped) {
        EngineToolsOfTest() = shipped;
    }

    void SetEditorExportPackage(Optional<bool> present) {
        ExportPackageOfTest() = present;
    }

    bool IsEditorSealedPackage() {
        if (const Optional<bool> sealed = SealedPackageOfTest()) {
            return *sealed;
        }
        static const bool sealed = [] {
            const Optional<PackagedContentRoots> packaged = FindPackagedContentRoots(ExecutableDirectory());
            return packaged && (packaged->editor || packaged->perAppWrites);
        }();
        return sealed;
    }

    void SetEditorSealedPackage(Optional<bool> sealed) {
        SealedPackageOfTest() = sealed;
    }

    Optional<StringView> FindEditorCommandUnavailableReason(StringView commandId) {
        if (IsListed(kNeedsTemplates, commandId) && !ShipsTemplates()) {
            return kNoTemplatesReason;
        }
        const EditorHostKind host = GetEditorHost();
        if (IsListed(kOnlyWithoutProjects, commandId)) {
            if (host == EditorHostKind::Desktop && !IsEditorSealedPackage()) {
                return kDeveloperCheckoutReason;
            }
            if (IsEditorCommandAvailable(PoolString(EditorCommandIds::kProjectNew).ToStringView())) {
                return kMakesAppsReason;
            }
        }
        if (host == EditorHostKind::Desktop) {
            if (IsListed(kNeedsEditLayer, commandId)) {
                return kNoEditLayerReason;
            }
            if (IsListed(kNeedsBagiCi, commandId) && !GetBagiCi()) {
                return kNoBagiCiReason;
            }
            if (HasEngineTool(commandId)) {
                if (IsListed(kNeedsUploadTool, commandId) && !GetBagiCi()) {
                    return kNoUploadToolReason;
                }
                if (IsListed(kNeedsAdb, commandId) && !GetExportAdb().has_value()) {
                    return kExportNoAdbReason;
                }
                return {};
            }
            if (!IsListed(kNeedsExportScript, commandId)) {
                return kNoArtGenReason;
            }
            // Only the editor that makes apps ships templates, so it is told apart from an app's own editor
            return ShipsTemplates() ? kNoExportToolReason : kNoExportNoProjectsReason;
        }
        if (IsListed(kNotInBrowser, commandId)) {
            if (IsListed(kNeedsExportScript, commandId)) {
                return kNoExportHereReason;
            }
            const auto because = std::ranges::find_if(kNotInBrowserBecause, [commandId](const UnofferedRow& row) { return IsNamedBy(row.id, commandId); });
            return because != std::end(kNotInBrowserBecause) ? because->reason : kNotInBrowserReason;
        }
        if (host == EditorHostKind::Phone) {
            const auto refused = std::ranges::find(kNotOnPhone, commandId, &UnofferedRow::id);
            if (refused != std::end(kNotOnPhone)) {
                return refused->reason;
            }
        }
        return {};
    }

    bool IsEditorCommandAvailable(StringView commandId) {
        return !FindEditorCommandUnavailableReason(commandId).has_value();
    }

    ReloadNoticeContent ReloadNoticeText(EditLayerState state) {
        if (GetEditorHost() == EditorHostKind::Phone) {
            return {"Your edits are kept on this phone",
                    "What you change and save here is kept on this phone for this app, also over an update of the app. Discard My Edits (More, then Find) drops it "
                    "and closes the app, and the next start shows the content the app came with. Deleting or renaming an asset is not possible. The editor's preferences, "
                    "hotkeys and layouts are kept too, and Discard My Edits leaves them."};
        }
        if (state == EditLayerState::Persistent) {
            return {"Your edits are kept in this browser",
                    "What you change here is kept in this browser for this page, and a reload brings it back. File > Export Changes downloads what you saved as "
                    "a zip for tools/webedit/apply_edits.py. File > Discard My Edits drops it and brings back the content the page came with. "
                    "Deleting or renaming an asset is not possible yet. The editor's preferences, hotkeys and layouts are kept too, and Discard My Edits leaves them. "
                    "The page asks before it closes with unsaved changes."};
        }
        return {"Nothing is kept", "Nothing you change here is kept: a reload brings back the content the page came with. "
                                   "This browser refused to store the edits of the page, or the page could not be named. The editor's preferences, hotkeys and layouts start over too. "
                                   "The page asks before it closes with unsaved changes."};
    }

    ReloadNoticeContent BaseNoticeText(EditLayerBaseState state) {
        const bool phone = GetEditorHost() == EditorHostKind::Phone;
        switch (state) {
            case EditLayerBaseState::Changed:
                if (phone) {
                    return {"Your edits are from another build", "This app carries other content than the build your kept edits were made on. The files of your edits still win over the new content. "
                                                                 "Discard My Edits to start from this build (the app closes), or keep editing."};
                }
                return {"Your edits are from another build",
                        "This page was built from other commits than the build your kept edits were made on. The files of your edits still win over the new content. "
                        "Export Changes first, then Discard My Edits to start from this build, or keep editing: the export keeps naming the older build."};
            case EditLayerBaseState::Unknown:
                if (phone) {
                    return {"Your edits may be from another build", "The app cannot tell which build your kept edits were made on. The files of your edits still win over its content. "
                                                                    "Discard My Edits to start from this build (the app closes), or keep editing."};
                }
                return {"Your edits may be from another build",
                        "This page cannot tell which build your kept edits were made on. The files of your edits still win over the content of this page. "
                        "The export will name the build your kept edits record, or this page's build where they record none, so check them against it before you apply them."};
            case EditLayerBaseState::None:
            case EditLayerBaseState::Same:
                break;
        }
        return ReloadNoticeText(EditLayerState::Persistent);
    }

    bool ReloadNotice::Take(EditorHostKind host) {
        const bool noticed = host == EditorHostKind::Browser || (host == EditorHostKind::Phone && GetEditLayerState() == EditLayerState::Persistent);
        if (_taken || !noticed) {
            return false;
        }
        _taken = true;
        return true;
    }

    ReloadNotice& GetReloadNotice() {
        static ReloadNotice notice;
        return notice;
    }

}  // namespace BECore
