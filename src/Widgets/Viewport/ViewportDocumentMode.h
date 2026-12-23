#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <Widgets/AppDocuments/IAppDocument.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <Widgets/Viewport/ViewportToolSession.h>
#include <cstddef>
#include <imgui.h>

namespace BECore {

    class IRenderer;
    class Scene;
    struct ViewportFrame;

    /// What the Viewport knows of the pointer this frame, for the document's tool
    struct ViewportDocumentPointer {
        const ViewportFrame* frame = nullptr;
        Vec2 targetSize;
        const Scene* scene = nullptr;  ///< the active scene
        bool hovered = false;          ///< the pointer is over the image and nothing covers it
        bool active = false;           ///< the image's hit area is held
        bool allowPress = false;       ///< the Edit target owns the pointer and no camera pan has it
        size_t fingerCount = 0;
    };

    /**
     * @brief The Viewport while it belongs to an app's document: one with a tool is open and the effective input mode is Edit
     *
     * The tool then gets the pointer, is offered the wheel and draws in the pass, and the Viewport's focus makes the document the undo target.
     */
    class ViewportDocumentMode {
    public:
        /// Before anything of the pointer or the focus: what holds now. Leaving the mode, or another document, cancels the press
        void Refresh(ViewportInputMode inputMode);

        [[nodiscard]] bool IsInForce() const {
            return static_cast<bool>(_document);
        }

        /// One frame of the pointer of ImGui over the image; `Esc` cancels a press, and a new press makes the document the undo target
        void Step(const ViewportDocumentPointer& pointer);

        /// This frame's wheel turn, offered to the tool while @p pointer is over the image and `allowPress` holds; true when the tool took it
        [[nodiscard]] bool OfferWheel(const ViewportDocumentPointer& pointer);

        /// The Viewport drops its local input: the press is cancelled and the mode is out of force until the next Refresh
        void Cancel();

        /// Makes the document the undo target; false out of force
        bool FocusUndoTarget();

        /// The tool's drawing, inside the pass of the Viewport; asks for the next frame when the tool needs one. Nothing out of force
        void Draw(IRenderer& renderer, const Scene* scene);

        /**
         * @brief The badge with the document's name and its Close button, in the bottom-left corner of the image
         *
         * Call it before the image's hit area is submitted, so that a press on the button is the button's, and EndBadge() after everything that
         * is drawn over the image, so that the badge is on top. Nothing out of force.
         * @return true when Close was clicked
         */
        [[nodiscard]] bool BeginBadge(const ImVec2& imageMin, const ImVec2& imageMax);
        void EndBadge();

    private:
        IntrusivePtr<IAppDocument> _document;  // held while in force: its tool lives only as long as it does
        ViewportToolSession _session;          // after the document: it points at the tool
        ImDrawListSplitter _layers;
        bool _layered = false;
    };

}  // namespace BECore
