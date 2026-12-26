#pragma once

#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore::Tests {

    /// The texts of the Error toasts asked for while it lives
    class ErrorToastRecorder : public SubscriptionHolder {
    public:
        ErrorToastRecorder() {
            Subscribe<EditorToastEvent, &ErrorToastRecorder::OnToast>(this);
        }

        Vector<String> errors;

    private:
        void OnToast(const EditorToastEvent& event) {
            if (event.level == ToastLevel::Error) {
                errors.push_back(event.text);
            }
        }
    };

}  // namespace BECore::Tests
