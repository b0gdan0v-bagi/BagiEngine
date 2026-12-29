#pragma once

#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore::Tests {

    /// The texts of the Warning toasts asked for while it lives
    class WarningToastRecorder : public SubscriptionHolder {
    public:
        WarningToastRecorder() {
            Subscribe<EditorToastEvent, &WarningToastRecorder::OnToast>(this);
        }

        Vector<String> warnings;

    private:
        void OnToast(const EditorToastEvent& event) {
            if (event.level == ToastLevel::Warning) {
                warnings.push_back(event.text);
            }
        }
    };

}  // namespace BECore::Tests
