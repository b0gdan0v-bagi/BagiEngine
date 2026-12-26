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
    class SceneNode;
    class TextureLibrary;
    struct SpriteEntry;

    /// Whether @p sprite uses the picture @p path: it is drawn from it, or is packed into an atlas and unpacks back onto it
    [[nodiscard]] bool IsSpriteOfTexture(const SpriteEntry& sprite, PoolString path);

    /**
     * @brief Calls @p visit for every sprite of @p library that uses the picture @p path, in the library's order
     *
     * @p packed is false and @p rect its own for a sprite drawn from the picture, true and the one of its source for a packed one. Allocates nothing.
     */
    void ForEachSpriteOfTexture(const TextureLibrary& library, PoolString path, FunctionRef<void(const SpriteEntry& sprite, const Rect& rect, bool packed)> visit);

    /**
     * @brief The inspector of a picture: the picture itself, its size and the sprites of the sprite library that use it
     *
     * In the detail of a file the sprites are edited here (`SpriteDetail.h`), and a window lists them in a table. The sprites are read from the
     * live library in each frame, so an edit that is not saved shows too. The detail also lists the nodes of the active scene that draw the picture
     * (`PictureUsers.h`); a click on one asks the scene editor to select it and leaves the panels as they are.
     * A picture that an import would take as a height map has a button that imports it as one.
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
        void OnFocusGained() override;
        void OnHidden() override;

    private:
        void ReadFile();
        void DrawHeightMapButton();
        void MakeHeightMap();
        static void DrawPicture(const ITexture& texture);
        void DrawSpriteTable() const;
        void DrawSceneUsers();

        PoolString _path;
        bool _detail;
        const FileSystem& _fileSystem;
        AssetInspectorHost& _host;
        String _heightMapNote;  // what the last Make height map did
        bool _isHeightMapPicture = false;
        bool _isHeightMapRefused = false;
        SpriteTextureCache _textures;  // the one handle of the picture, loaded at the first draw
        String _fileSize;              // empty: the size cannot be read
        Vector<SceneNode*> _users;     // of the frame being drawn only: a node may be gone by the next
    };

}  // namespace BECore
