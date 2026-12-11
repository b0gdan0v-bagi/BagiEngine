#include "ImGuiSoftKeyboard.h"

#include <cmath>
#include <imgui.h>

namespace BECore {

    TextInputRequest TextInputRequestOf(const ImGuiPlatformImeData& data, Vec2 origin) {
        return TextInputRequest{Rect(data.InputPos.x - origin.x, data.InputPos.y - origin.y, kImeCaretWidthUnits, data.InputLineHeight), false};
    }

    SoftKeyboardAction DecideTextInput(bool previousWantsText, bool wantsText, bool gameFieldHasFocus, bool requestChanged) {
        if (wantsText) {
            if (!previousWantsText) {
                return SoftKeyboardAction::Start;
            }
            return requestChanged ? SoftKeyboardAction::Move : SoftKeyboardAction::None;
        }
        if (previousWantsText && !gameFieldHasFocus) {
            return SoftKeyboardAction::Stop;
        }
        return SoftKeyboardAction::None;
    }

    float KeyboardInsetUnits(float canvasBottomCss, float visibleBottomCss, float canvasWidthCss, float windowWidthUnits) {
        if (!std::isfinite(canvasBottomCss) || !std::isfinite(visibleBottomCss) || !std::isfinite(canvasWidthCss) || !std::isfinite(windowWidthUnits)) {
            return 0.0f;
        }
        if (canvasWidthCss <= 0.0f || windowWidthUnits <= 0.0f) {
            return 0.0f;
        }
        const float coveredCss = canvasBottomCss - visibleBottomCss;
        return coveredCss > 0.0f ? coveredCss * (windowWidthUnits / canvasWidthCss) : 0.0f;
    }

    float ScrollToKeepVisible(float fieldTop, float fieldBottom, float windowTop, float windowBottom, float margin) {
        if (!std::isfinite(fieldTop) || !std::isfinite(fieldBottom) || !std::isfinite(windowTop) || !std::isfinite(windowBottom) || !std::isfinite(margin)) {
            return 0.0f;
        }
        const float roomTop = windowTop + margin;
        const float roomBottom = windowBottom - margin;
        // A field that does not fit keeps its top edge: the first line is where the caret starts
        if (fieldBottom - fieldTop >= roomBottom - roomTop || fieldTop < roomTop) {
            return fieldTop - roomTop;
        }
        return fieldBottom > roomBottom ? fieldBottom - roomBottom : 0.0f;
    }

}  // namespace BECore
