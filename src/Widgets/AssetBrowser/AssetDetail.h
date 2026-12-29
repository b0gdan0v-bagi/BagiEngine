#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <Widgets/EditorLayout/SingleRegistry.h>

namespace BECore {

    /**
     * @brief Draws the inspector of one asset inside another panel's window
     *
     * The Asset Browser reaches it through `AssetDetailViewRegistry`, so it depends on no inspector; an editor may have none. Main thread only, inside
     * an ImGui frame. A window of the asset is asked for with `AssetOpenRequestEvent`.
     */
    class IAssetDetailView {
    public:
        virtual ~IAssetDetailView() = default;

        /// Draws the asset of the listed file @p path into the current window; called in every frame in which it shows. One asset at a time: another path
        /// gives back what was made for the last one
        virtual void DrawDetail(PoolString path, AssetKind kind) = 0;

        /// No asset is chosen any more: what was made for the last one is given back. May come every frame
        virtual void CloseDetail() = 0;
    };

    class AssetDetailViewRegistry;

    /// The registration of a detail view (RegistrationHandle in EditorLayout/SingleRegistry.h)
    using AssetDetailViewHandle = RegistrationHandle<AssetDetailViewRegistry>;

    /// The one detail view of the editor. Main thread only, so it takes no lock
    class AssetDetailViewRegistry : public SingleRegistry<AssetDetailViewRegistry, IAssetDetailView> {
    public:
        static constexpr StringView kReplacedWarning = "[AssetDetail] a view is registered again, the new one replaces the old one";

        AssetDetailViewRegistry() = default;
    };

}  // namespace BECore
