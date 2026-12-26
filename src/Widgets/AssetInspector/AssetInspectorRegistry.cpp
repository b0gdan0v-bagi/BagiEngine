#include "AssetInspectorRegistry.h"

#include <BECore/File/Path.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetInspector/ConfigAssetInspector.h>
#include <Widgets/AssetInspector/FontAssetInspector.h>
#include <Widgets/AssetInspector/HeightMapAssetInspector.h>
#include <Widgets/AssetInspector/MaterialAssetInspector.h>
#include <Widgets/AssetInspector/ModelAssetInspector.h>
#include <Widgets/AssetInspector/NodeAssetInspector.h>
#include <Widgets/AssetInspector/SkeletonAssetInspector.h>
#include <Widgets/AssetInspector/SoundAssetInspector.h>
#include <Widgets/AssetInspector/TextureAssetInspector.h>
#include <Widgets/AssetInspector/UIDocumentAssetInspector.h>

namespace BECore {

    namespace {

        template <typename TInspector>
        AssetInspectorType MakeBuiltIn(AssetKind kind, StringView suffix) {
            return AssetInspectorType{TInspector::kId, kind, String(suffix), [](const AssetInspectorContext& context) -> UniquePtr<IAssetInspector> { return MakeUnique<TInspector>(context); }};
        }

        template <typename TInspector>
        void AddBuiltIn(Vector<AssetInspectorType>& types, AssetKind kind) {
            types.push_back(MakeBuiltIn<TInspector>(kind, {}));
        }

        /// Not `RegisterSuffix`: that lists the extension of the suffix in the Asset Browser, and `.xml` is listed already
        template <typename TInspector>
        void AddBuiltInSuffix(Vector<AssetInspectorType>& types, StringView suffix) {
            types.push_back(MakeBuiltIn<TInspector>(AssetKind::None, suffix));
        }

        /// The types of the editor itself. A function that the first lookup calls: a static initializer in a file nothing refers to is dropped by the linker
        void AddBuiltInInspectors(Vector<AssetInspectorType>& types) {
            AddBuiltIn<ConfigAssetInspector>(types, AssetKind::Config);
            AddBuiltIn<TextureAssetInspector>(types, AssetKind::Texture);
            AddBuiltIn<SoundAssetInspector>(types, AssetKind::Sound);
            AddBuiltIn<FontAssetInspector>(types, AssetKind::Font);
            AddBuiltIn<UIDocumentAssetInspector>(types, AssetKind::UiDocument);
            AddBuiltIn<ModelAssetInspector>(types, AssetKind::Model);
            AddBuiltIn<NodeAssetInspector>(types, AssetKind::Node);
            AddBuiltIn<HeightMapAssetInspector>(types, AssetKind::HeightMap);
            // Not `.skeleton.bin`: its extension `.bin` would put every binary file into the Asset Browser, and a binary skeleton is cooked from the xml
            AddBuiltInSuffix<SkeletonAssetInspector>(types, ".skeleton.xml");
            AddBuiltInSuffix<MaterialAssetInspector>(types, kMaterialFileSuffix);
        }

        bool TakesSameFiles(const AssetInspectorType& left, const AssetInspectorType& right) {
            return left.kind == right.kind && AsciiText::EqualsIgnoreCase(left.suffix, right.suffix);
        }

        void SetType(Vector<AssetInspectorType>& types, AssetInspectorType type) {
            const auto existing = eastl::find_if(types.begin(), types.end(), [&type](const AssetInspectorType& other) { return TakesSameFiles(other, type); });
            if (existing != types.end()) {
                *existing = std::move(type);
                return;
            }
            types.push_back(std::move(type));
        }

    }  // namespace

    void AssetInspectorRegistry::RegisterKind(PoolString id, AssetKind kind, AssetInspectorFactory create) {
        ASSERT(kind != AssetKind::None, "an inspector type of a kind needs a kind");
        SetType(_registered, AssetInspectorType{id, kind, String(), std::move(create)});
    }

    void AssetInspectorRegistry::RegisterSuffix(PoolString id, StringView suffix, AssetInspectorFactory create) {
        ASSERT(!suffix.empty(), "an inspector type of a suffix needs a suffix");
        if (const size_t dot = suffix.rfind('.'); dot != StringView::npos) {
            AddAssetExtension(suffix.substr(dot));
        }
        SetType(_registered, AssetInspectorType{id, AssetKind::None, String(suffix), std::move(create)});
    }

    AssetInspectorType* AssetInspectorRegistry::Find(StringView path, AssetKind kind) {
        if (!_builtInAdded) {
            _builtInAdded = true;
            AddBuiltInInspectors(_builtIn);
        }
        // The registered types come first, so of two that take the same files the registered one wins over the built-in
        Vector<AssetInspectorType>* const lists[] = {&_registered, &_builtIn};
        const StringView name = PathFilename(path);
        AssetInspectorType* longest = nullptr;
        for (Vector<AssetInspectorType>* const list : lists) {
            for (AssetInspectorType& type : *list) {
                const bool longer = longest == nullptr || type.suffix.size() > longest->suffix.size();
                if (!type.suffix.empty() && longer && AsciiText::EndsWithIgnoreCase(name, type.suffix)) {
                    longest = &type;
                }
            }
        }
        if (longest != nullptr) {
            return longest;
        }
        for (Vector<AssetInspectorType>* const list : lists) {
            for (AssetInspectorType& type : *list) {
                if (type.suffix.empty() && type.kind == kind) {
                    return &type;
                }
            }
        }
        return nullptr;
    }

}  // namespace BECore
