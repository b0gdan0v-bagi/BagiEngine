#pragma once

#include <Widgets/EditorLayout/EditorPanelRegistry.h>

namespace BECore::Tests {

    /// A registered editor panel that only remembers whether it is open
    class FakeEditorPanel : public IEditorPanel {
    public:
        FakeEditorPanel() = default;
        explicit FakeEditorPanel(bool open) : isOpen(open) {}

        [[nodiscard]] bool IsOpen() const override {
            return isOpen;
        }

        void SetOpen(bool open) override {
            isOpen = open;
        }

        bool isOpen = false;
    };

}  // namespace BECore::Tests
