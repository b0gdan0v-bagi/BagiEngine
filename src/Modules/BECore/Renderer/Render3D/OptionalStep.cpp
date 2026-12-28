#include "OptionalStep.h"

namespace BECore {

    bool OptionalStep::Prepare(bool wanted, FunctionRef<std::expected<void, String>()> prepare, FunctionRef<void()> release, StringView what) {
        _active = false;
        if (!wanted) {
            release();
            _warned = false;
            return false;
        }
        const std::expected<void, String> prepared = prepare();
        if (prepared) {
            _active = true;
            _warned = false;
            return true;
        }
        release();
        if (!_warned) {
            _warned = true;
            LOG_WARNING("{}: {}", what, prepared.error());
        }
        return false;
    }

}  // namespace BECore
