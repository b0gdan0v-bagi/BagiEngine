// A write that fails part way (tests/Common/DiskFull.h) under the stores a run cannot do without: the script store, the save slots and
// the state of the telemetry. POSIX only: Windows has no limit of the size of a file.
#if !defined(_WIN32)

#include <BECore/File/File.h>
#include <BECore/Save/SaveGame.h>
#include <BECore/Save/SaveTestSupport.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Telemetry/TelemetrySpool.h>
#include <BECore/TelemetryTestSupport.h>
#include <Common/DiskFull.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr SaveSchema kSchema{"DiskFull", 1, 1};
        constexpr StringView kInstall = "0123456789abcdef0123456789abcdef";

        /// Sizes around a write of @p size bytes: nothing fits, a part fits, all of it fits
        Vector<size_t> LimitsAround(size_t size) {
            return {0, 1, size / 3, size / 2, size - 1, size, size + 1};
        }

        size_t SizeOf(const Path& path) {
            const Optional<FileInfo> info = GetFileInfo(path);
            EXPECT_TRUE(info.has_value()) << path.CStr();
            return info.has_value() ? static_cast<size_t>(info->size) : 0;
        }

        void Place(ScriptStore& store, const Path& directory, StringView slot = "scripts") {
            store.SetLocationResolver([directory, slot = String(slot)] { return ScriptStoreLocation{directory, slot}; });
        }

        void SetOldValues(ScriptStore& store) {
            EXPECT_TRUE(store.Set("best", 1.0).has_value());
            EXPECT_TRUE(store.Set("player", StringView("Ann")).has_value());
        }

        void SetNewValues(ScriptStore& store) {
            const String text(200, 'n');
            EXPECT_TRUE(store.Set("best", 2.0).has_value());
            EXPECT_TRUE(store.Set("story", StringView(text)).has_value());
        }

        /// What a fresh run reads: the old values as a whole or the new ones as a whole
        void ExpectStored(const Path& directory, double best, bool hasStory) {
            ScriptStore store;
            Place(store, directory);
            const ScriptStoreValue* held = store.Get("best");
            ASSERT_NE(held, nullptr);
            ASSERT_NE(std::get_if<double>(held), nullptr);
            EXPECT_EQ(*std::get_if<double>(held), best);
            EXPECT_NE(store.Get("player"), nullptr);
            EXPECT_EQ(store.Get("story") != nullptr, hasStory);
        }

        std::expected<void, SaveError> SaveText(SaveGameService& service, StringView slot, StringView text) {
            return service.Save(slot, kSchema, [text](ISerializer& writer) { writer.WriteAttribute("text", text); });
        }

        String LoadText(SaveGameService& service, StringView slot) {
            String text;
            const auto info = service.Load(slot, kSchema, [&text](IDeserializer& reader) { reader.ReadAttribute("text", text); });
            EXPECT_TRUE(info.has_value());
            return text;
        }

    }  // namespace

    class DiskFullTest : public SaveFolderTest {
    protected:
        Path SlotFile(StringView slot) const {
            return _saves / Format("{}.save", slot);
        }

        Path StateFile(const Path& directory) const {
            return directory / TelemetrySpool::kFolderName / TelemetrySpool::kStateFileName;
        }
    };

    TEST_F(DiskFullTest, AScriptStoreKeepsTheOldValuesOrTheNewAsAWhole) {
        {
            ScriptStore measure;
            Place(measure, _saves, "measure");
            SetOldValues(measure);
            SetNewValues(measure);
            measure.Flush(WriteDurability::Flushed);
        }
        const size_t size = SizeOf(SlotFile("measure"));
        ASSERT_GT(size, 3u);

        for (const size_t limit : LimitsAround(size)) {
            SCOPED_TRACE(Format("limit {} of {}", limit, size).c_str());
            const bool fits = limit >= size;
            MakeEmptyDirectory(_saves);
            ScriptStore store;
            Place(store, _saves);
            SetOldValues(store);
            store.Flush(WriteDurability::Synced);
            SetNewValues(store);

            LogRecorder log;
            {
                DiskFull full(limit);
                store.Flush(WriteDurability::Synced);
            }
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"ScriptStore:"}), fits ? 0u : 1u);
            EXPECT_FALSE(PathExists(_saves / "scripts.save.tmp"));
            ASSERT_NO_FATAL_FAILURE(ExpectStored(_saves, fits ? 2.0 : 1.0, fits));

            store.Flush(WriteDurability::Synced);
            ASSERT_NO_FATAL_FAILURE(ExpectStored(_saves, 2.0, true));
        }
    }

    TEST_F(DiskFullTest, AFailedFlushedWriteOfTheScriptStoreWaitsForTheNextChange) {
        ScriptStore store;
        Place(store, _saves);
        SetOldValues(store);
        store.Flush(WriteDurability::Flushed);
        const size_t oldSize = SizeOf(SlotFile("scripts"));
        SetNewValues(store);
        {
            DiskFull full(oldSize / 2);
            store.Flush(WriteDurability::Flushed);
        }
        store.Flush(WriteDurability::Flushed);
        ASSERT_NO_FATAL_FAILURE(ExpectStored(_saves, 1.0, false));

        ASSERT_TRUE(store.Set("best", 3.0).has_value());
        store.Flush(WriteDurability::Flushed);
        ASSERT_NO_FATAL_FAILURE(ExpectStored(_saves, 3.0, true));
    }

    TEST_F(DiskFullTest, ASaveSlotKeepsTheOldStateOrTheNewAsAWhole) {
        SaveGameService service(_fileSystem);
        ASSERT_TRUE(service.Initialize(_saves));
        const String newText(300, 'n');
        ASSERT_TRUE(SaveText(service, "measure", newText).has_value());
        const size_t size = SizeOf(SlotFile("measure"));
        ASSERT_GT(size, 3u);

        for (const size_t limit : LimitsAround(size)) {
            SCOPED_TRACE(Format("limit {} of {}", limit, size).c_str());
            const bool fits = limit >= size;
            ASSERT_TRUE(SaveText(service, "slot", "old").has_value());

            std::expected<void, SaveError> saved;
            {
                DiskFull full(limit);
                saved = SaveText(service, "slot", newText);
            }
            ASSERT_EQ(saved.has_value(), fits);
            if (!saved) {
                EXPECT_EQ(saved.error().kind, SaveErrorKind::WriteFailed);
            }
            EXPECT_FALSE(PathExists(_saves / "slot.save.tmp"));
            EXPECT_EQ(LoadText(service, "slot"), fits ? newText : String("old"));

            ASSERT_TRUE(SaveText(service, "slot", newText).has_value());
            EXPECT_EQ(LoadText(service, "slot"), newText);
        }
    }

    TEST_F(DiskFullTest, ATelemetryStateKeepsTheOldAnswerOrTheNewAsAWhole) {
        const TelemetryState before{.consent = TelemetryConsent::Granted, .install = String(kInstall)};
        const TelemetryState after{.consent = TelemetryConsent::Denied, .forget = {String(kInstall), String(kInstall)}};
        TelemetrySpool measure(_base / "measure");
        ASSERT_TRUE(measure.SaveState(after));
        const size_t size = SizeOf(StateFile(_base / "measure"));
        ASSERT_GT(size, 3u);

        for (const size_t limit : LimitsAround(size)) {
            SCOPED_TRACE(Format("limit {} of {}", limit, size).c_str());
            const bool fits = limit >= size;
            TelemetrySpool spool(_saves);
            ASSERT_TRUE(spool.SaveState(before));

            bool saved = false;
            {
                DiskFull full(limit);
                saved = spool.SaveState(after);
            }
            EXPECT_EQ(saved, fits);
            EXPECT_FALSE(PathExists(_saves / TelemetrySpool::kFolderName / "state.json.tmp"));
            const TelemetryState read = spool.LoadState();
            EXPECT_EQ(read.consent, fits ? after.consent : before.consent);
            EXPECT_EQ(read.install, fits ? after.install : before.install);
            EXPECT_EQ(read.forget.size(), fits ? after.forget.size() : before.forget.size());

            ASSERT_TRUE(spool.SaveState(after));
            EXPECT_EQ(spool.LoadState().consent, after.consent);
        }
    }

    TEST_F(DiskFullTest, AConsentWithdrawnOnAFullDiskIsNotReadBackAsGranted) {
        TelemetrySpool measure(_base / "measure");
        ASSERT_TRUE(measure.SaveState(TelemetryState{.consent = TelemetryConsent::Denied, .install = String(kInstall)}));
        const size_t size = SizeOf(StateFile(_base / "measure"));
        ASSERT_GT(size, 3u);

        for (const size_t limit : LimitsAround(size)) {
            SCOPED_TRACE(Format("limit {} of {}", limit, size).c_str());
            MakeEmptyDirectory(_saves);
            TelemetryTestClock clock;
            Telemetry running;
            running.Open(MakeTelemetryOptions(clock, {}, _saves));
            running.SetConsent(TelemetryConsent::Granted);
            {
                DiskFull full(limit);
                running.SetConsent(TelemetryConsent::Denied);
            }
            // Opened while the first one lives, as after a process that was killed and never wrote again
            Telemetry next;
            next.Open(MakeTelemetryOptions(clock, {}, _saves));
            EXPECT_EQ(next.GetConsent(), limit >= size ? TelemetryConsent::Denied : TelemetryConsent::NotAsked);
        }
    }

}  // namespace BECore::Tests

#endif
