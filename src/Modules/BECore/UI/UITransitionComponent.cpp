#include "UITransitionComponent.h"

#include <Generated/UITransitionComponent.gen.hpp>

namespace BECore {

    UITransitionSpec UITransitionComponent::MakeSpec() const {
        return UITransitionSpec::Of(fade, scaleFrom, slideX, slideY, duration, hideDuration, ease, inputDuringTransition);
    }

}  // namespace BECore
