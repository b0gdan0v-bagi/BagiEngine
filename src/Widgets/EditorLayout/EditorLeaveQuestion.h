#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What a person asked to leave the editor by, and so what runs once nothing unsaved is in the way
    CORE_ENUM(EditorLeaveAction, uint8_t, Quit, Restart, SwitchMode)

    /// True while a text or number field holds what was typed into it and has not committed it, so that no document knows of it yet; false with no ImGui context
    [[nodiscard]] bool IsTypingIntoField();

    /// The person's answer to EditorLeaveQuestion that lets the action run
    struct EditorLeaveAnswer {
        EditorLeaveAction action = EditorLeaveAction::Quit;
        bool discarded = false;  ///< the person agreed to lose what is unsaved; false: it was saved
    };

    /**
     * @brief The question Save / Discard / Cancel that stands between a person and a way out of the editor while something is unsaved
     *
     * Owned by EditorLayoutWidget. Ask() only notes the request, because it comes from a command, Back or the window's close button, partly outside an
     * ImGui frame; Draw() opens the modal and returns the answer. A popup or modal that is already open is closed first, a modal by its owner, as Back
     * closes it: opening over it would drop it and leave its owner saying it is open. Save writes every unsaved document and lets the action run only
     * when nothing stayed unsaved and no edits were dropped for a file that changed on disk; the question names those and stays. Back and Escape
     * cancel.
     */
    class EditorLeaveQuestion {
    public:
        /// Asks about @p action at the next Draw(); nothing while a question is already there, which keeps its own action
        void Ask(EditorLeaveAction action);

        /// True from Ask() until the person has answered
        [[nodiscard]] bool IsAsking() const {
            return _action.has_value();
        }

        /// Inside the editor's root window, every frame. @return the answer that lets the action run, once; nothing for Cancel and while no answer is given
        [[nodiscard]] Optional<EditorLeaveAnswer> Draw();

    private:
        Optional<EditorLeaveAnswer> DrawAnswers();

        Optional<EditorLeaveAction> _action;
        Vector<String> _unsaved;  ///< the ids of the question, read when it is asked and after a Save
        Vector<String> _lost;     ///< the ids whose edits the last Save dropped
        bool _saveFailed = false;
        int _framesBlocked = 0;  ///< frames spent waiting for other popups to close
    };

}  // namespace BECore
