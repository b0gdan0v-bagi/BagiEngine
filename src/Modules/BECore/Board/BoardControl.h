#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers `board_state`: what every `ItemBoardComponent` of the active scene shows (`Board/CLAUDE.md`, "Seeing the state")
     *
     * `RegisterControlBuiltins` calls it. Registering twice replaces the handler.
     */
    void RegisterBoardControl(ControlService& service);

}  // namespace BECore
