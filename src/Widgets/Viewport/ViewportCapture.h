#pragma once

#include <BECore/File/Path.h>
#include <BECore/Renderer/IRenderer.h>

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

    /**
     * @brief The CaptureCallback of the viewport: writes the image into ViewportCaptureDirectory() and tells the outcome by a toast and the log.
     *
     * The file is opaque: the viewport shows the colours, and the alpha a target collects from blending would make them see-through.
     */
    void SaveViewportCapture(CaptureResult result);

    /// For tests: @p directory stands for the person's Pictures folder instead of SDL's answer; an empty one gives SDL's answer back
    void SetViewportCapturePicturesDirectory(Path directory);

}  // namespace BECore
