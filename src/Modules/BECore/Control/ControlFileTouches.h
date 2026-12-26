#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class ControlService;

    /// Whether an undo can take a change of a file back: `PastUndo` is a file made or deleted, which no history holds
    CORE_ENUM(ControlFileChange, uint8_t, Edited, PastUndo)

    /// The last change of a content file by a client of the control API
    struct ControlFileTouch {
        uint64_t sequence = 0;  ///< from 1, never reused
        String path;            ///< virtual, such as `config/GameConfig.xml`; may hold client data: never interned, never a format string
        IntrusivePtr<ControlClient> client;
        bool pastUndo = false;  ///< the file was made or deleted since the person last settled it
        bool settled = false;   ///< the person has decided on it (Settle); the next report clears it
    };

    /**
     * @brief Which content files the clients of the control API changed, the last kCapacity of them, each once.
     *
     * ControlService records into it (ControlService::ReportFileTouch). A file changed again moves to the newest place, so that many changes of one file
     * push no other out. Main thread only.
     */
    class ControlFileTouches {
    public:
        static constexpr size_t kCapacity = 64;

        ControlFileTouches() {
            _touches.reserve(kCapacity);
        }

        [[nodiscard]] size_t Size() const {
            return _touches.size();
        }

        /// @p index 0 is the file changed longest ago; below Size(). The reference is good until the next report is recorded
        [[nodiscard]] const ControlFileTouch& At(size_t index) const {
            return _touches[index];
        }

        /// Moves with every report and every Settle() that found its touch; never 0, so a reader that keeps 0 has read nothing
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

        void Record(PassKey<ControlService>, ControlClient& client, StringView path, ControlFileChange change);

        /// Marks the touch of @p sequence as decided by the person; false when no touch holds it, the file having been changed again
        bool Settle(uint64_t sequence);

    private:
        Vector<ControlFileTouch> _touches;
        uint64_t _nextSequence = 1;
        uint64_t _version = 1;
    };

}  // namespace BECore
