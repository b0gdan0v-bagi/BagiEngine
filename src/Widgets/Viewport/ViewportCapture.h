#pragma once

#include <BECore/File/Path.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/Viewport/ViewportShot.h>

struct SDL_DateTime;

namespace BECore {

    // The viewport's image saved as a PNG file (command viewport.capture). No ImGui. Main thread only.

    /**
     * @brief The folder the next picture goes into, or an empty path when there is none.
     *
     * "Bagi Captures" under the person's Pictures folder, but only for a window a person sees with BAGI_EDITOR_DIR unset: the runs of
     * agents and tests must not write into the person's folders. Every other run, and a system that names no Pictures folder, gets
     * "captures" under EditorUserDirectory().
     */
    [[nodiscard]] Path ViewportCaptureDirectory();

    /// A name in @p directory that no file has: `viewport-YYYYMMDD-HHMMSS.png` of @p time, then with `-2`, `-3`, ... before the extension
    [[nodiscard]] Path FreeViewportCapturePath(const Path& directory, const SDL_DateTime& time);

    /// Sets the alpha of every pixel of @p image to 255: the viewport shows the colours, and the alpha a target collects from blending would make them see-through
    void MakeCaptureOpaque(PixelBuffer& image);

    /**
     * @brief The one capture the Viewport holds until its next scene pass takes it: the hotkey's, which saves a file, or a control call's
     *
     * The widget takes the request after the pass it draws (`Take`) and refuses what no pass served at the end of its `Update` (`Refuse`), so a request never survives an
     * `Update` and a picture is never taken later, when nobody expects it. Main thread only.
     */
    class ViewportCaptureSlot {
    public:
        /// Outlives the slot and says whether it is gone, for a call that asks it again some frames later
        struct Life : RefCounted {
            bool isGone = false;
        };

        ~ViewportCaptureSlot() {
            _life->isGone = true;
        }

        [[nodiscard]] const IntrusivePtr<Life>& GetLife() const {
            return _life;
        }

        /// Tells the owner of a request why it was dropped, without a picture
        using RefuseFn = MoveOnlyFunction<void(StringView reason)>;

        /// Holds @p onImage, which the renderer calls once with the target, and @p onRefused; false (nothing held) when a request waits already.
        /// With a @p shot the picture is drawn by DrawViewportShot() and not by the pass of the Viewport
        [[nodiscard]] bool Request(CaptureCallback onImage, RefuseFn onRefused, Optional<ViewportShot> shot = {});

        /// The shot of the held request; empty without one
        [[nodiscard]] const Optional<ViewportShot>& GetShot() const {
            return _shot;
        }

        [[nodiscard]] bool IsWaiting() const {
            return static_cast<bool>(_onImage);
        }

        /// The held request's callback, which the scene pass hands to the renderer; empty when none waits
        [[nodiscard]] CaptureCallback Take();

        /// Drops the held request and tells its owner @p reason; nothing when none waits
        void Refuse(StringView reason);

    private:
        CaptureCallback _onImage;
        RefuseFn _onRefused;
        Optional<ViewportShot> _shot;
        IntrusivePtr<Life> _life = New<Life>();
    };

    /**
     * @brief The CaptureCallback of the viewport: writes the image into ViewportCaptureDirectory() and tells the outcome by a toast and the log.
     *
     * The file is opaque: the viewport shows the colours, and the alpha a target collects from blending would make them see-through.
     */
    void SaveViewportCapture(CaptureResult result);

    /// The last PNG `SaveViewportCapture` wrote in this run
    struct ViewportCaptureRecord {
        Path path;            ///< empty before the first
        uint32_t serial = 0;  ///< 0 before the first; moves with every file written, so a reader can tell a new picture from the one it has
    };

    /// The last file `SaveViewportCapture` wrote: the Todo tab names its path in an entry's context. A failed save changes nothing.
    [[nodiscard]] const ViewportCaptureRecord& GetLastViewportCapture();

    /// For tests: forgets the last capture
    void ResetLastViewportCapture();

    /// For tests: @p directory stands for the person's Pictures folder instead of SDL's answer; an empty one gives SDL's answer back
    void SetViewportCapturePicturesDirectory(Path directory);

}  // namespace BECore
