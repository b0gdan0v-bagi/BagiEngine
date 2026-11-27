#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UICanvasScaler.h>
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

    /// The layout context of a screen on this output: the environment's, the scene's view size and, for a World screen, the box of the node's TransformComponent. A removed component that
    /// somebody still holds has no scene or node (null) and gets neither
    [[nodiscard]] UILayoutContext MakeCanvasContext(const Scene* scene, const SceneNode* node, CanvasSpace space, float outputWidth, float outputHeight);

    /**
     * @brief The input side of a screen component: its place in UIInput's order and the buttons whose press it consumed.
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

        /// The owner consumed the press of @p button (an SDL button number)
        void TakeButton(uint8_t button) {
            _buttons |= ButtonBit(button);
        }
        /// Forgets one button. @return true when it was taken
        bool ReleaseButton(uint8_t button) {
            const bool taken = HoldsButton(button);
            _buttons &= ~ButtonBit(button);
            return taken;
        }
        void ForgetButtons() {
            _buttons = 0;
        }
        [[nodiscard]] bool HoldsButton(uint8_t button) const {
            return (_buttons & ButtonBit(button)) != 0;
        }
        [[nodiscard]] bool HoldsAnyButton() const {
            return _buttons != 0;
        }

    private:
        static constexpr uint32_t ButtonBit(uint8_t button) {
            return button < 32 ? 1u << button : 0u;
        }

        IUIInputHandler* _handler = nullptr;  // null while not registered
        int _order = 0;
        uint32_t _buttons = 0;  // bit per SDL button that went down on the owner and is not up yet
    };

}  // namespace BECore
