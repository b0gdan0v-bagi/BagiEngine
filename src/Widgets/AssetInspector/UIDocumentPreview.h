#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIDrawList.h>
#include <cstdint>

namespace BECore {

    class IRenderer;

    /**
     * @brief The screen of a UI document drawn into a render target of its own, as a canvas with the default settings draws it
     *
     * The canvas is a `UICanvasLayout` alone, with no scene, component or input, so nothing of the screen reacts. It is laid out for a landscape or
     * portrait output of pixel density 1, with the `UIVars`, `UIStrings`, theme and user scale of the moment. It is shown settled: a transition that
     * a variant starts is over at once, whatever game time does.
     */
    class UIDocumentPreview {
    public:
        static constexpr uint32_t kLongSide = 1280;
        static constexpr uint32_t kShortSide = 720;

        explicit UIDocumentPreview(PoolString path);

        /// The next `Render` reads the document again
        void Reload();

        void SetPortrait(bool portrait) {
            _portrait = portrait;
        }
        [[nodiscard]] bool IsPortrait() const {
            return _portrait;
        }
        [[nodiscard]] uint32_t GetWidth() const {
            return _portrait ? kShortSide : kLongSide;
        }
        [[nodiscard]] uint32_t GetHeight() const {
            return _portrait ? kLongSide : kShortSide;
        }

        /**
         * @brief Reads the document if it is not read, lays the screen out and draws it into the preview's target
         *
         * The renderer's target is the back buffer afterwards, so call it before anything draws there; its view transform and opacity are put back.
         * A target of another shape or renderer is released here: call it before the frame names the target.
         * @return the target, or null: the document did not load, or the renderer made no target
         */
        const IRenderTarget* Render(IRenderer& renderer);

        /// Gives the target back, in a frame that has not named it
        void ReleaseTarget();

        /// Why the screen is missing or incomplete; empty when the document was read whole or is not read yet
        [[nodiscard]] StringView GetProblem() const {
            return _problem;
        }

        /// How many times the document was read
        [[nodiscard]] uint32_t GetReadCount() const {
            return _readCount;
        }

    private:
        struct Screen {
            UICanvasLayout layout;
            UIDrawList drawList;
            uint32_t listedRuns = 0;  // the layout runs of `layout` the list was made after
        };

        void Read();
        void Draw(IRenderer& renderer);

        PoolString _path;
        UniquePtr<Screen> _screen;  // null: not read, or it did not load
        IntrusivePtr<IRenderTarget> _target;
        StringView _problem;        // a literal
        uint64_t _rendererId = 0;   // of the renderer the target was asked of
        uint32_t _targetWidth = 0;  // the width the target was asked at; 0: none was asked, so a failure is not asked again in every frame
        uint32_t _readCount = 0;
        bool _portrait = false;
        bool _read = false;
    };

}  // namespace BECore
