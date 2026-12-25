#pragma once

/// The two children the Scene Editor's window stacks, local and remote: the hierarchy and, under it, the inspector. Each is ended with `ImGui::EndChild()`
namespace BECore::SceneEditorSplit {

    /// Begins "##hierarchy": the window's width and half of its free height until its lower border is dragged, which ImGui keeps in its ini file
    void BeginHierarchy();

    /// Begins "##inspector" under it, which takes the rest
    void BeginInspector();

}  // namespace BECore::SceneEditorSplit
