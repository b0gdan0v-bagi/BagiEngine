#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <RoomStore/IRoomStore.h>
#include <expected>

namespace BECore {

    /**
     * @brief The store that a database URL names: `sqlite:<path>`, a file that is made when absent, or a `postgres://` or `postgresql://` URL as libpq
     * reads it. Nothing is opened (IRoomStore::Open).
     *
     * @return `invalid_params` for another scheme, an empty path, a Postgres URL that libpq cannot read or a backend this build lacks. The message
     * never quotes the URL: it may hold a password.
     */
    [[nodiscard]] std::expected<UniquePtr<IRoomStore>, ControlError> MakeRoomStore(StringView url);

    /// The backend the scheme of @p url names, `sqlite` or `postgres`, empty for another: what a log may say of a database
    [[nodiscard]] StringView GetRoomStoreKind(StringView url);

}  // namespace BECore
