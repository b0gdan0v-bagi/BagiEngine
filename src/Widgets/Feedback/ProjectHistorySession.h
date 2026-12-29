#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/FileSystem/ProjectHistory.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlService;
    class FileSystem;

    namespace ProjectHistoryErrors {
        inline constexpr StringView kNoHistory = "no_history";
        inline constexpr StringView kUnknownPoint = "unknown_point";
        inline constexpr StringView kUnsavedChanges = "unsaved_changes";
        /// A Play or an attached program: a restore cannot run now
        inline constexpr StringView kRestoreBlocked = "restore_blocked";
        inline constexpr StringView kRestoreFailed = "restore_failed";
    }  // namespace ProjectHistoryErrors

    /**
     * @brief The restore points of the open project in the running editor: when they are made, and the way back
     *
     * A point is made at Connect(), around every call of a control client that acts (with the client as its author) and after a person's save,
     * which is any write of the project that no such call made (FileSystem::GetProjectWriteCount()).
     */
    class ProjectHistorySession : public Singleton<ProjectHistorySession> {
    public:
        ProjectHistorySession() = default;

        /**
         * @brief Keeps the history of the project folder of @p files, with a first point now, and watches the acting calls of @p service
         *
         * With no project folder, or with a content overlay, the history is off and GetOffReason() says why. @p service and @p files have to
         * live until Reset().
         */
        void Connect(ControlService& service, const FileSystem& files, ProjectHistoryLimits limits = {});

        void Reset();

        /// Once a frame: the point after a person's save, which waits until every file of the save is written and no acting call is under way
        void Update();

        /// Null while off
        [[nodiscard]] const ProjectHistory* FindHistory() const {
            return _history ? &*_history : nullptr;
        }

        [[nodiscard]] StringView GetOffReason() const {
            return _offReason;
        }

        /// Moves whenever the points may differ from what they were, for a view to read them again
        [[nodiscard]] uint64_t Revision() const {
            return _revision;
        }

        /**
         * @brief Why the last capture made no point, or what its point lacks, as one line; empty when it kept everything and while off
         *
         * A warning toast says it once, when the trouble starts.
         */
        [[nodiscard]] StringView GetCaptureProblem() const {
            return _captureProblem;
        }

        /**
         * @brief The first reason a Restore() would be refused now, of those that can be told on every frame; empty when none of them holds
         *
         * Allocates nothing. Unsaved documents other than the scene are told only by FindRestoreRefusal().
         */
        [[nodiscard]] StringView FindRestoreBlock() const;

        /// Why Restore() would be refused now
        [[nodiscard]] Optional<ControlError> FindRestoreRefusal() const;

        /**
         * @brief Makes a point of the files as they are now, before a call writes over one: of the client whose call runs, since what differs from
         * the newest point is what its own code wrote
         *
         * Nothing while off. Outside a call the point has @p label, unless a save waits for its point. FindHistory() then tells what it holds.
         *
         * @return the error of a point that could not be made
         */
        std::expected<void, String> KeepNow(StringView label);

        /**
         * @brief KeepNow(), then an error unless the newest point holds the file @p file as it is now: before a change of the person that has no
         * other way back
         *
         * Success while off, and for a file outside the project folder.
         */
        [[nodiscard]] std::expected<void, String> KeepFile(StringView label, const Path& file);

        /// What Restore() of all of @p point would do to the files as they are now, which first become a point when they are not one
        [[nodiscard]] std::expected<ProjectRestore, ControlError> PreviewRestore(uint64_t point);

        /**
         * @brief ProjectHistory::Restore() under the running editor, which then takes the files in (ProjectRestoreFollow.h)
         *
         * Refused during a Play, with an open edit group, unsaved documents or an attached program, so that no Save writes the undone state back.
         * Content older than this editor writes is migrated; a point it cannot read, or whose scene file gives no scene, is undone again and refused. Not to be called while a scene
         * updates or draws. Run from a call of a control client, by whatever way it came, it is that client's: the points it makes have it as their
         * author and the files it writes or deletes are reported as its touches. A person's own restore has neither.
         */
        [[nodiscard]] std::expected<ProjectRestore, ControlError> Restore(uint64_t point, Span<const String> paths);

    private:
        struct RestoreBlock {
            StringView code;
            StringView message;
        };

        /// Nothing while off; the one way the session makes a point, so that a failure is never silent
        std::expected<Optional<uint64_t>, String> Capture(StringView author, StringView label);
        /// After a capture, those of Restore() included, that made or checked a point
        void NoteLeftOut();
        void SetCaptureProblem(String problem);
        /// Takes what no call of a client has made a point of
        void CaptureOutsideChanges();
        /// A write of the project that no point has taken yet
        [[nodiscard]] bool HasUnseenWrite() const;
        void TakeWritesAsSeen();
        /// Nothing while neither the editor's state nor the scene forbids a restore
        [[nodiscard]] Optional<RestoreBlock> FindStateBlock() const;
        /// Puts the files back to point @p before, from where the refused restore of @p point started
        std::expected<ProjectRestore, String> UndoRestore(uint64_t point, uint64_t before, StringView author);

        ControlService* _service = nullptr;
        const FileSystem* _files = nullptr;
        Optional<ProjectHistory> _history;
        Path _folder;
        String _offReason{"The editor is not running"};
        String _captureProblem;
        uint64_t _revision = 1;
        uint32_t _actingCalls = 0;
        uint64_t _writesSeen = 0;
    };

}  // namespace BECore
