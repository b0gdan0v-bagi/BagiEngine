#pragma once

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
    };

}  // namespace BECore
