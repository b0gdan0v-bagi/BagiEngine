#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class Context;

    /// What a game gives the tutorial it runs (`Tutorial/CLAUDE.md`)
    class ITutorialHost {
    public:
        virtual ~ITutorialHost() = default;

        /**
         * @brief The objects the conditions read, in a context built over the `context` of the runner's library; null when nothing can be read now
         *
         * Asked at each use and not kept. It only answers: it must not call back into the runner that asks.
         */
        [[nodiscard]] virtual const Context* GetTutorialContext() = 0;

        /// Whether the game can make the situation @p name: a tutorial with a step that names one it cannot is not started. It only answers, as the context getter does
        [[nodiscard]] virtual bool HasTutorialSituation(PoolString /*name*/) const {
            return false;
        }

        /**
         * @brief Makes the situation a step asks for, once when the step begins to wait; false when it could not, which ends the run unfinished
         *
         * It may emit events, and it may call `Skip` or `Stop` of the runner that asks: the answer is then ignored. @p argument is the text of the step, valid as long as the library.
         */
        [[nodiscard]] virtual bool PrepareTutorialSituation(PoolString /*name*/, StringView /*argument*/) {
            return false;
        }

        /**
         * @brief Where the thing a step calls @p name, in its `target` or its `keepClear`, is now, in scene units of the scene the tutorial is shown in; empty while it is not on screen
         *
         * It only answers, as the context getter does, and allocates nothing: it may be asked every frame.
         */
        [[nodiscard]] virtual Optional<Rect> GetTutorialRect(PoolString /*name*/) {
            return {};
        }
    };

}  // namespace BECore
