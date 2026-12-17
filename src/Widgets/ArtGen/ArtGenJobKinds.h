#pragma once

#include <BECore/Control/ControlJobs.h>

namespace BECore {

    class ArtGenPanelModel;

    /// The names of the two kinds: the `jobKind` of the long rows `artgen.run` (`generate`) and `artgen.setup` (`install`, `start`), and the prefix of the job ids
    inline constexpr StringView kArtGenRunJobKind = "artgen.run";
    inline constexpr StringView kArtGenSetupJobKind = "artgen.setup";

    /**
     * @brief The job kind `artgen.run`: the run of the Generate tab, read by an agent through `job_status` (`.claude/rules/control-jobs-api.md`).
     *
     * A view over the session's run record, which outlives the panel. The operation is the id of the last ordinary run seen: the run of a set's job (`setName` set) is the
     * Set tab's, so it moves no serial here and is never running here. A separate class and not a base of the model, which is a reflected `BE_CLASS`.
     */
    class ArtGenRunJobKind final : public IControlJobKind {
    public:
        explicit ArtGenRunJobKind(ArtGenPanelModel& model) : _model(model) {}

        [[nodiscard]] uint64_t GetOperation() const override;
        [[nodiscard]] bool IsRunning() const override;
        void Read(ControlJobReading& reading) override;
        ControlJobLineWindow ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) override;
        void Cancel() override;

    private:
        ArtGenPanelModel& _model;
        mutable uint64_t _ordinaryRun = 0;  // the last ordinary run's id seen: a set job's run moves no serial
    };

    /**
     * @brief The job kind `artgen.setup`: the install or start of the generator, with the lines the service said.
     *
     * The session keeps only the last line of the service, so the kind notes each new one when it is read (the service polls every frame end, so a line that was
     * replaced within one frame is lost) and keeps a ring of them, numbered from 0 for ever.
     */
    class ArtGenSetupJobKind final : public IControlJobKind {
    public:
        explicit ArtGenSetupJobKind(ArtGenPanelModel& model) : _model(model) {}

        [[nodiscard]] uint64_t GetOperation() const override;
        [[nodiscard]] bool IsRunning() const override;
        void Read(ControlJobReading& reading) override;
        ControlJobLineWindow ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) override;
        void Cancel() override;

    private:
        /// Takes the session's last line into the ring when it is a new one of the action in work
        void NoteLine();

        ArtGenPanelModel& _model;
        Vector<String> _lines;      // the newest lines, `_next - _lines.size()` is the number of the first
        uint64_t _next = 0;         // one past the newest line, for ever
        uint64_t _actionFirst = 0;  // the number of the first line of the action seen last: an earlier action's lines are no part of it
        uint32_t _seenId = 0;
        String _lastLine;
    };

}  // namespace BECore
