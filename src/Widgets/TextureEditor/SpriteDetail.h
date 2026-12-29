#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/SingleRegistry.h>

namespace BECore {

    /**
     * @brief The sprites of one picture inside another panel's window: the list, the form of the chosen one and Save
     *
     * The sprite library's model is the one; an editor without its widget has none, and a picture then shows its sprites as a table. A file's
     * inspector reaches it through `SpriteDetailRegistry`. Main thread only, inside an ImGui frame.
     */
    class ISpriteDetail {
    public:
        /// The config of the asset that draws them, a `Bar`
        static constexpr StringView kBar = "SpriteLibraryPanel";

        virtual ~ISpriteDetail() = default;

        /// Draws the sprites of the picture @p picture (empty: the whole library) into the current window, at most once a frame; false with nothing drawn
        virtual bool DrawSprites(PoolString picture) = 0;

        /// The focus arrived at the window that draws them: the undo target is theirs
        virtual void FocusSprites() = 0;

        /// They do not show any more: the undo target is given back. May come every frame
        virtual void HideSprites() = 0;

        /// The virtual path of the file of the library; empty while there is none
        [[nodiscard]] virtual String GetLibraryFile() const = 0;
    };

    class SpriteDetailRegistry;

    /// The registration of the sprite detail (RegistrationHandle in EditorLayout/SingleRegistry.h)
    using SpriteDetailHandle = RegistrationHandle<SpriteDetailRegistry>;

    /// The one sprite detail of the editor. Main thread only, so it takes no lock
    class SpriteDetailRegistry : public SingleRegistry<SpriteDetailRegistry, ISpriteDetail> {
    public:
        static constexpr StringView kReplacedWarning = "[SpriteDetail] a detail is registered again, the new one replaces the old one";

        SpriteDetailRegistry() = default;
    };

    /// `DrawSprites` of the registered detail; false with nothing drawn when there is none. Its widgets have the same ids under every file, so a
    /// section a person opened stays open when another picture is chosen
    bool DrawSpriteDetail(PoolString picture);
    void FocusSpriteDetail();
    void HideSpriteDetail();

}  // namespace BECore
