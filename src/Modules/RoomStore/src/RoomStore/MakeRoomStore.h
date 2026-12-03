#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <RoomStore/IRoomStore.h>
#include <expected>

namespace BECore {

    /**
     * @brief The store that a database URL names: `sqlite:<path>`, a file that is made when absent. `postgres://` and `postgresql://` are known and no
     * build has that backend yet. Nothing is opened (IRoomStore::Open).
     *
     * @return `invalid_params` for another scheme, an empty path or a backend this build lacks. The message never quotes the URL: it may hold a password.
     */
    [[nodiscard]] std::expected<UniquePtr<IRoomStore>, ControlError> MakeRoomStore(StringView url);

}  // namespace BECore
