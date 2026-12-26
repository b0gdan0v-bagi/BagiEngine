#include "EditorHost.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectTemplates.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Utils/EngineTools.h>
#include <Widgets/ArtGen/ArtGenLaunch.h>
#include <Widgets/EditorLayout/EditorCommands.h>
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
        /// Generate needs the art service and ComfyUI as processes, Export the build tools as processes, a new game a second program on a new folder,
        /// File changes a watch of the project's files, the Chrome trace a file to open, Shaders a compiler and another program, a page opens no control
        /// link to attach with, a saved picture of the viewport would be gone at the next reload, chat windows need a PTY and a shell of the machine, MCP a socket to serve,
        /// the Todo tab has no browser transport until editor-todo-web, the Agents workspace is that panel and the Viewport, the Chat workspace is the chat windows, and a page replaces no program;
        /// the files of a state dump were not checked on a page or a phone
        constexpr StringView kNotInBrowser[] = {"view.generate",     "artgen.",      "view.export",     "export.",          "view.fileChanges", "project.",       "fileChanges.",
                                                "profiler.trace",    "view.attach",  "remote.",         "viewport.capture", "view.shaders",     "shaders.",       "terminal.",
                                                "view.todo",         "todo.",        "view.mcpConnect", "mcpConnect.",      "workspace.agents", "workspace.chat", "help.updateApp",
                                                "help.cancelUpdate", "file.restart", "play.saveState",  "play.loadState"};

        /// What needs a template to copy, matched like kNotInBrowser
        constexpr StringView kNeedsTemplates[] = {"project."};

        /// What runs a Python tool of the engine, matched like kNotInBrowser
        constexpr StringView kNeedsExportScript[] = {"view.export", "export."};
        /// What only the generation service does, which the editor runs from the engine's bridge script
        constexpr StringView kNeedsArtGenBridge[] = {"artgen.setup", "artgen.service"};
        /// The rest of Generate works over the service or over "My GPU machine", which takes sockets and no script
        constexpr StringView kNeedsArtGen[] = {"view.generate", "artgen."};
        constexpr bool kHasGpuTarget = BE_WITH_REMOTE_CONTROL;

        /// What a phone cannot do on top of kNotInBrowser, matched like it: Play mode has no ImGui, so only a keyboard's chord would lead back from it, nothing hands a file out of
        /// the app's storage, and the editor that makes games does not run on a phone
        constexpr StringView kNotOnPhone[] = {"mode.toggle", "editLayer.export", "help.getEditor"};

        /// What needs an edit layer, a folder of the editor's own that keeps the saves, matched like kNotInBrowser
        constexpr StringView kNeedsEditLayer[] = {"editLayer."};

        /// What sends a person to the editor that makes games, matched like kNotInBrowser: of no use where this one can
        constexpr StringView kOnlyWithoutProjects[] = {"help.getEditor"};

        template <size_t N>
        bool IsListed(const StringView (&table)[N], StringView commandId) {
            return std::ranges::any_of(table, [commandId](StringView entry) { return entry.ends_with('.') ? commandId.starts_with(entry) : commandId == entry; });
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
            const Vector<Path> layers = CoreManager::GetFileSystem().GetMountLayers(MountPoints::config);
            return (exports ? FindEngineScript(layers, kExportScript) : FindArtGenBridge(layers)).has_value();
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

    bool IsEditorCommandAvailable(StringView commandId) {
        if (IsListed(kNeedsTemplates, commandId) && !ShipsTemplates()) {
            return false;
        }
        const EditorHostKind host = GetEditorHost();
        if (IsListed(kOnlyWithoutProjects, commandId) &&
            ((host == EditorHostKind::Desktop && !IsEditorSealedPackage()) || IsEditorCommandAvailable(PoolString(EditorCommandIds::kProjectNew).ToStringView()))) {
            return false;
        }
        if (host == EditorHostKind::Desktop) {
            return !IsListed(kNeedsEditLayer, commandId) && HasEngineTool(commandId);
        }
        return !IsListed(kNotInBrowser, commandId) && (host != EditorHostKind::Phone || !IsListed(kNotOnPhone, commandId));
    }

    ReloadNoticeContent ReloadNoticeText(EditLayerState state) {
        if (GetEditorHost() == EditorHostKind::Phone) {
            return {"Your edits are kept on this phone",
                    "What you change and save here is kept on this phone for this app, also over an update of the app. Discard My Edits, in the command palette, drops it "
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
