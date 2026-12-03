#pragma once

#include <BECore/Utils/PassKey.h>

namespace BECore {

    class TutorialRunner;

    /**
     * @brief Where the tools of the control API find the tutorial of a game: the one runner attached to it (`CoreManager::GetTutorials()`)
     *
     * A runner attaches itself and leaves when it dies (`TutorialRunner::AttachTo`), so the hub never holds a dead one, and neither has to outlive the other. Main thread only.
     */
    class TutorialHub {
    public:
        TutorialHub() = default;
        ~TutorialHub();

        TutorialHub(const TutorialHub&) = delete;
        TutorialHub& operator=(const TutorialHub&) = delete;
        TutorialHub(TutorialHub&&) = delete;
        TutorialHub& operator=(TutorialHub&&) = delete;

        /// The attached runner, null with none
        [[nodiscard]] TutorialRunner* GetRunner() const {
            return _runner;
        }

        /// @p runner takes the place of the one attached, which is told
        void Hold(PassKey<TutorialRunner>, TutorialRunner& runner);

        /// The attached runner leaves
        void Release(PassKey<TutorialRunner>) {
            _runner = nullptr;
        }

    private:
        TutorialRunner* _runner = nullptr;
    };

}  // namespace BECore
