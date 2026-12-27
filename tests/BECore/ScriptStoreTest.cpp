#include <BECore/File/File.h>
#include <BECore/Reflection/BinaryFormat.h>
#include <BECore/Save/SaveGame.h>
#include <BECore/Save/SaveTestSupport.h>
#include <BECore/Save/ScriptStore.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        void Place(ScriptStore& store, const Path& directory, StringView slot = "scripts") {
            store.SetLocationResolver([directory, slot = String(slot)] { return ScriptStoreLocation{directory, slot}; });
        }

        /// The value of @p name as a T; a missing name or another type is a test failure
        template <typename T>
        T Read(ScriptStore& store, StringView name) {
            const ScriptStoreValue* value = store.Get(name);
            const T* held = value != nullptr ? std::get_if<T>(value) : nullptr;
            EXPECT_NE(held, nullptr) << "no such value of the type";
            return held != nullptr ? *held : T{};
        }

        String TextOf(size_t length) {
            return String(length, 'x');
        }

        /// Writes a store file the way a damaged or a foreign writer could: whatever entries @p writeEntries puts in
        void WriteStoreFile(const Path& directory, size_t count, FunctionRef<void(ISerializer&)> writeEntries) {
            FileSystem fileSystem;
            SaveGameService service(fileSystem);
            ASSERT_TRUE(service.Initialize(directory));
            const auto written = service.Save("scripts", SaveSchema{"BagiScriptStore", 1, 1}, [&](ISerializer& writer) {
                size_t elements = count;
                writer.BeginArray("values", "entry", elements);
                writeEntries(writer);
                writer.EndArray();
            });
            ASSERT_TRUE(written.has_value());
        }

    }  // namespace

    class ScriptStoreTest : public SaveFolderTest {
    protected:
        Path SlotFile(StringView slot = "scripts") const {
            return _saves / Format("{}.save", slot);
        }

        Path RefusedFile() const {
            return _saves / "scripts.save.refused";
        }

        /// Makes the store's file one that cannot be read (over the size limit of the reader), its bytes still in front
        void MakeUnreadable() const {
            ResizeFile(SlotFile(), ReaderLimits::kMaxBinaryStreamBytes + 1);
        }

        /// A store file with the values "kept", "changed" and "dropped"; returns its bytes
        String WriteGoodStore() const {
            ScriptStore writer;
            Place(writer, _saves);
            EXPECT_TRUE(writer.Set("kept", 1.0).has_value());
            EXPECT_TRUE(writer.Set("changed", 2.0).has_value());
            EXPECT_TRUE(writer.Set("dropped", 3.0).has_value());
            writer.Flush(WriteDurability::Flushed);
            return ReadFile(SlotFile());
        }
    };

    TEST_F(ScriptStoreTest, ValuesOfEveryTypeAreReadByAnotherInstance) {
        {
            ScriptStore store;
            Place(store, _saves);
            EXPECT_TRUE(store.Set("muted", true).has_value());
            EXPECT_TRUE(store.Set("best", 1234.5).has_value());
            EXPECT_TRUE(store.Set("player", StringView("Ann")).has_value());
            EXPECT_TRUE(store.Set("gone", 1.0).has_value());
            EXPECT_TRUE(store.Remove("gone"));
            store.Flush(WriteDurability::Flushed);
        }
        ScriptStore store;
        Place(store, _saves);
        EXPECT_TRUE(Read<bool>(store, "muted"));
        EXPECT_EQ(Read<double>(store, "best"), 1234.5);
        EXPECT_EQ(Read<String>(store, "player"), "Ann");
        EXPECT_EQ(store.Get("gone"), nullptr);
        EXPECT_FALSE(store.Remove("gone"));
    }

    TEST_F(ScriptStoreTest, TwoSlotsOfOneFolderShareNothing) {
        ScriptStore first;
        Place(first, _saves, "project-a");
        ASSERT_TRUE(first.Set("best", 1.0).has_value());
        first.Flush(WriteDurability::Flushed);

        ScriptStore second;
        Place(second, _saves, "project-b");
        EXPECT_EQ(second.Get("best"), nullptr);
    }

    TEST_F(ScriptStoreTest, AValueOverALimitIsRefusedAndChangesNothing) {
        ScriptStore store;
        Place(store, _saves);
        const auto refusal = [&store](StringView name, const ScriptStoreArgument& value) -> Optional<ScriptStoreRefusal> {
            const auto set = store.Set(name, value);
            return set ? Optional<ScriptStoreRefusal>() : set.error();
        };
        const String longestName = TextOf(ScriptStoreLimits::kMaxNameBytes);
        const String longestText = TextOf(ScriptStoreLimits::kMaxTextBytes);
        EXPECT_EQ(refusal(longestName, StringView(longestText)), std::nullopt);

        EXPECT_EQ(refusal("", true), ScriptStoreRefusal::EmptyName);
        EXPECT_EQ(refusal(TextOf(ScriptStoreLimits::kMaxNameBytes + 1), true), ScriptStoreRefusal::NameTooLong);
        EXPECT_EQ(refusal(longestName, StringView(TextOf(ScriptStoreLimits::kMaxTextBytes + 1))), ScriptStoreRefusal::TextTooLong);
        EXPECT_EQ(refusal(longestName, std::numeric_limits<double>::quiet_NaN()), ScriptStoreRefusal::NotFinite);
        EXPECT_EQ(refusal(longestName, -std::numeric_limits<double>::infinity()), ScriptStoreRefusal::NotFinite);
        EXPECT_EQ(Read<String>(store, longestName), longestText);
        EXPECT_EQ(store.GetValues().size(), 1u);

        for (size_t i = 1; i < ScriptStoreLimits::kMaxValues; ++i) {
            ASSERT_TRUE(store.Set(Format("value{}", i), true).has_value());
        }
        EXPECT_EQ(refusal("one more", true), ScriptStoreRefusal::TooManyValues);
        EXPECT_EQ(store.GetValues().size(), ScriptStoreLimits::kMaxValues);
        EXPECT_EQ(refusal("value1", false), std::nullopt) << "a full store still changes what it holds";
    }

    TEST_F(ScriptStoreTest, ADamagedFileIsAnEmptyStoreAndStaysUntilAChange) {
        ScriptStore writer;
        Place(writer, _saves);
        ASSERT_TRUE(writer.Set("best", 7.0).has_value());
        writer.Flush(WriteDurability::Flushed);
        const String good = ReadFile(SlotFile());

        String aside;  // what the file of the refused bytes holds, empty while there is none
        for (const String& damaged : {good.substr(0, good.size() / 2), String("not a save at all")}) {
            WriteFile(SlotFile(), damaged);
            {
                ScriptStore store;
                Place(store, _saves);
                EXPECT_EQ(store.Get("best"), nullptr);
                store.Flush(WriteDurability::Synced);
                EXPECT_EQ(ReadFile(SlotFile()), damaged);
                EXPECT_EQ(PathExists(RefusedFile()) ? ReadFile(RefusedFile()) : String(), aside);

                ASSERT_TRUE(store.Set("best", 8.0).has_value());
                store.Flush(WriteDurability::Flushed);
            }
            EXPECT_EQ(ReadFile(RefusedFile()), damaged);
            aside = damaged;
            ScriptStore store;
            Place(store, _saves);
            EXPECT_EQ(Read<double>(store, "best"), 8.0);
        }
    }

    TEST_F(ScriptStoreTest, ARefusedFileThatCannotBeMovedAsideIsNotWrittenOver) {
        WriteGoodStore();
        const String damaged("not a save at all");
        WriteFile(SlotFile(), damaged);
        MakeDirectory(RefusedFile());

        ScriptStore store;
        Place(store, _saves);
        ASSERT_TRUE(store.Set("best", 8.0).has_value());
        store.Flush(WriteDurability::Flushed);
        store.Flush(WriteDurability::Synced);
        EXPECT_EQ(ReadFile(SlotFile()), damaged);

        RemoveDirectory(RefusedFile());
        store.Flush(WriteDurability::Synced);
        EXPECT_EQ(ReadFile(RefusedFile()), damaged);
        ScriptStore later;
        Place(later, _saves);
        EXPECT_EQ(Read<double>(later, "best"), 8.0);
    }

    TEST_F(ScriptStoreTest, AnUnreadableFileIsNotWrittenOverAndIsMergedOnceItCanBeRead) {
        const String good = WriteGoodStore();
        MakeUnreadable();

        ScriptStore store;
        Place(store, _saves);
        EXPECT_EQ(store.Get("kept"), nullptr);
        ASSERT_TRUE(store.Set("changed", 20.0).has_value());
        ASSERT_TRUE(store.Set("added", 4.0).has_value());
        EXPECT_FALSE(store.Remove("dropped"));
        store.Flush(WriteDurability::Flushed);
        store.Flush(WriteDurability::Synced);
        const String untouched = ReadFile(SlotFile());
        EXPECT_EQ(untouched.size(), ReaderLimits::kMaxBinaryStreamBytes + 1);
        EXPECT_TRUE(StringView(untouched).starts_with(good));

        WriteFile(SlotFile(), good);
        ASSERT_TRUE(store.Set("added", 5.0).has_value());
        store.Flush(WriteDurability::Flushed);
        EXPECT_EQ(Read<double>(store, "kept"), 1.0);

        ScriptStore later;
        Place(later, _saves);
        EXPECT_EQ(Read<double>(later, "kept"), 1.0);
        EXPECT_EQ(Read<double>(later, "changed"), 20.0);
        EXPECT_EQ(Read<double>(later, "added"), 5.0);
        EXPECT_EQ(later.Get("dropped"), nullptr);
    }

    TEST_F(ScriptStoreTest, ARemovalFromAnUnreadableFileIsWrittenByTheSyncAtQuit) {
        const String good = WriteGoodStore();
        MakeUnreadable();

        ScriptStore store;
        Place(store, _saves);
        EXPECT_FALSE(store.Remove("dropped"));
        store.Flush(WriteDurability::Flushed);
        WriteFile(SlotFile(), good);
        store.Flush(WriteDurability::Synced);

        ScriptStore later;
        Place(later, _saves);
        EXPECT_EQ(later.Get("dropped"), nullptr);
        EXPECT_EQ(Read<double>(later, "kept"), 1.0);
    }

    TEST_F(ScriptStoreTest, AnUnreadableFileThatTurnsOutDamagedIsMovedAside) {
        WriteGoodStore();
        MakeUnreadable();

        ScriptStore store;
        Place(store, _saves);
        ASSERT_TRUE(store.Set("best", 8.0).has_value());
        const String damaged("not a save at all");
        WriteFile(SlotFile(), damaged);
        store.Flush(WriteDurability::Flushed);

        EXPECT_EQ(ReadFile(RefusedFile()), damaged);
        ScriptStore later;
        Place(later, _saves);
        EXPECT_EQ(Read<double>(later, "best"), 8.0);
    }

    TEST_F(ScriptStoreTest, EntriesOverALimitInTheFileAreDropped) {
        const String longText = TextOf(ScriptStoreLimits::kMaxTextBytes + 1);
        const auto entry = [](ISerializer& writer, StringView name, uint8_t kind, const auto& value) {
            writer.BeginArrayElement();
            writer.WriteAttribute("name", name);
            writer.WriteAttribute("kind", kind);
            writer.WriteAttribute("value", value);
            writer.EndArrayElement();
        };
        ASSERT_NO_FATAL_FAILURE(WriteStoreFile(_saves, 6, [&](ISerializer& writer) {
            entry(writer, "nan", 1, std::numeric_limits<double>::quiet_NaN());
            entry(writer, "long", 2, StringView(longText));
            entry(writer, TextOf(ScriptStoreLimits::kMaxNameBytes + 1), 0, true);
            entry(writer, "", 0, true);
            entry(writer, "kind of the future", 9, true);
            entry(writer, "fine", 0, true);
        }));

        ScriptStore store;
        Place(store, _saves);
        EXPECT_EQ(store.GetValues().size(), 1u);
        EXPECT_TRUE(Read<bool>(store, "fine"));
    }

    TEST_F(ScriptStoreTest, ClearDeletesTheFileAtOnce) {
        ScriptStore store;
        Place(store, _saves);
        ASSERT_TRUE(store.Set("best", 7.0).has_value());
        store.Flush(WriteDurability::Flushed);
        ASSERT_TRUE(IsFile(SlotFile()));

        store.Clear();
        EXPECT_FALSE(PathExists(SlotFile()));
        EXPECT_EQ(store.Get("best"), nullptr);
        store.Flush(WriteDurability::Synced);
        EXPECT_FALSE(PathExists(SlotFile()));
    }

    TEST_F(ScriptStoreTest, TheTwoSidesShareNothingAndASwitchWritesTheOneLeft) {
        ScriptStore store;
        Place(store, _saves);
        ASSERT_TRUE(store.Set("best", 1.0).has_value());

        store.UseSide(ScriptStoreSide::Test);
        EXPECT_TRUE(IsFile(SlotFile()));
        EXPECT_EQ(store.Get("best"), nullptr);
        ASSERT_TRUE(store.Set("best", 2.0).has_value());
        store.UseSide(ScriptStoreSide::Person);
        EXPECT_EQ(Read<double>(store, "best"), 1.0);

        ScriptStore later;
        Place(later, _saves);
        EXPECT_EQ(Read<double>(later, "best"), 1.0);
        later.UseSide(ScriptStoreSide::Test);
        EXPECT_EQ(Read<double>(later, "best"), 2.0);
    }

    TEST_F(ScriptStoreTest, TheTestSideIsClearedWhicheverSideIsInUse) {
        ScriptStore writer;
        Place(writer, _saves);
        ASSERT_TRUE(writer.Set("best", 1.0).has_value());
        writer.UseSide(ScriptStoreSide::Test);
        ASSERT_TRUE(writer.Set("best", 2.0).has_value());
        writer.Flush(WriteDurability::Flushed);
        const String persons = ReadFile(SlotFile());

        // A store that never read the test side deletes its file all the same
        ScriptStore store;
        Place(store, _saves);
        store.Clear(ScriptStoreSide::Test);
        EXPECT_FALSE(PathExists(SlotFile("scripts-test")));
        EXPECT_EQ(ReadFile(SlotFile()), persons);
        EXPECT_EQ(Read<double>(store, "best"), 1.0);
        store.UseSide(ScriptStoreSide::Test);
        EXPECT_EQ(store.Get("best"), nullptr);
    }

    TEST_F(ScriptStoreTest, ASwitchBeforeTheFirstUseAsksForNoLocation) {
        ScriptStore store;
        int32_t asked = 0;
        store.SetLocationResolver([&asked, directory = _saves] {
            ++asked;
            return ScriptStoreLocation{directory, "scripts"};
        });

        store.UseSide(ScriptStoreSide::Test);
        store.UseSide(ScriptStoreSide::Person);
        store.Flush(WriteDurability::Synced);

        EXPECT_EQ(asked, 0);
    }

    TEST_F(ScriptStoreTest, AStoreInMemoryKeepsBothSides) {
        ScriptStore store;
        ASSERT_TRUE(store.Set("best", 1.0).has_value());
        store.UseSide(ScriptStoreSide::Test);
        ASSERT_TRUE(store.Set("best", 2.0).has_value());

        store.UseSide(ScriptStoreSide::Person);
        EXPECT_EQ(Read<double>(store, "best"), 1.0);
        store.UseSide(ScriptStoreSide::Test);
        EXPECT_EQ(Read<double>(store, "best"), 2.0);
    }

    TEST_F(ScriptStoreTest, AStoreKeptToTheTestSideNeverTouchesThePersons) {
        {
            ScriptStore person;
            Place(person, _saves);
            ASSERT_TRUE(person.Set("best", 7.0).has_value());
            person.Flush(WriteDurability::Flushed);
        }
        ScriptStore store;
        Place(store, _saves);
        store.KeepToTestSide();
        store.UseSide(ScriptStoreSide::Person);  // what the end of a Play asks for

        EXPECT_EQ(store.GetSide(), ScriptStoreSide::Test);
        EXPECT_EQ(store.Get("best"), nullptr);
        ASSERT_TRUE(store.Set("best", 1.0).has_value());
        store.Clear(ScriptStoreSide::Person);
        EXPECT_EQ(store.Get("best"), nullptr);
        store.Flush(WriteDurability::Flushed);

        ScriptStore later;
        Place(later, _saves);
        EXPECT_EQ(Read<double>(later, "best"), 7.0);
    }

    TEST_F(ScriptStoreTest, TheFolderIsMadeAtTheFirstUse) {
        ScriptStore store;
        Place(store, _saves);
        store.Flush(WriteDurability::Synced);
        EXPECT_FALSE(PathExists(_saves));

        EXPECT_EQ(store.Get("best"), nullptr);
        EXPECT_TRUE(IsFolder(_saves));
    }

    TEST_F(ScriptStoreTest, OnlyAChangeIsWritten) {
        ScriptStore store;
        Place(store, _saves);
        ASSERT_TRUE(store.Set("best", 7.0).has_value());
        store.Flush(WriteDurability::Flushed);
        const uint64_t before = FileSyncCount();
        store.Flush(WriteDurability::Synced);
        EXPECT_GT(FileSyncCount(), before) << "what was only flushed is synced once";

        ASSERT_TRUE(RemoveFile(SlotFile().View()).has_value());
        ASSERT_TRUE(store.Set("best", 7.0).has_value());
        store.Flush(WriteDurability::Flushed);
        store.Flush(WriteDurability::Synced);
        EXPECT_FALSE(PathExists(SlotFile()));
    }

    TEST_F(ScriptStoreTest, TheLocationFollowsTheRun) {
        const auto userDirectory = [this](const char* application) { return _base / application; };
        const Path project = _base / "project";
        MakeDirectory(project);
        ScriptStoreSurroundings surroundings;
        surroundings.programPath = "bin/SomeApp.exe";

        const ScriptStoreLocation own = ResolveScriptStoreLocation(surroundings, userDirectory);
        EXPECT_EQ(own.directory.View(), (_base / "SomeApp" / "saves").View());
        EXPECT_EQ(own.slot, "scripts");

        surroundings.projectFolder = project;
        const ScriptStoreLocation ofProject = ResolveScriptStoreLocation(surroundings, userDirectory);
        EXPECT_EQ(ofProject.directory.View(), (_base / "Player" / "saves").View()) << "the player and the editor share it";
        EXPECT_NE(ofProject.slot, own.slot);
        surroundings.projectFolder = project / "." / "";
        EXPECT_EQ(ResolveScriptStoreLocation(surroundings, userDirectory).slot, ofProject.slot);
        surroundings.projectFolder = _base / "other";
        EXPECT_NE(ResolveScriptStoreLocation(surroundings, userDirectory).slot, ofProject.slot);
        surroundings.projectFolder = project;

        surroundings.contentOverlay = _base / "overlay";
        EXPECT_EQ(ResolveScriptStoreLocation(surroundings, userDirectory).directory.View(), (_base / "overlay" / "saves").View());

        surroundings.webDirectory = Path("/bagi/saves");
        EXPECT_EQ(ResolveScriptStoreLocation(surroundings, userDirectory).directory.View(), "/bagi/saves");

        surroundings.sessionRun = true;
        EXPECT_TRUE(ResolveScriptStoreLocation(surroundings, userDirectory).directory.Empty());

        const auto noUserDirectory = [](const char*) { return Path(); };
        EXPECT_TRUE(ResolveScriptStoreLocation(ScriptStoreSurroundings{}, noUserDirectory).directory.Empty());
    }

    TEST_F(ScriptStoreTest, APackedPageNamesItsSlotByTheProjectsName) {
        const auto userDirectory = [this](const char* application) { return _base / application; };
        const auto slotOf = [&userDirectory](const ScriptStoreSurroundings& surroundings) { return ResolveScriptStoreLocation(surroundings, userDirectory).slot; };
        // What every packed page says: the same folder for every project, and one save folder for the pages of an origin
        ScriptStoreSurroundings surroundings;
        surroundings.webDirectory = Path("/bagi/saves");
        surroundings.projectFolder = Path("/bagi/project");
        const String byFolder = slotOf(surroundings);

        surroundings.packedName = "Lantern Row";
        const String lanterns = slotOf(surroundings);
        surroundings.packedName = "Rain Barrel";
        const String barrel = slotOf(surroundings);

        EXPECT_NE(lanterns, barrel);
        EXPECT_NE(lanterns, byFolder);
        EXPECT_TRUE(SaveGameService::IsValidSlotName(lanterns));
    }

}  // namespace BECore::Tests
