#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/TextureEditor/SpriteTextureCache.h>

namespace BECore {

    class FileSystem;
    class ITexture;
    class TextureLibrary;
    struct SpriteEntry;

    /**
     * @brief Calls @p visit for every sprite of @p library that uses the picture @p path, in the library's order
     *
     * A sprite uses it when it is drawn from it (@p packed false, @p rect its own), or is packed into an atlas and unpacks back onto it (@p packed
     * true, @p rect the one of its source). Allocates nothing.
     */
    void ForEachSpriteOfTexture(const TextureLibrary& library, PoolString path, FunctionRef<void(const SpriteEntry& sprite, const Rect& rect, bool packed)> visit);

    /**
     * @brief The window of a picture: the picture itself, its size and the sprites of the Sprite Library that use it
     *
     * The sprites are read from the live library in each frame, so an edit of the Sprite Library that is not saved shows too. A picture that an
     * import would take as a height map has a button that imports it as one.
     */
    class TextureAssetInspector final : public IAssetInspector {
    public:
        static constexpr auto kId = "textureInspector"_intern;

        explicit TextureAssetInspector(const AssetInspectorContext& context);
        ~TextureAssetInspector() override;
        TextureAssetInspector(const TextureAssetInspector&) = delete;
        TextureAssetInspector& operator=(const TextureAssetInspector&) = delete;

        void Draw() override;
        void OnFileChanged() override;

    private:
        void ReadFile();
        void DrawHeightMapButton();
        void MakeHeightMap();
        static void DrawPicture(const ITexture& texture);
        void DrawSprites() const;

        PoolString _path;
        const FileSystem& _fileSystem;
        AssetInspectorHost& _host;
        String _heightMapNote;  // what the last Make height map did
        bool _isHeightMapPicture = false;
        bool _isHeightMapRefused = false;
        SpriteTextureCache _textures;  // the one handle of the picture, loaded at the first draw
        String _fileSize;              // empty: the size cannot be read
    };

}  // namespace BECore
