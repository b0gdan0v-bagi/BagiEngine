#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ITutorialHost;
    class Scene;
    struct TutorialTarget;

    /**
     * @brief Where the thing @p target points at is on the screen, in render output pixels of the pass that drew @p scene last; empty while it is not there (`Tutorial/CLAUDE.md`, "Targets")
     *
     * The rect has an area and may reach past the output. @p host answers a rect the game names. @p scratch is a buffer of the caller: with one that is kept, a call a frame allocates nothing.
     * Nothing is interned.
     */
    [[nodiscard]] Optional<Rect> FindTutorialTargetRect(Scene& scene, const TutorialTarget& target, ITutorialHost& host, String& scratch);

}  // namespace BECore
