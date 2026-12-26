#pragma once

#include <BECore/Resource/AssetKind.h>
#include <Widgets/Icons/IconsLucide.h>

namespace BECore {

    /// The Lucide glyph that stands for a file of @p kind where there is no picture of it
    [[nodiscard]] constexpr const char* IconOfAssetKind(AssetKind kind) {
        switch (kind) {
            case AssetKind::Texture:
                return ICON_LC_IMAGE;
            case AssetKind::Font:
                return ICON_LC_TYPE;
            case AssetKind::Sound:
                return ICON_LC_MUSIC;
            case AssetKind::Scene:
                return ICON_LC_CLAPPERBOARD;
            case AssetKind::Node:
                return ICON_LC_BOX;
            case AssetKind::UiDocument:
                return ICON_LC_LAYOUT_TEMPLATE;
            case AssetKind::Config:
                return ICON_LC_SETTINGS;
            case AssetKind::Model:
                return ICON_LC_AXIS_3D;
            case AssetKind::Material:
                return ICON_LC_PALETTE;
            case AssetKind::HeightMap:
                return ICON_LC_MOUNTAIN;
            case AssetKind::None:
            case AssetKind::Other:
                break;
        }
        return ICON_LC_FILE;
    }

}  // namespace BECore
