#pragma once

#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore::Tests {

    /// Every editor command emitted while it lives, in order
    class EditorCommandRecorder : public SubscriptionHolder {
    public:
        EditorCommandRecorder() {
            Subscribe<EditorCommandEvent, &EditorCommandRecorder::OnCommand>(this);
        }

        [[nodiscard]] Vector<PoolString> Ids() const {
            Vector<PoolString> ids;
            for (const EditorCommandEvent& command : recorded) {
                ids.push_back(command.commandId);
            }
            return ids;
        }

        [[nodiscard]] size_t Count(PoolString id) const {
            size_t count = 0;
            for (const EditorCommandEvent& command : recorded) {
                count += command.commandId == id ? 1 : 0;
            }
            return count;
        }

        Vector<EditorCommandEvent> recorded;

    private:
        void OnCommand(const EditorCommandEvent& event) {
            recorded.push_back(event);
        }
    };

}  // namespace BECore::Tests
