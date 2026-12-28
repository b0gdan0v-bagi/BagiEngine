#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief What one on-screen control remembers of the pointer it feeds into the input map, so that it releases only what it still holds.
     *
     * The control calls Begin() when it feeds the map through `InputMap::SetPointerAction` or `SetPointerAxis`, and End() or Release() when it lets go. After a release of all pointers the map has
     * dropped the hold already and the pointer number may be that of a new hold elsewhere, so then the map is not touched.
     */
    class InputPointerHold {
    public:
        /// Takes over the pointer @p which; an earlier one is forgotten, not released
        void Begin(uint32_t which);

        /// Release() for the held pointer only. True when something was held
        bool End(uint32_t which);

        /// True when something was held, whether or not the map still had it
        bool Release();

    private:
        Optional<uint32_t> _which;
        uint32_t _releaseCount = 0;  ///< of InputMap at Begin()
    };

}  // namespace BECore
