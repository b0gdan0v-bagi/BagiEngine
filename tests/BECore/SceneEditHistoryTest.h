#pragma once

#include <BECore/UI/UIComponent.h>

namespace BECore::Tests {

    /// A UI component with a list of values, which no component of the engine has
    class HistoryListPart : public UIComponent {
        BE_CLASS(HistoryListPart)
    public:
        HistoryListPart() = default;
        ~HistoryListPart() override = default;

        BE_REFLECT_FIELD Vector<int32_t> marks;
    };

}  // namespace BECore::Tests
