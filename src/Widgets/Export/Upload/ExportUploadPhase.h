#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Export/Upload/ExportInputStamp.h>
#include <Widgets/Export/Upload/ExportSend.h>
#include <cstddef>

namespace BECore {

    class ExportLog;

    /// The state of the send of the Export window's packages: whether the run was to send, what goes or waits, and what became of it. The targets
    /// themselves are the window's, which also starts the process.
    class ExportUploadPhase {
    public:
        /// A new run: no error yet, and it is no send of its own; the held targets are dropped by `Release()`
        void BeginRun() {
            _error.clear();
            _alone = false;
        }

        /// What the run started with: the files its packages are made of and whether to send them
        void NoteRunStart(const ExportInputStamp& stamp, bool wanted) {
            _stamp = stamp;
            _wanted = wanted;
        }

        /// A send that is an operation of its own
        void BeginAlone() {
            _alone = true;
            _sentNew = false;
            _error.clear();
        }

        /// The operation that starts is no send
        void LeaveAlone() {
            _alone = false;
        }

        [[nodiscard]] bool IsWanted() const {
            return _wanted;
        }

        [[nodiscard]] bool IsAlone() const {
            return _alone;
        }

        /// Whether the last send brought a package the artifacts did not have
        [[nodiscard]] bool HasSentNew() const {
            return _sentNew;
        }

        /// Why the last send did not take everything; empty when it did
        [[nodiscard]] const String& GetError() const {
            return _error;
        }

        void SetError(String error) {
            _error = std::move(error);
        }

        /// Whether the saved files of @p project are not those the run started from
        [[nodiscard]] bool IsStale(const Path& project) const;

        /// Keeps @p targets for a send that waits for the person's word
        void Hold(Vector<size_t> targets) {
            _held = std::move(targets);
        }

        void Release() {
            _held.clear();
        }

        [[nodiscard]] bool HasHeld() const {
            return !_held.empty();
        }

        [[nodiscard]] Vector<size_t> TakeHeld() {
            return std::move(_held);
        }

        [[nodiscard]] ExportSend& Send() {
            return _send;
        }

        [[nodiscard]] const ExportSend& Send() const {
            return _send;
        }

        /// The outcome of the send, whose process ended with @p exitCode and the report @p report; its error and what was new are kept here
        [[nodiscard]] ExportSendOutcome ReadOutcome(int exitCode, StringView report, const ExportLog& log);

    private:
        ExportSend _send;
        String _error;
        /// The project's files when the run started
        ExportInputStamp _stamp;
        Vector<size_t> _held;
        bool _wanted = false;
        bool _alone = false;
        bool _sentNew = false;
    };

}  // namespace BECore
