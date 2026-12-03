#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <RoomServer/DemoCardGame.h>
#include <RoomStore/MakeRoomStore.h>
#include <RoomStore/MemoryRoomStore.h>
#include <RoomStore/RoomStoreContract.h>
#include <gtest/gtest.h>

#if BE_ROOMSTORE_SQLITE
#include <sqlite3.h>
#endif

namespace BECore::Tests {

    namespace {

        void ExpectNoFailures(const Vector<String>& failures) {
            for (const String& failure : failures) {
                ADD_FAILURE() << failure.c_str();
            }
        }

        template <typename T>
        String ErrorCode(const std::expected<T, ControlError>& value) {
            return value ? String() : value.error().code;
        }

        /// A match of one account
        SeatedMatch MakeSoloMatch(StringView id, StringView account) {
            SeatedMatch match;
            match.id = String(id);
            match.finished = true;
            match.seats.push_back(SeatedMatchSeat{true, String(account), SeatedSeatEnd::Present});
            return match;
        }

    }  // namespace

    TEST(RoomStoreTest, TheMemoryStoreKeepsTheContract) {
        MemoryRoomStore store;
        ExpectNoFailures(CheckRoomStoreContract(store));
    }

    TEST(RoomStoreTest, AGameWithNoRuleStoresNothing) {
        MemoryRoomStore store;
        EXPECT_EQ(ErrorCode(store.ApplyMatch("cards", MakeSoloMatch("m", "alice"), SeatedRecordRule())), String(RoomStoreErrors::kRecordRuleFailed));
        const auto record = store.ApplyMatch("cards", MakeSoloMatch("m", "alice"), &ApplyDemoCardRecords);
        ASSERT_TRUE(record.has_value()) << "the refused match is not marked as applied";
        EXPECT_EQ(At(*record, 0).record.number, Optional<int64_t>(1));
    }

    TEST(RoomStoreTest, AUrlThatNamesNoStoreOfThisBuildIsRefusedWithoutBeingQuoted) {
        Vector<const char*> urls = {"", "sqlite:", "mysql://user:hunter2@host/db", "hunter2.db", "SQLITE:hunter2.db"};
#if BE_ROOMSTORE_POSTGRES
        urls.push_back("postgres://user:hunter2@host/db?no_such_parameter=1");
#else
        urls.push_back("postgres://user:hunter2@host/db");
        urls.push_back("postgresql://user:hunter2@host/db");
#endif
        for (const char* url : urls) {
            const auto store = MakeRoomStore(url);
            ASSERT_FALSE(store.has_value()) << url;
            EXPECT_EQ(store.error().code, String(ControlErrors::kInvalidParams)) << url;
            EXPECT_EQ(store.error().message.find("hunter2"), String::npos) << store.error().message.c_str();
        }
    }

    class RoomStoreSqliteTest : public ::testing::Test {
    protected:
        void SetUp() override {
#if !BE_ROOMSTORE_SQLITE
#if defined(__APPLE__)
            FAIL() << "the macOS SDK has SQLite: a build without the backend is broken";
#else
            GTEST_SKIP() << "this build has no SQLite";
#endif
#endif
        }

        [[nodiscard]] String DatabasePath() const {
            return _folder.PathOf("records.db");
        }

        [[nodiscard]] static UniquePtr<IRoomStore> OpenStore(const String& path) {
            auto store = MakeRoomStore(Format("sqlite:{}", path));
            EXPECT_TRUE(store.has_value());
            return store ? std::move(*store) : nullptr;
        }

        TestTempFolder _folder{"room_store"};
    };

    TEST_F(RoomStoreSqliteTest, KeepsTheContractAlsoOverADatabaseThatWasCheckedBefore) {
        for (int run = 0; run < 2; ++run) {
            const auto store = OpenStore(DatabasePath());
            ASSERT_NE(store, nullptr);
            ExpectNoFailures(CheckRoomStoreContract(*store));
        }
    }

    TEST_F(RoomStoreSqliteTest, KeepsItsDataForTheNextStoreOverTheFile) {
        const String path = DatabasePath();
        ExpectNoFailures(CheckRoomStoreKeepsData([&path] { return OpenStore(path); }));
    }

    TEST_F(RoomStoreSqliteTest, TwoStoresThatWriteToTheFileAtOnceLoseNoMatch) {
        const String path = DatabasePath();
        ExpectNoFailures(CheckRoomStoreSharedByTwo([&path] { return OpenStore(path); }));
    }

    TEST_F(RoomStoreSqliteTest, ASecondConnectionToTheFileDeletesWhileTheFirstStaysOpen) {
        const auto server = OpenStore(DatabasePath());
        const auto operatorTool = OpenStore(DatabasePath());
        ASSERT_NE(server, nullptr);
        ASSERT_NE(operatorTool, nullptr);
        ASSERT_TRUE(server->ApplyMatch("cards", MakeSoloMatch("m1", "alice"), &ApplyDemoCardRecords).has_value());
        ASSERT_TRUE(operatorTool->DeleteAccount("alice").has_value());
        EXPECT_FALSE(Require(server->ReadRecord("cards", "alice")).number.has_value());
    }

    TEST_F(RoomStoreSqliteTest, AFileThatCannotBeOpenedIsUnavailableUntilItCan) {
        const String folder = _folder.PathOf("later");
        const auto store = OpenStore(Format("{}/records.db", folder));
        ASSERT_NE(store, nullptr);
        const auto opened = store->Open();
        ASSERT_FALSE(opened.has_value());
        EXPECT_EQ(opened.error().code, String(RoomStoreErrors::kStorageUnavailable));
        EXPECT_EQ(opened.error().message.find("records.db"), String::npos) << opened.error().message.c_str();
        EXPECT_EQ(ErrorCode(store->ReadRecord("cards", "alice")), String(RoomStoreErrors::kStorageUnavailable));
        EXPECT_EQ(ErrorCode(store->DeleteAccount("alice")), String(RoomStoreErrors::kStorageUnavailable));
        EXPECT_EQ(ErrorCode(store->ApplyMatch("cards", MakeSoloMatch("m1", "alice"), &ApplyDemoCardRecords)), String(RoomStoreErrors::kStorageUnavailable));

        MakeDirectory(Path(folder));
        EXPECT_TRUE(store->ApplyMatch("cards", MakeSoloMatch("m1", "alice"), &ApplyDemoCardRecords).has_value());
    }

    TEST_F(RoomStoreSqliteTest, AFileThatIsNoDatabaseIsLeftAlone) {
        const String path = _folder.Write("records.db", "not a database, and somebody's file all the same: it has to stay as it is");
        const auto store = OpenStore(path);
        ASSERT_NE(store, nullptr);
        EXPECT_EQ(ErrorCode(store->Open()), String(RoomStoreErrors::kStorageUnavailable));
        EXPECT_EQ(ReadFile(Path(path)), String("not a database, and somebody's file all the same: it has to stay as it is"));
    }

#if BE_ROOMSTORE_SQLITE
    TEST_F(RoomStoreSqliteTest, AMatchWhoseWriteFailsHalfWayLeavesNothingAndIsStillToApply) {
        const auto store = OpenStore(DatabasePath());
        ASSERT_NE(store, nullptr);
        ASSERT_TRUE(store->Open().has_value());
        SeatedMatch match = MakeSoloMatch("m1", "alice");
        match.seats.push_back(SeatedMatchSeat{true, "bob", SeatedSeatEnd::Present});
        sqlite3* db = nullptr;
        ASSERT_EQ(sqlite3_open(DatabasePath().c_str(), &db), SQLITE_OK);
        // the write of the second account fails, then the mark of the match that comes after both
        for (const char* broken : {"CREATE TRIGGER broken BEFORE INSERT ON bagi_room_records WHEN NEW.account = 'bob' BEGIN SELECT RAISE(ABORT, 'broken'); END",
                                   "CREATE TRIGGER broken BEFORE INSERT ON bagi_room_matches BEGIN SELECT RAISE(ABORT, 'broken'); END"}) {
            ASSERT_EQ(sqlite3_exec(db, broken, nullptr, nullptr, nullptr), SQLITE_OK);
            EXPECT_EQ(ErrorCode(store->ApplyMatch("cards", match, &ApplyDemoCardRecords)), String(RoomStoreErrors::kStorageUnavailable)) << broken;
            for (const char* account : {"alice", "bob"}) {
                EXPECT_FALSE(Require(store->ReadRecord("cards", account)).number.has_value()) << account << " after " << broken;
            }
            ASSERT_EQ(sqlite3_exec(db, "DROP TRIGGER broken", nullptr, nullptr, nullptr), SQLITE_OK);
        }
        sqlite3_close(db);
        const auto applied = store->ApplyMatch("cards", match, &ApplyDemoCardRecords);
        ASSERT_TRUE(applied.has_value());
        EXPECT_EQ(At(*applied, 0).record.number, Optional<int64_t>(1));
        EXPECT_EQ(At(*applied, 1).record.number, Optional<int64_t>(1));
    }

    TEST_F(RoomStoreSqliteTest, ADatabaseOfANewerSchemaIsRefusedAndNotWrittenTo) {
        {
            const auto store = OpenStore(DatabasePath());
            ASSERT_NE(store, nullptr);
            ASSERT_TRUE(store->ApplyMatch("cards", MakeSoloMatch("m1", "alice"), &ApplyDemoCardRecords).has_value());
        }
        sqlite3* db = nullptr;
        ASSERT_EQ(sqlite3_open(DatabasePath().c_str(), &db), SQLITE_OK);
        EXPECT_EQ(sqlite3_exec(db, "UPDATE bagi_room_schema SET version = version + 1", nullptr, nullptr, nullptr), SQLITE_OK);
        {
            const auto store = OpenStore(DatabasePath());
            ASSERT_NE(store, nullptr);
            EXPECT_EQ(ErrorCode(store->Open()), String(RoomStoreErrors::kStorageUnavailable));
            EXPECT_EQ(ErrorCode(store->DeleteAccount("alice")), String(RoomStoreErrors::kStorageUnavailable));
        }
        sqlite3_stmt* count = nullptr;
        ASSERT_EQ(sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM bagi_room_records", -1, &count, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_step(count), SQLITE_ROW);
        EXPECT_EQ(sqlite3_column_int(count, 0), 1);
        sqlite3_finalize(count);
        sqlite3_close(db);
    }
#endif

}  // namespace BECore::Tests
