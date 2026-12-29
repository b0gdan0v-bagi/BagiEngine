#pragma once

namespace BECore {

    class ControlCall;

    /// `ui_tree`: the canvases of the active scene and their elements (`.claude/rules/ui-control-api.md`)
    void HandleUITree(ControlCall& call);

}  // namespace BECore
