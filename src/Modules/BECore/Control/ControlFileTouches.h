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

    /// What a client did to a file. `PastUndo` is a file made, rewritten or deleted, which no undo history holds. `Saved` wrote to disk what was changed before, by
    /// anyone: it takes no decision back, and by itself asks for none
    CORE_ENUM(ControlFileChange, uint8_t, Edited, PastUndo, Saved)

    /// The last change of a content file by a client of the control API
    struct ControlFileTouch {
        uint64_t sequence = 0;  ///< from 1, never reused
        String path;            ///< virtual, such as `config/GameConfig.xml`; may hold client data: never interned, never a format string
        IntrusivePtr<ControlClient> client;
        bool pastUndo = false;  ///< the file was made, rewritten or deleted since the person last settled it
        bool settled = false;   ///< nothing waits for a decision (Settle); the next report clears it
        /// Nothing but saves since it was last settled: whoever knows the histories settles it unless an undecided change of the file is in one
        bool savedOnly = false;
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

        /// Marks the touch of @p sequence as waiting for no decision; false when no touch holds it, the file having been changed again
        bool Settle(uint64_t sequence);

    private:
        Vector<ControlFileTouch> _touches;
        uint64_t _nextSequence = 1;
        uint64_t _version = 1;
    };

}  // namespace BECore
