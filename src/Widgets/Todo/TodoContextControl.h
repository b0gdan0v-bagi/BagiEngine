#pragma once

namespace BECore {

    class ControlService;
    class TodoContextSource;

    /**
     * @brief Registers `editor_context` on @p service (`.claude/rules/control-editor-api.md`): the object the Todo tab attaches to a new entry
     *
     * A read of local state, with no sign-in and no parameters. @p source must outlive the registration, which its owner ends with `UnregisterTodoContextControl`.
     */
    void RegisterTodoContextControl(ControlService& service, TodoContextSource& source);

    void UnregisterTodoContextControl(ControlService& service);

}  // namespace BECore
