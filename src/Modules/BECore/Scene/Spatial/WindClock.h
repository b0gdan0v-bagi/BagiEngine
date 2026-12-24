#pragma once

#include <BECore/Time/FrameDemand.h>

namespace BECore {

    /// The time of the wind of a scene: the app's, which stands while decorative loops are held (`Time/CLAUDE.md`, "Pacing")
    class WindClock {
    public:
        /// The wind's time at the app's time @p now. Asks @p demand for the next frame, as a decorative loop, when @p moves (the wind bends
        /// something drawn) and the time went on since the call before
        double Advance(double now, bool moves, FrameDemand& demand);

        /// Without a wind no time is kept
        void Reset() {
            _time.reset();
        }

    private:
        Optional<double> _time;
    };

}  // namespace BECore
