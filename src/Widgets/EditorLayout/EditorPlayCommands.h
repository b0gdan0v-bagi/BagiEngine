#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorPlayModel.h>

namespace BECore {

    /// The model of the engine as it is now
    [[nodiscard]] EditorPlayModel ReadEditorPlayModel();

    /**
     * @brief Does what a `game.*` command asks of the engine, if its button can be pressed in the engine's state of this moment
     *
     * `game.play` requests a Play while editing and a Stop while playing (PlaySession does it at the safe point of the frame); `game.pause` pauses or
     * resumes, but never lifts the pause of a manual clock; `game.step` asks for one frame; `game.timeScale` sets the speed to the number @p argument reads
     * as and does nothing when that is none or out of the range of Time.
     *
     * @return false for another command
     */
    bool RunEditorPlayCommand(PoolString id, StringView argument);

}  // namespace BECore
