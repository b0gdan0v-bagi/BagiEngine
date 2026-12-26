#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>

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

    /**
     * @brief The registration of the sprite detail; it is unregistered when the handle ends
     *
     * Move-only. A detail registered again replaces the first, whose handle then unregisters nothing.
     */
    class SpriteDetailHandle {
    public:
        SpriteDetailHandle() = default;
        ~SpriteDetailHandle();

        SpriteDetailHandle(const SpriteDetailHandle&) = delete;
        SpriteDetailHandle& operator=(const SpriteDetailHandle&) = delete;
        SpriteDetailHandle(SpriteDetailHandle&& other) noexcept;
        SpriteDetailHandle& operator=(SpriteDetailHandle&& other) noexcept;

        /// Unregisters now (a no-op for an empty handle or one that a later registration replaced)
        void Reset();

    private:
        friend class SpriteDetailRegistry;
        explicit SpriteDetailHandle(uint64_t token) : _token(token) {}

        uint64_t _token = 0;
    };

    /// The one sprite detail of the editor. Main thread only, so it takes no lock
    class SpriteDetailRegistry : public Singleton<SpriteDetailRegistry> {
    public:
        SpriteDetailRegistry() = default;

        /// Makes @p detail the one inspectors find; it must outlive the handle
        [[nodiscard]] SpriteDetailHandle Register(ISpriteDetail& detail);

        /// The registered detail, or null
        [[nodiscard]] ISpriteDetail* Get() const {
            return _detail;
        }

    private:
        friend class SpriteDetailHandle;

        void Unregister(uint64_t token);

        ISpriteDetail* _detail = nullptr;
        uint64_t _token = 0;
        uint64_t _nextToken = 1;
    };

    /// `DrawSprites` of the registered detail; false with nothing drawn when there is none. Its widgets have the same ids under every file, so a
    /// section a person opened stays open when another picture is chosen
    bool DrawSpriteDetail(PoolString picture);
    void FocusSpriteDetail();
    void HideSpriteDetail();

}  // namespace BECore
