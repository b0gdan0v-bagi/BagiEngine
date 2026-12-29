#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/Hardware/HardwareText.h>

namespace BECore::Tests {

    /// The label and the segments of @p text on one line; empty when nothing is shown
    [[nodiscard]] inline String HardwareLineText(const HardwareText& text) {
        String line;
        if (!text.visible) {
            return line;
        }
        line = text.label;
        for (size_t i = 0; i < text.segmentCount; ++i) {
            line += ' ';
            line += text.segments[i].text;
        }
        return line;
    }

}  // namespace BECore::Tests
