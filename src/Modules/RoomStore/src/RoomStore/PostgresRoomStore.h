#pragma once

#include <RoomStore/IRoomStore.h>
#include <utility>

namespace BECore {

    /// One connection of a PostgresRoomStore, with libpq behind it
    class PostgresLink;

    /**
     * @brief The store in a Postgres database, for production (RoomStore/CLAUDE.md, "Postgres").
     *
     * Defined only in a build with `BE_ROOMSTORE_POSTGRES`: make one through MakeRoomStore(), which every build has. Every call is bounded by a time
     * limit of its own, so a database that stops answering fails the call instead of holding its caller. A call that cannot use the database drops the
     * connection, so the next one connects anew.
     */
    class PostgresRoomStore : public IRoomStore {
    public:
        /// @p url is one that CanReadUrl() takes. Nothing is connected yet
        explicit PostgresRoomStore(String url);
        ~PostgresRoomStore() override;

        PostgresRoomStore(const PostgresRoomStore&) = delete;
        PostgresRoomStore& operator=(const PostgresRoomStore&) = delete;

        /// Whether libpq can read @p url: its form and the names of its parameters; nothing is connected
        [[nodiscard]] static bool CanReadUrl(const String& url);

        std::expected<void, ControlError> Open() override;
        std::expected<Vector<RoomAccountRecord>, ControlError> ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) override;
        std::expected<SeatedRecord, ControlError> ReadRecord(StringView game, StringView account) override;
        std::expected<void, ControlError> DeleteAccount(StringView account) override;

    private:
        /// Runs @p operation on the connection within the time limit of a call, and drops the connection when the storage failed it
        template <typename TOperation>
        auto OnConnection(TOperation&& operation) -> decltype(operation(std::declval<PostgresLink&>()));

        String _url;
        /// Not null exactly while connected with the schema in place
        UniquePtr<PostgresLink> _link;
    };

}  // namespace BECore
