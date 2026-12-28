#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class EditorDocuments;

    /// Whether going away now loses work: @p sceneDirty (the scene's edit history, which outlives the panels, so it counts in the Play mode too) or a dirty document of @p documents
    [[nodiscard]] bool HasUnsavedEdits(const EditorDocuments& documents, bool sceneDirty);

    /// The ids of what HasUnsavedEdits() counts, the scene as `scene` when no document of it says so
    [[nodiscard]] Vector<String> GetUnsavedEditIds(const EditorDocuments& documents, bool sceneDirty);

    /// Allowed while the page is left on purpose with the loss agreed to (a confirmed discard reloads it): nothing is asked then
    void SetPageLeaveAllowed(bool allowed);

    /// Whether leaving the page has to be confirmed. It collects the documents, which allocates: for the moment the browser asks, never per frame
    [[nodiscard]] bool ShouldAskBeforeLeaving();

    /// False for a window no person sees and for an app in the background: a question there is never answered, so a quit passes and a signal ends such a run
    [[nodiscard]] bool CanAnswerQuitQuestion();

    /**
     * @brief Sets the leave guard of the Play run mode, which has no widget that could ask, in place of any other
     *
     * It holds a quit over unsaved work and requests the Editor mode, whose layout widget takes it with TakeHeldQuit() and asks. It belongs to no
     * widget, because the editor's widgets are gone while it is needed.
     */
    void SetPlayModeLeaveGuard();

    /// True once after SetPlayModeLeaveGuard()'s guard held a quit
    [[nodiscard]] bool TakeHeldQuit();

    /**
     * @brief Makes the browser ask before the page is left (close, Back, reload) while ShouldAskBeforeLeaving().
     *
     * Once per page load, later calls do nothing; nothing off the web. The handler belongs to no widget and stays when the editor's widgets are
     * gone. But SDL clears every callback of the event when it destroys the window (`Emscripten_UnregisterEventHandlers`), this one included, and
     * a later call does not register it again.
     */
    void InstallPageLeaveGuard();

}  // namespace BECore
