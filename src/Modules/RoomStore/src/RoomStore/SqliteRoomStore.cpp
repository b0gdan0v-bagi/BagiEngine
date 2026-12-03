#include "SqliteRoomStore.h"

#if BE_ROOMSTORE_SQLITE

#include <BECore/Utils/ScopeGuard.h>
#include <RoomStore/RoomRecordStep.h>
#include <sqlite3.h>

namespace BECore {

    namespace {

        /// The schema this build writes and the newest it reads
        constexpr int64_t kSchemaVersion = 1;

        /// How long a call waits for another connection to the file (an operator's deletion beside a running server) before it fails
        constexpr int kBusyTimeoutMs = 5000;

        /// Names the operation and SQLite's code, and nothing of sqlite3_errmsg, which may quote what the database holds
        std::unexpected<ControlError> Unavailable(StringView operation, int code) {
            return std::unexpected(MakeControlError(RoomStoreErrors::kStorageUnavailable, Format("sqlite: {} failed: {} ({})", operation, sqlite3_errstr(code), code)));
        }

        int Execute(sqlite3* db, const char* sql) {
            return sqlite3_exec(db, sql, nullptr, nullptr, nullptr);
        }

        /// One prepared statement; values reach it only through Bind(), never as text of the SQL. A failure of preparing or binding is what Step() answers
        class Statement {
        public:
            Statement(sqlite3* db, const char* sql) : _code(sqlite3_prepare_v2(db, sql, -1, &_statement, nullptr)) {}
            ~Statement() {
                sqlite3_finalize(_statement);
            }

            Statement(const Statement&) = delete;
            Statement& operator=(const Statement&) = delete;

            Statement& Bind(int index, StringView text) {
                if (_code == SQLITE_OK) {
                    // a null pointer would bind NULL, and an empty view may hold one
                    const char* bytes = text.empty() ? "" : text.data();
                    _code = sqlite3_bind_text(_statement, index, bytes, static_cast<int>(text.size()), SQLITE_TRANSIENT);
                }
                return *this;
            }

            Statement& Bind(int index, Optional<int64_t> number) {
                if (_code == SQLITE_OK) {
                    _code = number ? sqlite3_bind_int64(_statement, index, *number) : sqlite3_bind_null(_statement, index);
                }
                return *this;
            }

            /// SQLITE_ROW, SQLITE_DONE or the code of what failed
            [[nodiscard]] int Step() {
                return _code == SQLITE_OK ? sqlite3_step(_statement) : _code;
            }

            [[nodiscard]] String Text(int column) const {
                const auto* bytes = reinterpret_cast<const char*>(sqlite3_column_text(_statement, column));
                return bytes ? String(bytes, static_cast<size_t>(sqlite3_column_bytes(_statement, column))) : String();
            }

            [[nodiscard]] Optional<int64_t> Number(int column) const {
                if (sqlite3_column_type(_statement, column) == SQLITE_NULL) {
                    return std::nullopt;
                }
                return sqlite3_column_int64(_statement, column);
            }

        private:
            sqlite3_stmt* _statement = nullptr;
            int _code = SQLITE_OK;
        };

        /// Rolled back unless Commit() succeeded. IMMEDIATE takes the write lock at the start: what is read inside cannot change before it is written,
        /// and a second writer waits here instead of failing at its commit
        class Transaction {
        public:
            explicit Transaction(sqlite3* db) : _db(db), _beginCode(Execute(db, "BEGIN IMMEDIATE")), _open(_beginCode == SQLITE_OK) {}
            ~Transaction() {
                if (_open) {
                    Execute(_db, "ROLLBACK");
                }
            }

            Transaction(const Transaction&) = delete;
            Transaction& operator=(const Transaction&) = delete;

            [[nodiscard]] int GetBeginCode() const {
                return _beginCode;
            }

            [[nodiscard]] int Commit() {
                const int code = Execute(_db, "COMMIT");
                _open = code != SQLITE_OK;
                return code;
            }

        private:
            sqlite3* _db;
            int _beginCode;
            bool _open;
        };

        /// Makes the tables in an empty database and refuses one of a newer schema, whose rows this build might misread
        std::expected<void, ControlError> PrepareSchema(sqlite3* db) {
            Transaction transaction(db);
            if (transaction.GetBeginCode() != SQLITE_OK) {
                return Unavailable("begin", transaction.GetBeginCode());
            }
            if (const int code = Execute(db, "CREATE TABLE IF NOT EXISTS bagi_room_schema(version INTEGER NOT NULL)"); code != SQLITE_OK) {
                return Unavailable("create the schema table", code);
            }
            Optional<int64_t> version;
            {
                Statement read(db, "SELECT MAX(version) FROM bagi_room_schema");
                if (const int code = read.Step(); code != SQLITE_ROW) {
                    return Unavailable("read the schema version", code);
                }
                version = read.Number(0);
            }
            if (version && *version > kSchemaVersion) {
                return std::unexpected(MakeControlError(RoomStoreErrors::kStorageUnavailable, Format("sqlite: the database has the schema version {}, newer than this build reads", *version)));
            }
            if (!version) {
                const int code = Execute(db, "CREATE TABLE bagi_room_matches(match_id TEXT NOT NULL PRIMARY KEY, game TEXT NOT NULL, applied_at INTEGER NOT NULL);"
                                             "CREATE TABLE bagi_room_records(game TEXT NOT NULL, account TEXT NOT NULL, data TEXT NOT NULL, number INTEGER, updated_at INTEGER NOT NULL,"
                                             " PRIMARY KEY(game, account));"
                                             "CREATE INDEX bagi_room_records_account ON bagi_room_records(account)");
                if (code != SQLITE_OK) {
                    return Unavailable("create the tables", code);
                }
                Statement write(db, "INSERT INTO bagi_room_schema(version) VALUES(?1)");
                if (const int written = write.Bind(1, kSchemaVersion).Step(); written != SQLITE_DONE) {
                    return Unavailable("write the schema version", written);
                }
            }
            if (const int code = transaction.Commit(); code != SQLITE_OK) {
                return Unavailable("commit the schema", code);
            }
            return {};
        }

        std::expected<SeatedRecord, ControlError> SelectRecord(sqlite3* db, StringView game, StringView account) {
            Statement select(db, "SELECT data, number FROM bagi_room_records WHERE game = ?1 AND account = ?2");
            const int code = select.Bind(1, game).Bind(2, account).Step();
            if (code == SQLITE_DONE) {
                return SeatedRecord{};
            }
            if (code != SQLITE_ROW) {
                return Unavailable("read a record", code);
            }
            return SeatedRecord{select.Text(0), select.Number(1)};
        }

        std::expected<void, ControlError> StoreRecord(sqlite3* db, StringView game, StringView account, const SeatedRecord& record) {
            if (IsEmptyRecord(record)) {
                Statement remove(db, "DELETE FROM bagi_room_records WHERE game = ?1 AND account = ?2");
                if (const int code = remove.Bind(1, game).Bind(2, account).Step(); code != SQLITE_DONE) {
                    return Unavailable("remove a record", code);
                }
                return {};
            }
            Statement replace(db, "INSERT OR REPLACE INTO bagi_room_records(game, account, data, number, updated_at) VALUES(?1, ?2, ?3, ?4, CAST(strftime('%s', 'now') AS INTEGER))");
            if (const int code = replace.Bind(1, game).Bind(2, account).Bind(3, record.data).Bind(4, record.number).Step(); code != SQLITE_DONE) {
                return Unavailable("write a record", code);
            }
            return {};
        }

        std::expected<Vector<RoomAccountRecord>, ControlError> ApplyInTransaction(sqlite3* db, StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) {
            Transaction transaction(db);
            if (transaction.GetBeginCode() != SQLITE_OK) {
                return Unavailable("begin", transaction.GetBeginCode());
            }
            bool applied = false;
            {
                Statement find(db, "SELECT 1 FROM bagi_room_matches WHERE match_id = ?1");
                const int code = find.Bind(1, match.id).Step();
                if (code != SQLITE_ROW && code != SQLITE_DONE) {
                    return Unavailable("look a match up", code);
                }
                applied = code == SQLITE_ROW;
            }
            Vector<SeatedRecord> records(match.seats.size());
            for (size_t seat = 0; seat < match.seats.size(); ++seat) {
                if (match.seats[seat].account.empty()) {
                    continue;
                }
                auto record = SelectRecord(db, game, match.seats[seat].account);
                if (!record) {
                    return std::unexpected(std::move(record.error()));
                }
                records[seat] = std::move(*record);
            }
            if (applied) {
                return TakeAccountRecords(match, records);
            }
            if (auto ran = RunRecordRule(match, rule, records); !ran) {
                return std::unexpected(std::move(ran.error()));
            }
            for (size_t seat = 0; seat < match.seats.size(); ++seat) {
                if (match.seats[seat].account.empty()) {
                    continue;
                }
                if (auto stored = StoreRecord(db, game, match.seats[seat].account, records[seat]); !stored) {
                    return std::unexpected(std::move(stored.error()));
                }
            }
            {
                Statement mark(db, "INSERT INTO bagi_room_matches(match_id, game, applied_at) VALUES(?1, ?2, CAST(strftime('%s', 'now') AS INTEGER))");
                if (const int code = mark.Bind(1, match.id).Bind(2, game).Step(); code != SQLITE_DONE) {
                    return Unavailable("mark a match", code);
                }
            }
            if (const int code = transaction.Commit(); code != SQLITE_OK) {
                return Unavailable("commit a match", code);
            }
            return TakeAccountRecords(match, records);
        }

    }  // namespace

    SqliteRoomStore::SqliteRoomStore(String path) : _path(std::move(path)) {}

    SqliteRoomStore::~SqliteRoomStore() {
        Close();
    }

    std::expected<void, ControlError> SqliteRoomStore::Open() {
        if (_db) {
            return {};
        }
        sqlite3* db = nullptr;
        const int opened = sqlite3_open_v2(_path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
        // a failed open hands out a handle too; closing a null one does nothing
        ScopeGuard closeUnlessKept([&db] { sqlite3_close(db); });
        if (opened != SQLITE_OK) {
            return Unavailable("open", opened);
        }
        sqlite3_extended_result_codes(db, 1);
        sqlite3_busy_timeout(db, kBusyTimeoutMs);
        // WAL lets another process read while a match is written; FULL syncs at every commit, so what was reported as stored stays
        if (const int code = Execute(db, "PRAGMA journal_mode = WAL; PRAGMA synchronous = FULL"); code != SQLITE_OK) {
            return Unavailable("set the journal up", code);
        }
        if (auto prepared = PrepareSchema(db); !prepared) {
            return prepared;
        }
        _db = std::exchange(db, nullptr);
        return {};
    }

    void SqliteRoomStore::Close() {
        sqlite3_close(_db);
        _db = nullptr;
    }

    template <typename TOperation>
    auto SqliteRoomStore::OnConnection(TOperation&& operation) -> decltype(operation()) {
        if (auto opened = Open(); !opened) {
            return std::unexpected(std::move(opened.error()));
        }
        auto result = operation();
        if (!result && result.error().code == RoomStoreErrors::kStorageUnavailable) {
            Close();
        }
        return result;
    }

    std::expected<Vector<RoomAccountRecord>, ControlError> SqliteRoomStore::ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) {
        return OnConnection([&] { return ApplyInTransaction(_db, game, match, rule); });
    }

    std::expected<SeatedRecord, ControlError> SqliteRoomStore::ReadRecord(StringView game, StringView account) {
        return OnConnection([&] { return SelectRecord(_db, game, account); });
    }

    std::expected<void, ControlError> SqliteRoomStore::DeleteAccount(StringView account) {
        return OnConnection([&]() -> std::expected<void, ControlError> {
            Statement remove(_db, "DELETE FROM bagi_room_records WHERE account = ?1");
            if (const int code = remove.Bind(1, account).Step(); code != SQLITE_DONE) {
                return Unavailable("delete an account", code);
            }
            return {};
        });
    }

}  // namespace BECore

#endif  // BE_ROOMSTORE_SQLITE
