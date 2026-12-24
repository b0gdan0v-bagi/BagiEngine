#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorPlayModel.h>

namespace BECore {

    /// The model of the engine as it is now
    [[nodiscard]] EditorPlayModel ReadEditorPlayModel();

    /**
     * @brief Does what a `play.*` command asks of the engine, if its button can be pressed in the engine's state of this moment
     *
     * `play.play` requests a Play while editing and a Stop while playing (PlaySession does it at the safe point of the frame); `play.pause` pauses or
     * resumes, but never lifts the pause of a manual clock; `play.step` asks for one frame; `play.timeScale` sets the speed to the number @p argument reads
     * as and does nothing when that is none or out of the range of Time. `play.clearSaves` empties the script store, while editing and while playing.
     * A control client's `play.play` plays on the test values of the store and its `play.clearSaves` empties those alone (`Save/CLAUDE.md`).
     *
     * @return false for another command
     */
    bool RunEditorPlayCommand(PoolString id, StringView argument);

    /**
     * @brief Ahead of a switch of the run mode: a control client's switch from editing requests its Play on the test values
     *
     * The Play mode would otherwise start a Play by itself, on the person's values
     */
    void PlayOnTestValuesBeforeClientModeSwitch();

}  // namespace BECore
