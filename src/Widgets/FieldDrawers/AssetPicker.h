#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class FileSystem;

    /**
     * @file
     * The pickers of a value that names content: a button, with the picture of the value in its tooltip, that opens a searchable list with "(none)" first.
     * ImGui only, called in a window or a popup, once per frame the value is drawn. @p id is the button's label after its icon, unique in the window. The
     * button is disabled in a disabled scope, and an open list closes there. A pick is answered in the frame of the click and only when it differs from
     * @p current; "(none)" answers with an empty value. The textures a picker loads: `Widgets/FieldDrawers/CLAUDE.md`, "Pickers".
     */

    /// The content files of @p kind (never `None`), listed when the list opens and on its Rescan; the value is a virtual path
    [[nodiscard]] Optional<PoolString> DrawAssetPicker(const char* id, AssetKind kind, StringView current);

    /// The sprites of `CoreManager::GetTextureLibrary()`; the value is a sprite's name
    [[nodiscard]] Optional<PoolString> DrawSpritePicker(const char* id, StringView current);

    /**
     * @brief Between a picker and the text field of its value: the field goes on the same line and gives up the button's room, so its name stays in
     * the column of the other fields
     *
     * Called right after the picker, with @p fieldWidth the `ImGui::CalcItemWidth()` read before it.
     */
    void ContinueFieldAfterPicker(float fieldWidth);

    /// The value of a field that takes picks only, where a typed text is not wanted: a read-only text labelled @p label, "(none)" for an empty value
    void DrawPickedValue(const char* label, StringView value);

    /// The files the pickers of the current ImGui context list, in place of the engine's (null: the engine's); @p fileSystem outlives that context
    void SetAssetPickerFileSystem(const FileSystem* fileSystem);

}  // namespace BECore
