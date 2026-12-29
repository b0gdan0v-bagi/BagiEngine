#pragma once

namespace BECore {

    class ControlCall;
    class ControlService;

    // The UI methods of the control API that press and type as a person would (`.claude/rules/ui-control-api.md`). `service` hears which canvas was touched

    /// `ui_click`
    void HandleUIClick(ControlCall& call, ControlService& service);
    /// `ui_type`
    void HandleUIType(ControlCall& call, ControlService& service);
    /// `ui_back`
    void HandleUIBack(ControlCall& call);

}  // namespace BECore
