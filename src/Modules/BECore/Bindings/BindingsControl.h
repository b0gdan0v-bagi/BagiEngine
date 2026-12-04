#pragma once

namespace BECore {

    class ControlService;

    /**
     * @brief Registers `bindings_state`: what every `BindingsComponent` of the active scene runs and where its state machines are (`Bindings/CLAUDE.md`, "Seeing the state")
     *
     * `RegisterControlBuiltins` calls it. Registering twice replaces the handler.
     */
    void RegisterBindingsControl(ControlService& service);

}  // namespace BECore
