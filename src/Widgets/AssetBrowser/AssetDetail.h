#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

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

    /**
     * @brief The registration of a detail view; it is unregistered when the handle ends
     *
     * Move-only. A view registered again replaces the first, whose handle then unregisters nothing.
     */
    class AssetDetailViewHandle {
    public:
        AssetDetailViewHandle() = default;
        ~AssetDetailViewHandle();

        AssetDetailViewHandle(const AssetDetailViewHandle&) = delete;
        AssetDetailViewHandle& operator=(const AssetDetailViewHandle&) = delete;
        AssetDetailViewHandle(AssetDetailViewHandle&& other) noexcept;
        AssetDetailViewHandle& operator=(AssetDetailViewHandle&& other) noexcept;

        /// Unregisters now (a no-op for an empty handle or one that a later registration replaced)
        void Reset();

    private:
        friend class AssetDetailViewRegistry;
        explicit AssetDetailViewHandle(uint64_t token) : _token(token) {}

        uint64_t _token = 0;
    };

    /// The one detail view of the editor. Main thread only, so it takes no lock
    class AssetDetailViewRegistry : public Singleton<AssetDetailViewRegistry> {
    public:
        AssetDetailViewRegistry() = default;

        /// Makes @p view the one panels find; it must outlive the handle
        [[nodiscard]] AssetDetailViewHandle Register(IAssetDetailView& view);

        /// The registered view, or null
        [[nodiscard]] IAssetDetailView* Get() const {
            return _view;
        }

    private:
        friend class AssetDetailViewHandle;

        void Unregister(uint64_t token);

        IAssetDetailView* _view = nullptr;
        uint64_t _token = 0;
        uint64_t _nextToken = 1;
    };

}  // namespace BECore
