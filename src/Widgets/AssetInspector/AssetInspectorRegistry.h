#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/AssetInspector/AssetInspector.h>

namespace BECore {

    /// Makes the inspector of a window that opens; never answers null
    using AssetInspectorFactory = MoveOnlyFunction<UniquePtr<IAssetInspector>(const AssetInspectorContext&)>;

    /// A type of inspector: which files it takes and how one is made
    struct AssetInspectorType {
        PoolString id;
        AssetKind kind = AssetKind::None;  ///< the files of this kind; `None` for a type of a suffix
        String suffix;                     ///< or the files whose name ends so, ASCII case ignored
        AssetInspectorFactory create;
    };

    /**
     * @brief Which inspector the window of an asset gets
     *
     * A type takes an `AssetKind` or a file name suffix such as `.deck.json`. The editor uses `GetInstance()`; a test makes its own. The order of a
     * lookup and how a game registers a kind of its own: `Widgets/AssetInspector/CLAUDE.md`. Main thread only, and safe from a static initializer.
     */
    class AssetInspectorRegistry : public Singleton<AssetInspectorRegistry> {
    public:
        AssetInspectorRegistry() = default;

        /// The type of the files of @p kind; it replaces an earlier registration for the kind
        void RegisterKind(PoolString id, AssetKind kind, AssetInspectorFactory create);

        /// The type of the files whose name ends in @p suffix; it replaces an earlier registration for the suffix. An extension of @p suffix that the
        /// asset catalog does not list is listed from now on
        void RegisterSuffix(PoolString id, StringView suffix, AssetInspectorFactory create);

        /// The type of the file @p path of @p kind, or null: no inspector takes it. The pointer holds until the next registration
        [[nodiscard]] AssetInspectorType* Find(StringView path, AssetKind kind);

    private:
        Vector<AssetInspectorType> _registered;
        Vector<AssetInspectorType> _builtIn;
        bool _builtInAdded = false;
    };

}  // namespace BECore
