#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class AssetInspectorWidget;
    class ControlService;

    namespace TerrainFilesControlErrors {
        /// `terrain_edit` with `undo`: no edit of the file is held
        inline constexpr StringView kNothingToUndo = "nothing_to_undo";
        /// `terrain_edit` with `undo`: somebody else wrote the file since its last edit
        inline constexpr StringView kFileChanged = "file_changed";
        /// `terrain_edit`, `terrain_paint`: the file was not written
        inline constexpr StringView kSaveFailed = "save_failed";
    }  // namespace TerrainFilesControlErrors

    /// The most operations `terrain_edit`, or rules `terrain_paint`, takes in a call
    inline constexpr size_t kMaxTerrainRequestShapes = 64;
    /// The most points that the roads of one call have together: each is measured against every sample or pixel
    inline constexpr size_t kMaxTerrainRequestRoadPoints = 256;

    /// `terrain_edit`. The text is that of the handler's own local
    struct TerrainEditAnswer {
        BE_CLASS(TerrainEditAnswer)

        BE_REFLECT_FIELD uint32_t clipped = 0;
        BE_REFLECT_FIELD float highest = 0.0f;
        BE_REFLECT_FIELD float lowest = 0.0f;
        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD uint32_t side = 0;
    };

    /// `terrain_paint`. The text is that of the handler's own local
    struct TerrainPaintAnswer {
        BE_CLASS(TerrainPaintAnswer)

        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD uint32_t resolution = 0;
        BE_REFLECT_FIELD ArenaVector<float> shares;  ///< of each layer, layer 0 first
    };

    /**
     * @brief Registers `terrain_edit` and `terrain_paint` on @p service (`.claude/rules/control-editor-api.md`, "terrain_edit, terrain_paint")
     *
     * Called by `RegisterAssetInspectorControl`: the methods live as long as the widget does. @p widget must outlive the registration.
     */
    void RegisterTerrainFilesControl(ControlService& service, AssetInspectorWidget& widget);

    /// Takes the methods away from @p service
    void UnregisterTerrainFilesControl(ControlService& service);

}  // namespace BECore
