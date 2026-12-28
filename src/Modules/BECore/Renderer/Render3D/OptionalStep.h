#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

namespace BECore {

    /// A part of the picture that may be switched off, or that the device may refuse: the picture is then drawn without it, and a refusal is one
    /// warning for a run of frames in which it lasts
    class OptionalStep {
    public:
        /**
         * @brief Makes the step when @p wanted
         *
         * Off, @p release runs and a later refusal warns anew. Refused by @p prepare, @p release runs too, and @p what with the error is warned
         * unless this run of refusals already was. @p release lets go of what is made for a picture, not of the pipelines: a step switched on
         * again must not compile them in the middle of a run.
         *
         * @return IsActive()
         */
        bool Prepare(bool wanted, FunctionRef<std::expected<void, String>()> prepare, FunctionRef<void()> release, StringView what);

        /// Inactive, with what was warned staying said: for letting go of a step's targets outside Prepare()
        void Deactivate() {
            _active = false;
        }

        /// As new: the next refusal warns again
        void Reset() {
            *this = {};
        }

        /// Whether the last Prepare() made the step
        [[nodiscard]] bool IsActive() const {
            return _active;
        }

    private:
        bool _active = false;
        bool _warned = false;
    };

}  // namespace BECore
