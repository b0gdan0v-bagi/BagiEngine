#pragma once

#include <RoomStore/IRoomStore.h>

struct sqlite3;

namespace BECore {

    /**
     * @brief The store in one SQLite file, for development and tests (RoomStore/CLAUDE.md, "SQLite").
     *
     * Defined only in a build with `BE_ROOMSTORE_SQLITE`: make one through MakeRoomStore(), which every build has. A call that cannot use the file
     * closes the connection, so the next one opens it anew.
     */
    class SqliteRoomStore : public IRoomStore {
    public:
        /// The database file at @p path (UTF-8), made when absent. Nothing is opened yet
        explicit SqliteRoomStore(String path);
        ~SqliteRoomStore() override;

        SqliteRoomStore(const SqliteRoomStore&) = delete;
        SqliteRoomStore& operator=(const SqliteRoomStore&) = delete;

        std::expected<void, ControlError> Open() override;
        std::expected<Vector<RoomAccountRecord>, ControlError> ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) override;
        std::expected<SeatedRecord, ControlError> ReadRecord(StringView game, StringView account) override;
        std::expected<void, ControlError> DeleteAccount(StringView account) override;

    private:
        void Close();
        /// Runs @p operation on the open connection and drops the connection when the storage failed it
        template <typename TOperation>
        auto OnConnection(TOperation&& operation) -> decltype(operation());

        String _path;
        /// Not null exactly while the connection is open and the schema is in place
        sqlite3* _db = nullptr;
    };

}  // namespace BECore
