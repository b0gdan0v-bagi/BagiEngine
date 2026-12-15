#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoContext.h>

namespace BECore {

    class LogHistory;

    /// The active game's name; empty with none
    [[nodiscard]] PoolString CurrentTodoGame();

    /// The active scene's name; empty with none
    [[nodiscard]] PoolString CurrentTodoScene();

    /**
     * @brief The one place that gathers the context of a new entry: the Todo tab's form and the control method `editor_context` both read it here, so what an agent attaches is what the form shows
     *
     * What the editor holds (the asset the Asset Browser selected, the log history seam) is set by the owner; the rest is read at each call: the selection, the scene, the
     * game, the last viewport capture, the log tail, and the engine's branch and commit, which a checkout switch moves. Nothing selected, no Scene Editor and no log are
     * an empty text, never an error. Main thread only.
     */
    class TodoContextSource {
    public:
        void SetAsset(String path);

        [[nodiscard]] const String& GetAsset() const {
            return _asset;
        }

        /// Reads this history instead of the one of the logger's sink (a test); it must outlive the source
        void SetHistory(LogHistory* history);

        /// The history the log tail is read from; null when the editor keeps none
        [[nodiscard]] LogHistory* GetHistory() const;

        /// Reads the selection of the Scene Editor (which copies): not for a settled frame
        [[nodiscard]] TodoContextInput Gather() const;

        /// `BuildTodoContext(Gather())`
        [[nodiscard]] String GatherJson() const;

    private:
        String _asset;
        LogHistory* _history = nullptr;
    };

}  // namespace BECore
