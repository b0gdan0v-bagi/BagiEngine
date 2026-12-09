#include "EditorHost.h"

namespace BECore {

    namespace {

#ifdef __EMSCRIPTEN__
        constexpr EditorHostKind kBuildHost = EditorHostKind::Browser;
#else
        constexpr EditorHostKind kBuildHost = EditorHostKind::Desktop;
#endif

        /// What a browser cannot do: a command id, or with a trailing dot every command whose id starts so.
        /// Generate needs the art service and ComfyUI as processes, Export the build tools as processes, File changes a watch of the project's files, the
        /// Chrome trace a file to open, a page opens no control link to attach with, and a saved picture of the viewport would be gone at the next reload
        constexpr StringView kNotInBrowser[] = {"view.generate", "artgen.",        "view.export", "export.", "view.fileChanges",
                                                "fileChanges.",  "profiler.trace", "view.attach", "remote.", "viewport.capture"};

        /// What only a browser has, matched like kNotInBrowser: the commands of the page's edit layer, a folder of the page's own file system that the page keeps in IndexedDB
        constexpr StringView kOnlyInBrowser[] = {"editLayer."};

        template <size_t N>
        bool IsListed(const StringView (&table)[N], StringView commandId) {
            return std::ranges::any_of(table, [commandId](StringView entry) { return entry.ends_with('.') ? commandId.starts_with(entry) : commandId == entry; });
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

    bool IsEditorCommandAvailable(StringView commandId) {
        if (GetEditorHost() != EditorHostKind::Browser) {
            return !IsListed(kOnlyInBrowser, commandId);
        }
        return !IsListed(kNotInBrowser, commandId);
    }

    ReloadNoticeContent ReloadNoticeText(EditLayerState state) {
        if (state == EditLayerState::Persistent) {
            return {"Your edits are kept in this browser", "What you change here is kept in this browser for this page, and a reload brings it back. File > Export Changes downloads what you saved as "
                                                           "a zip for tools/webedit/apply_edits.py. File > Discard My Edits drops it and brings back the content the page came with. "
                                                           "Deleting or renaming an asset is not possible yet, and the editor's own settings and layouts are not kept."};
        }
        return {"Nothing is kept", "Nothing you change here is kept: a reload brings back the content the page came with. File > Export Changes still downloads what you saved in this page. "
                                   "This browser refused to store the edits of the page, or the page could not be named."};
    }

    bool ReloadNotice::Take(EditorHostKind host) {
        if (_taken || host != EditorHostKind::Browser) {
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
