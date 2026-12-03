#include "MakeRoomStore.h"

#if BE_ROOMSTORE_POSTGRES
#include <RoomStore/PostgresRoomStore.h>
#endif
#if BE_ROOMSTORE_SQLITE
#include <RoomStore/SqliteRoomStore.h>
#endif

namespace BECore {

    namespace {

        constexpr StringView kSqliteScheme = "sqlite:";
        constexpr StringView kPostgresScheme = "postgres://";
        constexpr StringView kPostgresqlScheme = "postgresql://";

        std::unexpected<ControlError> Refused(StringView why) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, String(why)));
        }

    }  // namespace

    std::expected<UniquePtr<IRoomStore>, ControlError> MakeRoomStore(StringView url) {
        if (url.starts_with(kSqliteScheme)) {
            const StringView path = url.substr(kSqliteScheme.size());
            // SQLite would take an empty name for a temporary database, which keeps nothing
            if (path.empty()) {
                return Refused("`sqlite:` needs the path of the database file");
            }
#if BE_ROOMSTORE_SQLITE
            return UniquePtr<IRoomStore>(MakeUnique<SqliteRoomStore>(String(path)));
#else
            return Refused("this build has no SQLite backend");
#endif
        }
        if (url.starts_with(kPostgresScheme) || url.starts_with(kPostgresqlScheme)) {
#if BE_ROOMSTORE_POSTGRES
            String text(url);
            if (!PostgresRoomStore::CanReadUrl(text)) {
                return Refused("the Postgres URL cannot be read");
            }
            return UniquePtr<IRoomStore>(MakeUnique<PostgresRoomStore>(std::move(text)));
#else
            return Refused("this build has no Postgres backend");
#endif
        }
        return Refused("the database has to be `sqlite:<path>`, `postgres://...` or `postgresql://...`");
    }

    StringView GetRoomStoreKind(StringView url) {
        if (url.starts_with(kSqliteScheme)) {
            return "sqlite";
        }
        return url.starts_with(kPostgresScheme) || url.starts_with(kPostgresqlScheme) ? StringView("postgres") : StringView();
    }

}  // namespace BECore
