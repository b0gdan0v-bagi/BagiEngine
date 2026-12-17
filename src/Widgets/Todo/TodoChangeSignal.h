#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    /// The least time between two looks at the signal file: one `stat` per this many seconds is the cost of a panel that is open
    inline constexpr double kTodoSignalCheckSeconds = 2.0;

    /// Where the signal file is, from the value of an environment variable by name (empty is unset): `$TODO_CHANGED_FILE` (a leading `~/` is the
    /// home folder), else `<home>/.claude/todo/changed.json`, the home from `$HOME`, then `$USERPROFILE`; empty when there is no home. The
    /// store's tools touch this file after each change they make (`tools/todo/CLAUDE.md`, "Settings"), so a changed time says "ask the store now"
    [[nodiscard]] Path ResolveTodoChangedPath(FunctionRef<StringView(StringView)> variable);

    /// The signal file from the process environment (`ResolveTodoChangedPath` over `$TODO_CHANGED_FILE`, `$HOME`, `$USERPROFILE`)
    [[nodiscard]] Path ResolveTodoChangedFile();

    /// The clock of the Todo models: seconds on the steady clock, any origin. A test sets its own through `SetClock`
    [[nodiscard]] double TodoSteadySeconds();

    /**
     * @brief Tells that the signal file's modification time moved since it was last looked at.
     *
     * Pure state over one `stat`: the caller owns the clock (seconds, any origin) and decides what a change is for. The first look only
     * records the time, so opening a panel is no change. A missing file is no change; one that appears later is. A look allocates nothing
     * (GetFileInfo reads the path where it stands), so a settled frame stays free of allocations.
     */
    class TodoChangeSignal {
    public:
        /// Forgets what was seen: the next look only records. An empty path never signals
        void SetPath(Path path);

        /// True once for each change; looks at the file at most once per kTodoSignalCheckSeconds
        [[nodiscard]] bool Check(double now);

    private:
        Path _path;
        Optional<int64_t> _seen;
        double _lastLook = 0.0;
        bool _looked = false;
    };

}  // namespace BECore
