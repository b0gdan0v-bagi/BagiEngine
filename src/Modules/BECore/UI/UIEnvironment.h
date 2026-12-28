#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UILayoutContext.h>
#include <BECore/UI/UISettings.h>

namespace BECore {

    class IMainWindow;

    /**
     * @brief What the UI reads from the outside world: the settings and the window metrics, as a layout context. `CoreManager::GetUIEnvironment()`.
     *
     * MakeContext() puts the window's pixel density, display scale and safe area together with the output size. The editor viewport is
     * not the window, so it overrides the safe area (SetSafeAreaOverride) around the scene draw: the whole target, or a simulated notch;
     * and the pixel density (SetPixelDensityOverride): its target has one pixel per ImGui unit whatever the window's density is.
     */
    class UIEnvironment {
    public:
        /// Reads `config/UIConfig.xml` (the defaults when it is missing)
        void Initialize();

        [[nodiscard]] const UISettings& GetSettings() const {
            return _settings;
        }
        void SetSettings(const UISettings& settings);

        /// Changes the accessibility scale at run time (kept inside UISettings's range); canvases lay out again on the next draw
        void SetUserScale(float scale);

        /// The safe area in output pixels that replaces the window's, or nothing to ask the window again
        void SetSafeAreaOverride(Optional<Rect> safeArea) {
            _safeAreaOverride = safeArea;
        }
        [[deprecated("unused by the engine, removed in the next major release")]] [[nodiscard]] const Optional<Rect>& GetSafeAreaOverride() const {
            return _safeAreaOverride;
        }

        /// The pixel density (output pixels per window unit) that replaces the window's, or nothing to ask the window again; a value that is not positive is ignored
        void SetPixelDensityOverride(Optional<float> density) {
            _pixelDensityOverride = density;
        }
        [[nodiscard]] const Optional<float>& GetPixelDensityOverride() const {
            return _pixelDensityOverride;
        }

        /// Replaces the answer of IsTouchDevice(), or nothing to decide again: the editor viewport previews a device
        void SetTouchDeviceOverride(Optional<bool> touch) {
            _touchDeviceOverride = touch;
        }

        /// A finger has touched the window, which makes any machine a touch device from then on
        void SetFingerSeen(bool seen) {
            _fingerSeen = seen;
        }

        /// The override, else whether a finger has touched the window or @p window says the machine is a touch one
        [[nodiscard]] bool IsTouchDevice(const IMainWindow* window) const;

        /// Moves when a named state of an element was turned on or off (`UIElement::SetState`): a canvas compares its states only then
        [[nodiscard]] uint64_t GetStateRevision() const {
            return _stateRevision;
        }
        void NoteStatesChanged() {
            ++_stateRevision;
        }

        /// Output pixels per window unit of what is drawn into: the override, else the density of @p window, else 1
        [[nodiscard]] float GetPixelDensity(const IMainWindow* window) const;

        /**
         * @param window the window whose metrics apply, or null for the neutral ones (density 1, display scale 1, the whole output is safe)
         * @param outputWidth,outputHeight the size in pixels of what is being drawn into
         * @return the context without the scene fields (sceneViewWidth, sceneViewHeight, worldBox): the canvas adds those
         */
        [[nodiscard]] UILayoutContext MakeContext(const IMainWindow* window, float outputWidth, float outputHeight) const;

    private:
        UISettings _settings;
        Optional<Rect> _safeAreaOverride;
        Optional<float> _pixelDensityOverride;
        Optional<bool> _touchDeviceOverride;
        bool _fingerSeen = false;
        uint64_t _stateRevision = 0;
    };

}  // namespace BECore
