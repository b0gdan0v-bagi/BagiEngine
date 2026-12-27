#pragma once

#include <gtest/gtest.h>

namespace BECore::Tests {

    /**
     * @brief Whether this process has seen a graphics driver that its cases ask for again and again
     *
     * A driver that answered once and then says there is none has not left the machine, and a skip would hide what the other cases
     * of the process failed.
     */
    class DriverPresence {
    public:
        void MarkSeen() {
            _seen = true;
        }

        /// What to make of the answer "no driver": true while none was seen, so the case may skip; afterwards it fails the case
        [[nodiscard]] bool MayBeAbsent(const char* driver) const {
            if (_seen) {
                ADD_FAILURE() << "the " << driver << " driver was there earlier in this process and now says it is not";
            }
            return !_seen;
        }

    private:
        bool _seen = false;
    };

}  // namespace BECore::Tests
