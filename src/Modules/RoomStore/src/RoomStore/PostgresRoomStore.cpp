#include "PostgresRoomStore.h"

#if BE_ROOMSTORE_POSTGRES

#include <BECore/Utils/ScopeGuard.h>
#include <RoomStore/RoomRecordStep.h>
#include <cerrno>
#include <chrono>
#include <libpq-fe.h>
#include <poll.h>

// No message of libpq is passed on: that of a failed connection can quote the URL, that of a failed statement the values in it. An error names the
// operation and the SQLSTATE

namespace BECore {

    namespace {

        using Clock = std::chrono::steady_clock;

        /// The schema this build writes and the newest it reads
        constexpr int64_t kSchemaVersion = 1;

        /// How long connecting may take, TLS and the password included
        constexpr std::chrono::seconds kConnectTimeout{5};
        /// How long one call may wait for the database altogether, whatever the database does: past it the connection is dropped, so that a database that
        /// stopped answering holds neither the store's thread nor the stop of the server
        constexpr std::chrono::seconds kCallTimeout{10};

        /// The start of a transaction. READ COMMITTED whatever the database's default is: what is read after the lock has to be what its holder before
        /// has written. The two limits are the server's own, for a call that this side has given up: neither its statement nor its transaction keeps the
        /// lock
        constexpr const char* kBeginSql = "BEGIN ISOLATION LEVEL READ COMMITTED; SET LOCAL statement_timeout = '5s'; SET LOCAL idle_in_transaction_session_timeout = '10s'";
        /// The advisory lock of everyone who writes these tables ("BagiRoom" as a number), taken until the transaction ends. One for all writes: two
        /// servers over one database would otherwise each add to the record they read before the other wrote, and a match being written would put back
        /// what a deletion had just removed
        constexpr const char* kWritersLock = "4783217981296439149";

        constexpr const char* kCreateTablesSql =
            "CREATE TABLE bagi_room_matches(match_id TEXT NOT NULL PRIMARY KEY, game TEXT NOT NULL, applied_at BIGINT NOT NULL);"
            "CREATE TABLE bagi_room_records(game TEXT NOT NULL, account TEXT NOT NULL, data TEXT NOT NULL, number BIGINT, updated_at BIGINT NOT NULL, PRIMARY KEY(game, account));"
            "CREATE INDEX bagi_room_records_account ON bagi_room_records(account)";

        std::unexpected<ControlError> Unavailable(StringView operation, StringView why) {
            return std::unexpected(MakeControlError(RoomStoreErrors::kStorageUnavailable, Format("postgres: {} failed ({})", operation, why)));
        }

        struct ResultDeleter {
            void operator()(PGresult* result) const {
                PQclear(result);
            }
        };

        using ResultPtr = UniquePtr<PGresult, ResultDeleter>;

        /// Waits until @p socket is ready for one of @p events; false once @p deadline has passed, or when there is no socket to wait for
        bool WaitForSocket(int socket, short events, Clock::time_point deadline) {
            while (socket >= 0) {
                const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
                if (left.count() <= 0) {
                    return false;
                }
                pollfd waited{socket, events, 0};
                const int ready = poll(&waited, 1, static_cast<int>(left.count()));
                if (ready > 0) {
                    return true;
                }
                // a signal to this thread is no answer of the database
                if (ready < 0 && errno != EINTR) {
                    return false;
                }
            }
            return false;
        }

    }  // namespace

    /// A connection in libpq's non-blocking mode, so that every wait for the database is one of ours and ends at the deadline
    class PostgresLink {
    public:
        [[nodiscard]] static std::expected<UniquePtr<PostgresLink>, ControlError> Connect(const String& url) {
            // What stands before `dbname`, the URL may say otherwise; what stands after it holds
            const char* const keywords[] = {"keepalives_idle", "keepalives_interval", "keepalives_count", "dbname", "client_encoding", nullptr};
            const char* const values[] = {"30", "10", "3", url.c_str(), "UTF8", nullptr};
            const Clock::time_point deadline = Clock::now() + kConnectTimeout;
            PGconn* connection = PQconnectStartParams(keywords, values, 1);
            // a failed start hands out a connection too; finishing a null one does nothing
            ScopeGuard finishUnlessKept([&connection] { PQfinish(connection); });
            if (!connection || PQstatus(connection) == CONNECTION_BAD) {
                return Unavailable("connect", "not started");
            }
            // libpq prints a notice to stderr by itself, past the log of the server
            PQsetNoticeReceiver(connection, [](void*, const PGresult*) {}, nullptr);
            PostgresPollingStatusType state = PGRES_POLLING_WRITING;
            while (state != PGRES_POLLING_OK) {
                if (state == PGRES_POLLING_FAILED) {
                    return Unavailable("connect", "the database was not reached or did not accept");
                }
                // the socket may be another one after every step: a URL may name several hosts
                if (!WaitForSocket(PQsocket(connection), state == PGRES_POLLING_READING ? POLLIN : POLLOUT, deadline)) {
                    return Unavailable("connect", "no answer in time");
                }
                state = PQconnectPoll(connection);
            }
            if (PQsetnonblocking(connection, 1) != 0) {
                return Unavailable("connect", "no non-blocking mode");
            }
            return MakeUnique<PostgresLink>(std::exchange(connection, nullptr));
        }

        explicit PostgresLink(PGconn* connection) : _connection(connection) {}

        ~PostgresLink() {
            PQfinish(_connection);
        }

        PostgresLink(const PostgresLink&) = delete;
        PostgresLink& operator=(const PostgresLink&) = delete;

        /// From here the statements share the time limit of one call
        void StartCall() {
            _deadline = Clock::now() + kCallTimeout;
        }

        /// An idle connection has nothing to read unless the server has closed it (a restart, a limit on idle time): such a one is replaced before a call
        /// would fail on it
        [[nodiscard]] bool IsStale() const {
            pollfd idle{PQsocket(_connection), POLLIN, 0};
            return PQstatus(_connection) != CONNECTION_OK || idle.fd < 0 || poll(&idle, 1, 0) != 0;
        }

        /**
         * @brief Runs @p sql and waits for its answer. Values reach it only bound to `$1`, ..., never as text of the SQL; a null one is NULL. Without
         * values @p sql may hold several statements.
         *
         * @return The result of the last statement; storage_unavailable for the first that failed, or when no answer came in time.
         */
        [[nodiscard]] std::expected<ResultPtr, ControlError> Execute(StringView operation, const char* sql, Span<const char* const> values = {}) {
            const int sent = values.empty() ? PQsendQuery(_connection, sql) : PQsendQueryParams(_connection, sql, static_cast<int>(values.size()), nullptr, values.data(), nullptr, nullptr, 0);
            if (sent == 0 || !Flush()) {
                return Unavailable(operation, "not sent");
            }
            ResultPtr kept;
            bool failed = false;
            while (true) {
                while (PQisBusy(_connection) != 0) {
                    if (!WaitForSocket(PQsocket(_connection), POLLIN, _deadline) || PQconsumeInput(_connection) == 0) {
                        return Unavailable(operation, "no answer");
                    }
                }
                ResultPtr next(PQgetResult(_connection));
                if (!next) {
                    break;
                }
                if (!failed) {
                    const ExecStatusType status = PQresultStatus(next.get());
                    failed = status != PGRES_COMMAND_OK && status != PGRES_TUPLES_OK;
                    kept = std::move(next);
                }
            }
            if (!kept) {
                return Unavailable(operation, "no result");
            }
            if (failed) {
                const char* state = PQresultErrorField(kept.get(), PG_DIAG_SQLSTATE);
                return Unavailable(operation, state ? Format("SQLSTATE {}", state) : String("the connection failed"));
            }
            return kept;
        }

    private:
        /// Sends what libpq has buffered
        [[nodiscard]] bool Flush() {
            while (true) {
                const int left = PQflush(_connection);
                if (left <= 0) {
                    return left == 0;
                }
                // the server may be waiting for this side to read before it takes more
                if (!WaitForSocket(PQsocket(_connection), POLLIN | POLLOUT, _deadline) || PQconsumeInput(_connection) == 0) {
                    return false;
                }
            }
        }

        PGconn* _connection;
        Clock::time_point _deadline;
    };

    namespace {

        /// @p operation in a transaction that holds the lock of the writers: committed when it succeeded, rolled back when not
        template <typename TOperation>
        auto InTransaction(PostgresLink& link, TOperation&& operation) -> decltype(operation()) {
            if (auto begun = link.Execute("begin", kBeginSql); !begun) {
                return std::unexpected(std::move(begun.error()));
            }
            const char* const lock[] = {kWritersLock};
            if (auto locked = link.Execute("lock", "SELECT pg_advisory_xact_lock($1::bigint)", lock); !locked) {
                return std::unexpected(std::move(locked.error()));
            }
            auto result = operation();
            // after a failure of the storage the connection is dropped, which rolls back
            if (!result && result.error().code == RoomStoreErrors::kStorageUnavailable) {
                return result;
            }
            if (auto ended = link.Execute("end of the transaction", result ? "COMMIT" : "ROLLBACK"); !ended) {
                return std::unexpected(std::move(ended.error()));
            }
            return result;
        }

        String TextAt(const PGresult* result, int column) {
            return String(PQgetvalue(result, 0, column), static_cast<size_t>(PQgetlength(result, 0, column)));
        }

        /// The integer in @p column of the first row; empty for NULL
        Optional<int64_t> NumberAt(const PGresult* result, int column) {
            if (PQgetisnull(result, 0, column) != 0) {
                return std::nullopt;
            }
            return StringUtils::ParseNumber<int64_t>(TextAt(result, column));
        }

        /// Makes the tables in an empty database and refuses one of a newer schema, whose rows this build might misread
        std::expected<void, ControlError> PrepareSchema(PostgresLink& link) {
            return InTransaction(link, [&link]() -> std::expected<void, ControlError> {
                if (auto made = link.Execute("create the schema table", "CREATE TABLE IF NOT EXISTS bagi_room_schema(version BIGINT NOT NULL)"); !made) {
                    return std::unexpected(std::move(made.error()));
                }
                const auto read = link.Execute("read the schema version", "SELECT MAX(version) FROM bagi_room_schema");
                if (!read) {
                    return std::unexpected(read.error());
                }
                if (const Optional<int64_t> version = NumberAt(read->get(), 0)) {
                    if (*version > kSchemaVersion) {
                        return std::unexpected(
                            MakeControlError(RoomStoreErrors::kStorageUnavailable, Format("postgres: the database has the schema version {}, newer than this build reads", *version)));
                    }
                    return {};
                }
                if (auto made = link.Execute("create the tables", kCreateTablesSql); !made) {
                    return std::unexpected(std::move(made.error()));
                }
                const String current = Format("{}", kSchemaVersion);
                const char* const values[] = {current.c_str()};
                if (auto written = link.Execute("write the schema version", "INSERT INTO bagi_room_schema(version) VALUES($1)", values); !written) {
                    return std::unexpected(std::move(written.error()));
                }
                return {};
            });
        }

        std::expected<SeatedRecord, ControlError> SelectRecord(PostgresLink& link, const String& game, const String& account) {
            const char* const values[] = {game.c_str(), account.c_str()};
            const auto rows = link.Execute("read a record", "SELECT data, number FROM bagi_room_records WHERE game = $1 AND account = $2", values);
            if (!rows) {
                return std::unexpected(rows.error());
            }
            if (PQntuples(rows->get()) == 0) {
                return SeatedRecord{};
            }
            return SeatedRecord{TextAt(rows->get(), 0), NumberAt(rows->get(), 1)};
        }

        std::expected<void, ControlError> StoreRecord(PostgresLink& link, const String& game, const String& account, const SeatedRecord& record) {
            if (IsEmptyRecord(record)) {
                const char* const values[] = {game.c_str(), account.c_str()};
                if (auto removed = link.Execute("remove a record", "DELETE FROM bagi_room_records WHERE game = $1 AND account = $2", values); !removed) {
                    return std::unexpected(std::move(removed.error()));
                }
                return {};
            }
            const String number = record.number ? Format("{}", *record.number) : String();
            // the data holds no NUL byte, which would cut it short here: RunRecordRule lets none through
            const char* const values[] = {game.c_str(), account.c_str(), record.data.c_str(), record.number ? number.c_str() : nullptr};
            constexpr const char* kReplaceSql = "INSERT INTO bagi_room_records(game, account, data, number, updated_at) VALUES($1, $2, $3, $4::bigint, floor(extract(epoch FROM now()))::bigint)"
                                                " ON CONFLICT (game, account) DO UPDATE SET data = EXCLUDED.data, number = EXCLUDED.number, updated_at = EXCLUDED.updated_at";
            if (auto replaced = link.Execute("write a record", kReplaceSql, values); !replaced) {
                return std::unexpected(std::move(replaced.error()));
            }
            return {};
        }

        std::expected<Vector<RoomAccountRecord>, ControlError> ApplyLocked(PostgresLink& link, const String& game, const SeatedMatch& match, const SeatedRecordRule& rule) {
            const char* const id[] = {match.id.c_str()};
            const auto found = link.Execute("look a match up", "SELECT 1 FROM bagi_room_matches WHERE match_id = $1", id);
            if (!found) {
                return std::unexpected(found.error());
            }
            const bool applied = PQntuples(found->get()) > 0;
            auto records = ReadSeatRecords(match, [&](const String& account) { return SelectRecord(link, game, account); });
            if (!records) {
                return std::unexpected(std::move(records.error()));
            }
            if (applied) {
                return TakeAccountRecords(match, *records);
            }
            if (auto ran = RunRecordRule(match, rule, *records); !ran) {
                return std::unexpected(std::move(ran.error()));
            }
            if (auto stored = WriteSeatRecords(match, *records, [&](const String& account, const SeatedRecord& record) { return StoreRecord(link, game, account, record); }); !stored) {
                return std::unexpected(std::move(stored.error()));
            }
            const char* const mark[] = {match.id.c_str(), game.c_str()};
            if (auto marked = link.Execute("mark a match", "INSERT INTO bagi_room_matches(match_id, game, applied_at) VALUES($1, $2, floor(extract(epoch FROM now()))::bigint)", mark); !marked) {
                return std::unexpected(std::move(marked.error()));
            }
            return TakeAccountRecords(match, *records);
        }

    }  // namespace

    PostgresRoomStore::PostgresRoomStore(String url) : _url(std::move(url)) {}

    PostgresRoomStore::~PostgresRoomStore() = default;

    bool PostgresRoomStore::CanReadUrl(const String& url) {
        char* why = nullptr;
        PQconninfoOption* options = PQconninfoParse(url.c_str(), &why);
        const bool readable = options != nullptr;
        // the reason quotes the URL, so nobody gets it
        PQfreemem(why);
        PQconninfoFree(options);
        return readable;
    }

    std::expected<void, ControlError> PostgresRoomStore::Open() {
        if (_link && _link->IsStale()) {
            _link.reset();
        }
        if (_link) {
            return {};
        }
        auto link = PostgresLink::Connect(_url);
        if (!link) {
            return std::unexpected(std::move(link.error()));
        }
        (*link)->StartCall();
        if (auto prepared = PrepareSchema(**link); !prepared) {
            return prepared;
        }
        _link = std::move(*link);
        return {};
    }

    template <typename TOperation>
    auto PostgresRoomStore::OnConnection(TOperation&& operation) -> decltype(operation(std::declval<PostgresLink&>())) {
        if (auto opened = Open(); !opened) {
            return std::unexpected(std::move(opened.error()));
        }
        _link->StartCall();
        auto result = operation(*_link);
        if (!result && result.error().code == RoomStoreErrors::kStorageUnavailable) {
            _link.reset();
        }
        return result;
    }

    std::expected<Vector<RoomAccountRecord>, ControlError> PostgresRoomStore::ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) {
        const String name(game);
        return OnConnection([&](PostgresLink& link) { return InTransaction(link, [&] { return ApplyLocked(link, name, match, rule); }); });
    }

    std::expected<SeatedRecord, ControlError> PostgresRoomStore::ReadRecord(StringView game, StringView account) {
        return OnConnection([&](PostgresLink& link) { return SelectRecord(link, String(game), String(account)); });
    }

    std::expected<void, ControlError> PostgresRoomStore::DeleteAccount(StringView account) {
        const String id(account);
        return OnConnection([&](PostgresLink& link) {
            return InTransaction(link, [&]() -> std::expected<void, ControlError> {
                const char* const values[] = {id.c_str()};
                if (auto removed = link.Execute("delete an account", "DELETE FROM bagi_room_records WHERE account = $1", values); !removed) {
                    return std::unexpected(std::move(removed.error()));
                }
                return {};
            });
        });
    }

}  // namespace BECore

#endif  // BE_ROOMSTORE_POSTGRES
