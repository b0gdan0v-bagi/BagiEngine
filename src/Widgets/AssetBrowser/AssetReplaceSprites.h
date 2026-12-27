#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>

namespace BECore {

    class TextureLibrary;

    /// A picture of `assets/` written over an earlier one
    struct ReplacedPicture {
        PoolString path;              ///< virtual
        Optional<ImageSize> oldSize;  ///< none: the old file did not read as a picture
        ImageSize size;
    };

    /// What the library did about a replaced picture
    struct ReplacedSprites {
        bool savedLibrary = false;
        Vector<PoolString> atlases;  ///< the atlas pictures written again
        Vector<String> warnings;
    };

    /**
     * @brief Brings the sprites cut from a replaced picture up to it: an entry of the whole old picture takes the new size, and the group of a sprite
     * packed from it is packed again, as an accept does. An entry of a part of the picture keeps its rect and is named in a warning
     *
     * The picture is written already, so nothing here refuses: what fails is a warning.
     */
    [[nodiscard]] ReplacedSprites UpdateSpritesOfReplaced(TextureLibrary& library, const ReplacedPicture& picture, const AtlasIo& io, FunctionRef<bool()> save);

}  // namespace BECore
