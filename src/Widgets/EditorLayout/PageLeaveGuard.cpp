#include "PageLeaveGuard.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Widgets/EditorDocuments.h>

#ifdef __EMSCRIPTEN__
#include <BECore/Lifecycle/AppLifecycle.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif

namespace BECore {

    namespace {

        bool& LeaveAllowed() {
            static bool allowed = false;
            return allowed;
        }

#ifdef __EMSCRIPTEN__
        void ResumeAfterDialog(void* /*userData*/) {
            CoreManager::GetLifecycle().EnterForeground();
        }

        const char* OnBeforeUnload(int /*eventType*/, const void* /*reserved*/, void* /*userData*/) {
            // SDL's handler of this event has sent SDL_EVENT_TERMINATING, which put the app in the background, and a page the person keeps
            // would stay there with its frames stopped. A zero delay runs after the dialog and only if the page is still there
            emscripten_async_call(&ResumeAfterDialog, nullptr, 0);
            // The browser shows its own words: any text that is not empty makes it ask
            return ShouldAskBeforeLeaving() ? "Unsaved changes" : nullptr;
        }
#endif

    }  // namespace

    bool HasUnsavedEdits(const EditorDocuments& documents, bool sceneDirty) {
        if (sceneDirty) {
            return true;
        }
        const Vector<EditorDocumentState> rows = documents.Collect();
        return eastl::any_of(rows.begin(), rows.end(), [](const EditorDocumentState& row) { return row.dirty; });
    }

    Vector<String> GetUnsavedEditIds(const EditorDocuments& documents, bool sceneDirty) {
        Vector<String> ids;
        bool sceneListed = false;
        for (EditorDocumentState& row : documents.Collect()) {
            if (row.dirty) {
                sceneListed = sceneListed || row.kind == EditorDocumentKind::Scene;
                ids.push_back(std::move(row.id));
            }
        }
        if (sceneDirty && !sceneListed) {
            ids.emplace_back("scene");
        }
        return ids;
    }

    void SetPageLeaveAllowed(bool allowed) {
        LeaveAllowed() = allowed;
    }

    bool ShouldAskBeforeLeaving() {
        return !LeaveAllowed() && HasUnsavedEdits(CoreManager::GetEditorDocuments(), CoreManager::GetSceneEditHistory().IsDirty());
    }

    void InstallPageLeaveGuard() {
#ifdef __EMSCRIPTEN__
        static bool installed = false;
        if (!installed) {
            installed = true;
            // Never with a null callback: that removes SDL's handler of the event too
            emscripten_set_beforeunload_callback(nullptr, &OnBeforeUnload);
        }
#endif
    }

}  // namespace BECore
