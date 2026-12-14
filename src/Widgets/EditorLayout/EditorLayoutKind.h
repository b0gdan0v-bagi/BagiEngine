#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// How the editor's windows are arranged: Desktop is the dock space with its menu bar and status bar, Phone shows one panel at a time under a bar of commands,
    /// Chat the game's picture and the Agent Chat together under a bar (ChatViewLayout.h)
    CORE_ENUM(EditorLayoutKind, uint8_t, Desktop, Phone, Chat)

    /// What the person chose in the preferences: Auto follows the build (DefaultEditorLayout), the others force a layout
    CORE_ENUM(EditorLayoutChoice, uint8_t, Auto, Desktop, Phone, Chat)

    /// The layout of this build when the choice is Auto: Phone on an Android or iOS build, Desktop elsewhere, unless SetDefaultEditorLayout chose another
    [[nodiscard]] EditorLayoutKind DefaultEditorLayout();

    /// For tests of the Phone layout on a desktop. Set it before the layout widget is made: it resolves the stored choice at its first Update
    void SetDefaultEditorLayout(EditorLayoutKind kind);

    /// The layout @p choice stands for: Auto the default of the build, every other choice the layout of its name
    [[nodiscard]] EditorLayoutKind ResolveEditorLayout(EditorLayoutChoice choice);

    /// The layout in force. A panel reads it every frame to decide how to draw its window; only the layout widget sets it (main thread)
    [[nodiscard]] EditorLayoutKind GetActiveEditorLayout();

    void SetActiveEditorLayout(EditorLayoutKind kind);

    /// Whether the layout has no menu bar, dock space or status bar: it places every window itself (BeginPhonePage) and the desktop layout is kept aside
    [[nodiscard]] constexpr bool IsPagedLayout(EditorLayoutKind kind) {
        return kind != EditorLayoutKind::Desktop;
    }

}  // namespace BECore
