#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <ostream>

namespace BECore::Tests {

    struct RecordedToast {
        ToastLevel level;
        String text;

        bool operator==(const RecordedToast&) const = default;
    };

    inline void PrintTo(const RecordedToast& toast, std::ostream* os) {
        const StringView level = EnumUtils<ToastLevel>::ToString(toast.level);
        os->write(level.data(), static_cast<std::streamsize>(level.size()));
        *os << " \"" << toast.text.c_str() << '"';
    }

    /// Every toast asked for while it lives, in order
    class ToastRecorder : public SubscriptionHolder {
    public:
        ToastRecorder() {
            Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
        }

        [[nodiscard]] Vector<String> Texts(ToastLevel level) const {
            Vector<String> texts;
            for (const RecordedToast& toast : recorded) {
                if (toast.level == level) {
                    texts.push_back(toast.text);
                }
            }
            return texts;
        }

        [[nodiscard]] size_t Count(ToastLevel level) const {
            return Texts(level).size();
        }

        Vector<RecordedToast> recorded;

    private:
        void OnToast(const EditorToastEvent& event) {
            recorded.push_back({event.level, event.text});
        }
    };

}  // namespace BECore::Tests
