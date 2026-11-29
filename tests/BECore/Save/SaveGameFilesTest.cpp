#include <BECore/Save/SaveGame.h>
#include <BECore/Save/SaveTestSupport.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr SaveSchema kSchema{"FilesGame", 1, 1};

        struct CounterState {
            int32_t value = 0;

            void Serialize(ISerializer& serializer) const {
                serializer.WriteAttribute("value", value);
            }
        };

        /// The disk syncs of one write, which has to succeed
        uint64_t SyncsOf(FunctionRef<std::expected<void, SaveError>()> write) {
            const uint64_t before = FileSyncCount();
            const auto written = write();
            EXPECT_TRUE(written.has_value()) << (written ? "" : written.error().detail.c_str());
            return FileSyncCount() - before;
        }

        /// The value of a saved CounterState; a failed load is a test failure
        int32_t LoadedValue(const SaveGameService& service, StringView slot) {
            int32_t value = 0;
            const auto info = service.Load(slot, kSchema, [&value](IDeserializer& deserializer) { deserializer.ReadAttribute("value", value); });
            EXPECT_TRUE(info.has_value()) << (info ? "" : info.error().detail.c_str());
            return value;
        }

        Vector<String> Names(const Vector<PoolString>& slots) {
            Vector<String> names;
            for (const PoolString& slot : slots) {
                names.emplace_back(slot.ToStringView().data(), slot.ToStringView().size());
            }
            return names;
        }

        bool HasTempFile(const Path& directory) {
            bool found = false;
            const auto walked = WalkDirectory(directory, WalkMode::Folder, [&](StringView name, FileKind) {
                found = Path(name).Extension().View() == kSaveTempExtension;
                return !found;
            });
            EXPECT_TRUE(walked.has_value()) << "could not list " << directory.CStr() << ": " << (walked ? "" : walked.error().c_str());
            return found;
        }

        /// The kind of a failed result; a success is a test failure of its own (the value returned for it is only a placeholder)
        template <typename T>
        SaveErrorKind KindOf(const std::expected<T, SaveError>& result) {
            EXPECT_FALSE(result.has_value()) << "a failure was expected";
            return result.has_value() ? SaveErrorKind::NotInitialized : result.error().kind;
        }

    }  // namespace

    class SaveGameFilesTest : public SaveFolderTest {};

    TEST_F(SaveGameFilesTest, WrittenBytesAreReadBack) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        const auto bytes = Bytes({0, 1, 2, 255, 0, 10, 13});
        ASSERT_TRUE(service.WriteSlot("slot1", bytes).has_value());

        const auto read = service.ReadSlot("slot1");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(*read, bytes);
        EXPECT_TRUE(IsFile(_saves / "slot1.save"));
    }

    TEST_F(SaveGameFilesTest, EmptyBytesAreAValidSave) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        ASSERT_TRUE(service.WriteSlot("empty", {}).has_value());
        const auto read = service.ReadSlot("empty");
        ASSERT_TRUE(read.has_value());
        EXPECT_TRUE(read->empty());
    }

    TEST_F(SaveGameFilesTest, SecondWriteReplacesTheFirst) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        ASSERT_TRUE(service.WriteSlot("auto", Bytes({1, 2, 3, 4, 5})).has_value());
        ASSERT_TRUE(service.WriteSlot("auto", Bytes({9})).has_value());

        const auto read = service.ReadSlot("auto");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(*read, Bytes({9}));
    }

    TEST_F(SaveGameFilesTest, NoTempFileIsLeftAfterAWrite) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        ASSERT_TRUE(service.WriteSlot("a", Bytes({1})).has_value());
        ASSERT_TRUE(service.WriteSlot("a", Bytes({2})).has_value());
        EXPECT_FALSE(HasTempFile(_saves));
    }

    TEST_F(SaveGameFilesTest, FailedWriteLeavesNoTempFileAndKeepsTheTarget) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        // A folder where the save file should go: the rename cannot replace it
        MakeDirectory(_saves / "blocked.save");

        for (const WriteDurability durability : {WriteDurability::Synced, WriteDurability::Flushed}) {
            SCOPED_TRACE(Format("{}", durability).c_str());
            const auto result = service.WriteSlot("blocked", Bytes({1, 2, 3}), durability);
            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().kind, SaveErrorKind::WriteFailed);
            EXPECT_FALSE(result.error().detail.empty());
            EXPECT_TRUE(IsFolder(_saves / "blocked.save"));
            EXPECT_FALSE(HasTempFile(_saves));
        }
    }

    TEST_F(SaveGameFilesTest, EveryWriteSyncsOnceByDefaultAndNeverWhenFlushed) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));
        CounterState state{1};
        const auto writeState = [&state](ISerializer& serializer) { state.Serialize(serializer); };

        EXPECT_EQ(SyncsOf([&] { return service.WriteSlot("bytes", Bytes({1})); }), 1u);
        EXPECT_EQ(SyncsOf([&] { return service.Save("callback", kSchema, writeState); }), 1u);
        EXPECT_EQ(SyncsOf([&] { return service.Save("reflected", kSchema, state); }), 1u);

        state.value = 2;
        EXPECT_EQ(SyncsOf([&] { return service.WriteSlot("bytes", Bytes({2}), WriteDurability::Flushed); }), 0u);
        EXPECT_EQ(SyncsOf([&] { return service.Save("callback", kSchema, writeState, WriteDurability::Flushed); }), 0u);
        EXPECT_EQ(SyncsOf([&] { return service.Save("reflected", kSchema, state, WriteDurability::Flushed); }), 0u);

        const auto bytes = service.ReadSlot("bytes");
        ASSERT_TRUE(bytes.has_value());
        EXPECT_EQ(*bytes, Bytes({2}));
        EXPECT_EQ(LoadedValue(service, "callback"), 2);
        EXPECT_EQ(LoadedValue(service, "reflected"), 2);
    }

    TEST_F(SaveGameFilesTest, ReadOfAFolderInPlaceOfASaveFails) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));
        MakeDirectory(_saves / "folder.save");

        EXPECT_EQ(KindOf(service.ReadSlot("folder")), SaveErrorKind::ReadFailed);
        EXPECT_FALSE(service.Exists("folder"));
        EXPECT_FALSE(service.Delete("folder"));
    }

    TEST_F(SaveGameFilesTest, ExistsAndDelete) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        EXPECT_FALSE(service.Exists("one"));
        EXPECT_FALSE(service.Delete("one"));

        ASSERT_TRUE(service.WriteSlot("one", Bytes({1})).has_value());
        EXPECT_TRUE(service.Exists("one"));

        EXPECT_TRUE(service.Delete("one"));
        EXPECT_FALSE(service.Exists("one"));
        EXPECT_FALSE(PathExists(_saves / "one.save"));
        EXPECT_FALSE(service.Delete("one"));
    }

    TEST_F(SaveGameFilesTest, ListIsSortedAndHasSavesOnly) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));
        EXPECT_TRUE(service.List().empty());

        ASSERT_TRUE(service.WriteSlot("beta", Bytes({1})).has_value());
        ASSERT_TRUE(service.WriteSlot("alpha", Bytes({1})).has_value());
        ASSERT_TRUE(service.WriteSlot("Gamma_2", Bytes({1})).has_value());
        ASSERT_TRUE(service.WriteSlot("a-b", Bytes({1})).has_value());

        // Not saves: a leftover temporary file, another extension, a name that is not a slot name, a file in a subfolder
        WriteFile(_saves / "leftover.save.tmp", "x");
        WriteFile(_saves / "notes.txt", "x");
        WriteFile(_saves / "bad name.save", "x");
        WriteFile(_saves / "sub" / "deep.save", "x");

        const Vector<String> expected = {"Gamma_2", "a-b", "alpha", "beta"};
        EXPECT_EQ(Names(service.List()), expected);
    }

    TEST_F(SaveGameFilesTest, ListOfNewSlotsInternsThemWithOneBatch) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        // Names no other case of this process interned: the pool is shared and cannot forget them
        constexpr size_t kSlots = 25;
        const String stem = FreshText("listbatch");
        Vector<String> expected;
        for (size_t i = 0; i < kSlots; ++i) {
            expected.push_back(Format("{}_{:02}", stem, i));
        }
        for (size_t i = kSlots; i-- > 0;) {
            ASSERT_TRUE(service.WriteSlot(expected[i], Bytes({1})).has_value());
        }
        ASSERT_TRUE(CopyFileTo(_saves / Format("{}.save", expected[0]), _saves / "listbatch bad.save").has_value());
        const PoolString mountPoint = PoolString::Intern(kSaveMountPoint);
        ASSERT_FALSE(mountPoint.Empty());

        const PoolStringStats before = PoolString::GetStats();
        const Vector<PoolString> slots = service.List();
        const PoolStringStats after = PoolString::GetStats();

        EXPECT_EQ(Names(slots), expected);
        // One batch for the file listing (virtual paths), one for the slot names
        EXPECT_EQ(after.batchCalls - before.batchCalls, 2u);
        EXPECT_EQ(after.batchStrings - before.batchStrings, 2 * kSlots + 1);
        EXPECT_EQ(after.writeLocks - before.writeLocks, 2u);
    }

    TEST_F(SaveGameFilesTest, ReadOfAMissingSlotIsNotFound) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        const auto read = service.ReadSlot("nothing");
        ASSERT_FALSE(read.has_value());
        EXPECT_EQ(read.error().kind, SaveErrorKind::NotFound);
        EXPECT_FALSE(read.error().detail.empty());
    }

    TEST_F(SaveGameFilesTest, FileOfTheWorkingDirectoryIsNotASave) {
        // ResolvePath falls back to paths relative to the working directory; "saves/stray.save" there is not in the save folder
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_base / "other"));
        WriteFile(_base / "saves" / "stray.save", "x");

        // Changing the working directory is safe here: nothing else in this process uses a relative path meanwhile (the
        // test is single threaded), and the old directory is restored before any check
        bool exists = true;
        bool deleted = true;
        std::expected<Vector<uint8_t>, SaveError> read;
        {
            const ScopedCurrentDirectory working(_base);
            exists = service.Exists("stray");
            deleted = service.Delete("stray");
            read = service.ReadSlot("stray");
        }

        EXPECT_FALSE(exists);
        EXPECT_FALSE(deleted);
        EXPECT_EQ(KindOf(read), SaveErrorKind::NotFound);
        EXPECT_TRUE(PathExists(_base / "saves" / "stray.save"));
    }

    TEST_F(SaveGameFilesTest, BadSlotNamesAreRefusedByEveryCall) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));

        const String tooLong(kMaxSlotNameLength + 1, 'a');
        const String longest(kMaxSlotNameLength, 'a');
        const String names[] = {"", "../x", "a/b", "a\\b", "a.b", "a b", "x.save", "..", tooLong, "caf\xC3\xA9"};

        for (const String& name : names) {
            SCOPED_TRACE(name.c_str());
            EXPECT_FALSE(SaveGameService::IsValidSlotName(name));

            const auto write = service.WriteSlot(name, Bytes({1}));
            ASSERT_FALSE(write.has_value());
            EXPECT_EQ(write.error().kind, SaveErrorKind::InvalidSlotName);
            EXPECT_FALSE(write.error().detail.empty());

            EXPECT_EQ(KindOf(service.ReadSlot(name)), SaveErrorKind::InvalidSlotName);
            EXPECT_FALSE(service.Exists(name));
            EXPECT_FALSE(service.Delete(name));
        }

        EXPECT_TRUE(SaveGameService::IsValidSlotName(longest));
        EXPECT_TRUE(SaveGameService::IsValidSlotName("A_z-09"));
        EXPECT_TRUE(service.WriteSlot(longest, Bytes({1})).has_value());
        EXPECT_EQ(service.List().size(), 1u);
    }

    TEST_F(SaveGameFilesTest, EveryCallIsNotInitializedBeforeInitialize) {
        SaveGameService service(_fileSystem);
        EXPECT_FALSE(service.IsInitialized());

        const auto write = service.WriteSlot("a", Bytes({1}));
        ASSERT_FALSE(write.has_value());
        EXPECT_EQ(write.error().kind, SaveErrorKind::NotInitialized);
        EXPECT_FALSE(write.error().detail.empty());

        const auto read = service.ReadSlot("a");
        ASSERT_FALSE(read.has_value());
        EXPECT_EQ(read.error().kind, SaveErrorKind::NotInitialized);

        EXPECT_FALSE(service.Exists("a"));
        EXPECT_FALSE(service.Delete("a"));
        EXPECT_TRUE(service.List().empty());
    }

    TEST_F(SaveGameFilesTest, InitializeCreatesTheFolderAndMountsIt) {
        SaveGameService service(_fileSystem);
        const Path nested = _base / "a" / "b" / "saves";
        ASSERT_TRUE(service.Initialize(nested));

        EXPECT_TRUE(service.IsInitialized());
        EXPECT_TRUE(IsFolder(nested));
        EXPECT_EQ(_fileSystem.GetMountLayers(PoolString::Intern(kSaveMountPoint)).size(), 1u);
        EXPECT_TRUE(IsSameFile(_fileSystem.GetMountedPath(PoolString::Intern(kSaveMountPoint)), nested).value_or(false));
        EXPECT_TRUE(IsSameFile(service.GetDirectory(), nested).value_or(false));
    }

    TEST_F(SaveGameFilesTest, ANonAsciiFolderRoundTripsASlot) {
        const Path folder = _base / "caf\xC3\xA9" / "sauvegardes";
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(folder));

        ASSERT_TRUE(service.WriteSlot("slot1", Bytes({4, 5, 6})).has_value());
        EXPECT_TRUE(service.Exists("slot1"));
        EXPECT_TRUE(IsFile(folder / "slot1.save"));

        const auto read = service.ReadSlot("slot1");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(*read, Bytes({4, 5, 6}));
        EXPECT_EQ(Names(service.List()), Vector<String>{"slot1"});

        EXPECT_TRUE(service.Delete("slot1"));
        EXPECT_FALSE(service.Exists("slot1"));
        EXPECT_FALSE(PathExists(folder / "slot1.save"));
    }

    TEST_F(SaveGameFilesTest, ARelativeFolderIsStoredAbsoluteAndNormal) {
        SaveGameService service(_fileSystem);

        // The working folder is switched for this call only (the test is single threaded), as FileOfTheWorkingDirectoryIsNotASave does
        bool initialized = false;
        {
            const ScopedCurrentDirectory working(_base);
            initialized = service.Initialize(Path("x/../rel/./saves"));
        }
        ASSERT_TRUE(initialized);

        const Path directory = service.GetDirectory();
        EXPECT_TRUE(directory.IsAbsolute());
        EXPECT_EQ(directory, directory.LexicallyNormal());
        EXPECT_EQ(directory.View().find(".."), StringView::npos);
        EXPECT_EQ(directory.Filename(), Path("saves"));
        EXPECT_TRUE(IsFolder(_base / "rel" / "saves"));

        ASSERT_TRUE(service.WriteSlot("slot", Bytes({1})).has_value());
        EXPECT_TRUE(IsFile(_base / "rel" / "saves" / "slot.save"));
    }

    TEST_F(SaveGameFilesTest, InitializeOnAFileIsFalse) {
        const Path file = _base / "not_a_folder";
        WriteFile(file, "x");

        SaveGameService service(_fileSystem);
        EXPECT_FALSE(service.Initialize(file));
        EXPECT_FALSE(service.IsInitialized());
        EXPECT_EQ(KindOf(service.ReadSlot("a")), SaveErrorKind::NotInitialized);
        EXPECT_FALSE(service.Initialize({}));
    }

    TEST_F(SaveGameFilesTest, SecondInitializeMountsTheNewFolder) {
        SaveGameService service(_fileSystem);
        const Path first = _base / "first";
        const Path second = _base / "second";

        ASSERT_TRUE(service.Initialize(first));
        ASSERT_TRUE(service.WriteSlot("shared", Bytes({1})).has_value());
        ASSERT_TRUE(service.WriteSlot("only_first", Bytes({1})).has_value());

        ASSERT_TRUE(service.Initialize(second));
        EXPECT_EQ(_fileSystem.GetMountLayers(PoolString::Intern(kSaveMountPoint)).size(), 1u);
        EXPECT_FALSE(service.Exists("only_first"));
        EXPECT_EQ(KindOf(service.ReadSlot("shared")), SaveErrorKind::NotFound);
        EXPECT_TRUE(service.List().empty());

        ASSERT_TRUE(service.WriteSlot("shared", Bytes({2, 2})).has_value());
        EXPECT_TRUE(PathExists(second / "shared.save"));
        const auto read = service.ReadSlot("shared");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(*read, Bytes({2, 2}));

        EXPECT_TRUE(PathExists(first / "only_first.save"));
    }

    TEST_F(SaveGameFilesTest, FailedSecondInitializeChangesNothing) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));
        ASSERT_TRUE(service.WriteSlot("keep", Bytes({7})).has_value());

        const Path file = _base / "not_a_folder";
        WriteFile(file, "x");
        EXPECT_FALSE(service.Initialize(file));

        EXPECT_TRUE(service.IsInitialized());
        const auto read = service.ReadSlot("keep");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(*read, Bytes({7}));
    }

    TEST_F(SaveGameFilesTest, ErrorKindNamesAreStable) {
        EXPECT_EQ(EnumUtils<SaveErrorKind>::ToString(SaveErrorKind::NotFound), "NotFound");
        EXPECT_EQ(EnumUtils<SaveErrorKind>::ToString(SaveErrorKind::VersionTooOld), "VersionTooOld");
    }

}  // namespace BECore::Tests
