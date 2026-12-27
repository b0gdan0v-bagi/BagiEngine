#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UICanvasScaler.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IUIInputHandler;
    class Scene;
    class SceneNode;

    // What UICanvasComponent and RmlUiDocumentComponent share

    /// The scaler's params from the fields an owner reflects under these names. Each owner declares them itself: they are the attributes of its content
    template <typename TOwner>
    [[nodiscard]] UICanvasScaleParams MakeCanvasScaleParams(const TOwner& owner) {
        return {.space = owner._space,
                .scaleMode = owner._scaleMode,
                .referenceWidth = owner._referenceWidth,
                .referenceHeight = owner._referenceHeight,
                .match = owner._match,
                .minScale = owner._minScale,
                .maxScale = owner._maxScale,
                .useSafeArea = owner._useSafeArea,
                .extendToOutput = owner._extendToOutput};
    }

    /// Warns when `extendToOutput` is set on a space that ignores it, once until the combination goes away. @p warned is the owner's memory of that; @p component and @p kind name the owner in the
    /// text
    void WarnIgnoredExtendToOutput(const UICanvasScaleParams& params, bool& warned, StringView component, StringView kind);

    /// The layout context of a screen on this output: the environment's, the scene's view size and, for a World screen, the node's box. A removed component that
    /// somebody still holds has no scene or node (null) and gets neither
    [[nodiscard]] UILayoutContext MakeCanvasContext(const Scene* scene, const SceneNode* node, CanvasSpace space, float outputWidth, float outputHeight);

    /**
     * @brief The input side of a screen component: its place in UIInput's order and the buttons whose press it consumed, per pointer.
     *
     * A member of the handler it registers. The owner calls Unregister() first in its destructor, so that UIInput never reaches a handler that is coming apart.
     */
    class UICanvasInput {
    public:
        UICanvasInput() = default;
        ~UICanvasInput() {
            Unregister();
        }

        UICanvasInput(const UICanvasInput&) = delete;
        UICanvasInput& operator=(const UICanvasInput&) = delete;

        /// Registers the owner with UIInput at @p order (Scene::GetInputOrder())
        void Register(IUIInputHandler& handler, int order);

        /// Moves a registered owner to @p order when it differs. UIInput forgets the press it held for the owner (UIInput::Unregister); the taken buttons stay
        void Reorder(int order);

        void Unregister();

        /// The order the owner is registered at
        [[nodiscard]] int GetOrder() const {
            return _order;
        }

        static constexpr size_t kMaxPointers = 16;

        /// The owner consumed the press of @p button (an SDL button number) of the pointer @p which. A full table records nothing
        void TakeButton(uint32_t which, uint8_t button);
        /// Forgets one button of one pointer. @return true when it was taken
        bool ReleaseButton(uint32_t which, uint8_t button);
        /// A button of no named pointer: only the calls about any pointer see it
        [[deprecated("use TakeButton(which, button)")]] void TakeButton(uint8_t button) {
            _unnamedButtons |= ButtonBit(button);
        }
        /// Forgets one button of every pointer. @return true when it was taken
        [[deprecated("use ReleaseButton(which, button)")]] bool ReleaseButton(uint8_t button);
        /// Of every pointer
        void ForgetButtons() {
            _pointers.clear();
            _unnamedButtons = 0;
        }
        /// Of any pointer
        [[nodiscard]] bool HoldsButton(uint8_t button) const;
        /// Of any pointer
        [[nodiscard]] bool HoldsAnyButton() const {
            return !_pointers.empty() || _unnamedButtons != 0;
        }
        [[nodiscard]] bool HoldsAnyButton(uint32_t which) const;

    private:
        static constexpr uint32_t ButtonBit(uint8_t button) {
            return button < 32 ? 1u << button : 0u;
        }

        struct Pointer {
            uint32_t which = 0;
            uint32_t buttons = 0;  // bit per SDL button that went down on the owner and is not up yet; never 0 in the table
        };

        IUIInputHandler* _handler = nullptr;  // null while not registered
        int _order = 0;
        FixedVector<Pointer, kMaxPointers> _pointers;
        uint32_t _unnamedButtons = 0;  // of the calls that name no pointer
    };

}  // namespace BECore
