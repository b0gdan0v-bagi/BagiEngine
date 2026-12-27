#include "ViewportCapture.h"

#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <CoreSDL/SDLScreenshot.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_time.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <cstdlib>

namespace BECore {

    namespace {

        constexpr StringView kPicturesFolderName = "Bagi Captures";
        constexpr StringView kEditorFolderName = "captures";
        constexpr uint32_t kFirstClashNumber = 2;  // after the first file of a second, which carries no number
        constexpr size_t kBytesPerPixel = 4;
        constexpr size_t kAlphaOffset = 3;
        constexpr uint8_t kOpaque = 255;

        ViewportCaptureRecord& LastCapture() {
            static ViewportCaptureRecord record;
            return record;
        }

        Path& PicturesOverride() {
            static Path directory;
            return directory;
        }

        Path PicturesDirectory() {
            if (!PicturesOverride().Empty()) {
                return PicturesOverride();
            }
            const char* const pictures = SDL_GetUserFolder(SDL_FOLDER_PICTURES);
            return pictures != nullptr ? Path(pictures) : Path();
        }

        std::expected<Path, String> WriteCapture(PixelBuffer& image) {
            const Path directory = ViewportCaptureDirectory();
            if (directory.Empty()) {
                return std::unexpected(String("there is no folder to save into"));
            }
            SDL_Time now = 0;
            SDL_DateTime local{};
            if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &local, true)) {
                return std::unexpected("no local time: {}"_format(SDL_GetError()));
            }
            MakeCaptureOpaque(image);
            const std::expected<PngImage, String> png = EncodePng(image, 0);
            if (!png) {
                return std::unexpected(png.error());
            }
            Path file = FreeViewportCapturePath(directory, local);
            if (const auto written = WriteFileAtomically(file, Span<const uint8_t>{png->bytes.data(), png->bytes.size()}); !written) {
                return std::unexpected(written.error());
            }
            return file;
        }

    }  // namespace

    void MakeCaptureOpaque(PixelBuffer& image) {
        for (size_t alpha = kAlphaOffset; alpha < image.rgba.size(); alpha += kBytesPerPixel) {
            image.rgba[alpha] = kOpaque;
        }
    }

    bool ViewportCaptureSlot::Request(CaptureCallback onImage, RefuseFn onRefused, Optional<ViewportShot> shot) {
        if (IsWaiting()) {
            return false;
        }
        _onImage = std::move(onImage);
        _onRefused = std::move(onRefused);
        _shot = std::move(shot);
        return true;
    }

    CaptureCallback ViewportCaptureSlot::Take() {
        _onRefused = {};
        _shot.reset();
        return std::exchange(_onImage, {});
    }

    void ViewportCaptureSlot::Refuse(StringView reason) {
        if (!IsWaiting()) {
            return;
        }
        _onImage = {};
        _shot.reset();
        // Moved out first: the owner's answer may ask for a new capture
        const RefuseFn onRefused = std::exchange(_onRefused, {});
        if (onRefused) {
            onRefused(reason);
        }
    }

    Path ViewportCaptureDirectory() {
        const char* const overridden = std::getenv(kEditorDirectoryEnvironmentVariable);
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        if ((overridden == nullptr || overridden[0] == '\0') && window && !window->IsUnattended()) {
            if (const Path pictures = PicturesDirectory(); !pictures.Empty()) {
                return pictures / kPicturesFolderName;
            }
        }
        const Path editor = EditorUserDirectory();
        return editor.Empty() ? Path() : editor / kEditorFolderName;
    }

    Path FreeViewportCapturePath(const Path& directory, const SDL_DateTime& time) {
        const String stem = "viewport-{:04}{:02}{:02}-{:02}{:02}{:02}"_format(time.year, time.month, time.day, time.hour, time.minute, time.second);
        Path file = directory / "{}.png"_format(stem);
        for (uint32_t number = kFirstClashNumber; GetFileInfo(file); ++number) {
            file = directory / "{}-{}.png"_format(stem, number);
        }
        return file;
    }

    void SaveViewportCapture(CaptureResult result) {
        const std::expected<Path, String> saved = result ? WriteCapture(*result) : std::unexpected(result.error());
        if (!saved) {
            LOG_ERROR("Viewport image not saved: {}", saved.error());
            EditorToastEvent::Emit(ToastLevel::Error, "No image saved: {}"_format(saved.error()));
            return;
        }
        ViewportCaptureRecord& last = LastCapture();
        last.path = *saved;
        ++last.serial;
        LOG_INFO("Viewport image saved: {}", saved->View());
        // A toast is one line cut at its end, so the name goes before the folder
        EditorToastEvent::Emit(ToastLevel::Success, "{} saved in {}"_format(PathFilename(saved->View()), PathParent(saved->View())));
    }

    const ViewportCaptureRecord& GetLastViewportCapture() {
        return LastCapture();
    }

    void ResetLastViewportCapture() {
        LastCapture() = ViewportCaptureRecord{};
    }

    void SetViewportCapturePicturesDirectory(Path directory) {
        PicturesOverride() = std::move(directory);
    }

}  // namespace BECore
