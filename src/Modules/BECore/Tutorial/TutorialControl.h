#pragma once

namespace BECore {

    class ControlService;
    class TutorialHub;

    /**
     * @brief Registers the tutorial methods of the control API on the runner attached to @p hub (`Tutorial/CLAUDE.md`, "Control methods")
     *
     * `tutorial_state`, `tutorial_start {id, replay?}`, `tutorial_advance` and `tutorial_skip`; each answers the state. @p hub must outlive the registration (CoreManager registers its own).
     * Registering twice replaces the handlers.
     */
    void RegisterTutorialControl(ControlService& service, TutorialHub& hub);

}  // namespace BECore
