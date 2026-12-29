#include <BECore/GameManager/CoreManager.h>
#include <BECore/PanelShellScreen.h>
#include <BECore/Time/FrameDemand.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/Export/Upload/ExportUploadChoice.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr auto kConsole = "Console"_intern;
        constexpr auto kFiles = "AssetBrowser"_intern;
        constexpr auto kHistory = "History"_intern;

        const Vector<PanelCatalogEntry>& Panels() {
            static const Vector<PanelCatalogEntry> panels = {Listed(kConsole, PanelPlace::Bottom, 5), Listed(kFiles, PanelPlace::Left, 2), Listed(kHistory, PanelPlace::Window)};
            return panels;
        }

        class ToastRecorder : public SubscriptionHolder {
        public:
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            Vector<String> texts;

        private:
            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }
        };

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    class UserFileRetryTest : public ::testing::Test {
    protected:
        using Clock = UserFileRetry::Clock;

        void TearDown() override {
            CoreManager::GetFrameDemand().Reset();
        }

        [[nodiscard]] Path PathOf(StringView name) const {
            return _folder.Root() / name;
        }

        /// The @p number th try after the first
        [[nodiscard]] Clock::time_point Try(int number) const {
            return _start + UserFileRetry::kWait * number;
        }

        TestTempFolder _folder{"UserFileRetry"};
        Clock::time_point _start = Clock::now();
        ToastRecorder _toasts;
    };

    TEST_F(UserFileRetryTest, SettingsHeldAtLoadTakeTheStoredValuesAndKeepWhatWasChangedMeanwhile) {
        const Path file = PathOf(kPreferencesFileName);
        WriteFile(file, R"({"viewportGrid": true, "viewportGridStep": 64, "consoleHistory": ["stored"], "later": 1})");
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        EditorSettings settings(_folder.Root());
        settings.Load(Try(0));
        EditorPreferences preferences = settings.GetPreferences();
        EXPECT_FALSE(preferences.viewportGrid);
        preferences.fontScale = 1.5f;
        preferences.consoleHistory.push_back(String("typed"));
        settings.SetPreferences(preferences);
        EXPECT_FALSE(settings.SavePreferences(Try(0)));
        EXPECT_FALSE(settings.Retry(Try(1))) << "still held";

        lock.Unlock();
        EXPECT_FALSE(settings.Retry(Try(1))) << "the failed try is waited out";
        EXPECT_TRUE(settings.Retry(Try(2)));

        EXPECT_TRUE(settings.GetPreferences().viewportGrid);
        EXPECT_EQ(settings.GetPreferences().viewportGridStep, 64);
        EXPECT_FLOAT_EQ(settings.GetPreferences().fontScale, 1.5f);
        const Vector<String> history{String("stored"), String("typed")};
        EXPECT_EQ(settings.GetPreferences().consoleHistory, history);
        const String written = ReadFile(file);
        EXPECT_TRUE(Contains(written, "\"viewportGridStep\": 64")) << written.c_str();
        EXPECT_TRUE(Contains(written, "\"fontScale\": 1.5")) << written.c_str();
        EXPECT_TRUE(Contains(written, "\"later\": 1")) << written.c_str();
    }

    TEST_F(UserFileRetryTest, AHeldFileNothingWasChangedForIsTakenAndNotRewritten) {
        const Path file = PathOf(kHotkeysFileName);
        const String stored(R"({"bindings":{"later.command":"Ctrl+J"}})");
        WriteFile(file, stored);
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        EditorSettings settings(_folder.Root());
        settings.Load(Try(0));

        lock.Unlock();
        EXPECT_TRUE(settings.Retry(Try(1)));
        EXPECT_EQ(ReadFile(file), stored);
        EXPECT_FALSE(settings.Retry(Try(2))) << "nothing is left to do";
    }

    TEST_F(UserFileRetryTest, ASaveRefusedByAHeldFileReachesItAtTheNextTry) {
        const Path file = PathOf(kPreferencesFileName);
        WriteFile(file, R"({"viewportGrid": true})");
        EditorSettings settings(_folder.Root());
        settings.Load(Try(0));
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        EditorPreferences preferences = settings.GetPreferences();
        preferences.fontScale = 1.5f;
        settings.SetPreferences(preferences);
        EXPECT_FALSE(settings.SavePreferences(Try(0)));

        lock.Unlock();
        static_cast<void>(settings.Retry(Try(1)));

        const String written = ReadFile(file);
        EXPECT_TRUE(Contains(written, "\"fontScale\": 1.5")) << written.c_str();
        EXPECT_TRUE(Contains(written, "\"viewportGrid\": true")) << written.c_str();
    }

    // A retry runs on the main thread of a frame: it must not sit out a holder of the lock, nor be due again at once
    TEST_F(UserFileRetryTest, ARetryOverAHeldLockDoesNotWaitForItAndIsNotDueRightAfter) {
        const Path file = PathOf(kPreferencesFileName);
        WriteFile(file, "{}");
        EditorSettings settings(_folder.Root());
        settings.Load(Try(0));
        auto lock = EditorFileLock::Acquire(Path(Format("{}.lock", file.View())), kEditorFileLockRetryWaitMs);
        ASSERT_TRUE(lock.has_value()) << lock.error().c_str();
        Optional<EditorFileLock> held(std::move(*lock));
        EditorPreferences preferences = settings.GetPreferences();
        preferences.fontScale = 1.5f;
        settings.SetPreferences(preferences);
        EXPECT_FALSE(settings.SavePreferences(Try(0), kEditorFileLockRetryWaitMs));

        const Clock::time_point before = Clock::now();
        static_cast<void>(settings.Retry(Try(1)));
        // A lower bound of what a try that waits takes, not a speed limit: one that does not wait is nowhere near it
        EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(kEditorFileLockWaitMs));
        held.reset();

        static_cast<void>(settings.Retry(Try(1) + std::chrono::milliseconds(1)));
        EXPECT_EQ(ReadFile(file), "{}") << "the failed try is waited out";
        static_cast<void>(settings.Retry(Try(2)));
        const String written = ReadFile(file);
        EXPECT_TRUE(Contains(written, "\"fontScale\": 1.5")) << written.c_str();
    }

    TEST_F(UserFileRetryTest, ATroubleGivesOneToastHoweverManyTriesFail) {
        const Path file = PathOf(kPreferencesFileName);
        WriteFile(file, "{}");
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        EditorSettings settings(_folder.Root());
        settings.Load(Try(0));
        EXPECT_TRUE(_toasts.texts.empty()) << "nobody listens yet at a load";

        static_cast<void>(settings.Retry(Try(0)));
        EXPECT_FALSE(settings.SavePreferences(Try(0)));
        static_cast<void>(settings.Retry(Try(1)));
        static_cast<void>(settings.Retry(Try(2)));

        ASSERT_EQ(_toasts.texts.size(), 1u);
        EXPECT_TRUE(Contains(_toasts.texts[0], kPreferencesFileName)) << _toasts.texts[0].c_str();

        lock.Unlock();
        static_cast<void>(settings.Retry(Try(3)));
        LockedFile again(file);
        EXPECT_FALSE(settings.SavePreferences(Try(4)));
        static_cast<void>(settings.Retry(Try(4)));
        EXPECT_EQ(_toasts.texts.size(), 2u) << "a new trouble is told again";
    }

    TEST_F(UserFileRetryTest, PanelsHeldAtLoadAreNoFirstStartAndTheFileDiffersOnlyByWhatWasMoved) {
        const Path file = PathOf(kPanelsFileName);
        WriteFile(file, R"({"chat": false, "leftWidth": 0.3, "order": ["Console"], "panels": {"Console": {"open": true, "place": "Window"}}})");
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        PanelShellModel model(_folder.Root());
        EXPECT_FALSE(model.Load(Try(0)));
        EXPECT_FALSE(model.IsStartDue());
        model.SetPanels(AsSpan(Panels()));
        Screen screen(Panels());
        static_cast<void>(screen.Step(model));
        ASSERT_TRUE(model.Move(kHistory, PanelPlace::Bottom));
        static_cast<void>(screen.Step(model));
        EXPECT_FALSE(model.Save(Try(0)));

        lock.Unlock();
        EXPECT_TRUE(model.Retry(Try(1)));

        EXPECT_FALSE(model.IsChatShown());
        EXPECT_FLOAT_EQ(model.GetLeftWidth(), 0.3f);
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Window);
        EXPECT_EQ(model.GetPlace(kHistory), PanelPlace::Bottom);
        static_cast<void>(screen.Step(model));
        EXPECT_TRUE(screen.IsOpen(kConsole)) << "the screen follows what was read";
        EXPECT_TRUE(screen.IsOpen(kHistory));

        PanelShellModel next(_folder.Root());
        ASSERT_TRUE(next.Load(Try(1)));
        EXPECT_FALSE(next.IsChatShown());
        EXPECT_FLOAT_EQ(next.GetLeftWidth(), 0.3f);
        EXPECT_EQ(next.FindOpen(kConsole), Optional<bool>(true));
        EXPECT_EQ(next.GetPlace(kConsole), PanelPlace::Window);
        EXPECT_EQ(next.FindOpen(kHistory), Optional<bool>(true));
        EXPECT_EQ(next.FindOpen(kFiles), std::nullopt);
        const String written = ReadFile(file);
        EXPECT_LT(written.find("\"Console\""), written.find("\"History\"")) << written.c_str();
    }

    TEST_F(UserFileRetryTest, ARefusedPanelsSaveIsTriedAgain) {
        const Path file = PathOf(kPanelsFileName);
        WriteFile(file, R"({"chat": true})");
        PanelShellModel model(_folder.Root());
        ASSERT_TRUE(model.Load(Try(0)));
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        model.SetChatShown(false);
        EXPECT_FALSE(model.Save(Try(0)));
        EXPECT_FALSE(model.IsChanged()) << "the caller saves whenever this says so, which would be every frame";

        lock.Unlock();
        static_cast<void>(model.Retry(Try(1)));

        const String written = ReadFile(file);
        EXPECT_TRUE(Contains(written, "\"chat\": false")) << written.c_str();
    }

    TEST_F(UserFileRetryTest, TheChoiceToUploadOfAHeldFileIsTakenOnceItIsRead) {
        const Path file = PathOf("export.json");
        WriteFile(file, R"({"upload": true})");
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        ExportUploadChoice choice;
        EXPECT_FALSE(choice.Load(file, Try(0)));
        EXPECT_FALSE(choice.Store(false, Try(0)));

        lock.Unlock();
        EXPECT_TRUE(choice.Store(false, Try(1)));
    }

    TEST_F(UserFileRetryTest, ARefusedChoiceToUploadIsTriedAgain) {
        const Path file = PathOf("export.json");
        WriteFile(file, R"({"upload": false, "later": 1})");
        ExportUploadChoice choice;
        ASSERT_FALSE(choice.Load(file, Try(0)));
        LockedFile lock(file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        EXPECT_TRUE(choice.Store(true, Try(0)));

        lock.Unlock();
        EXPECT_TRUE(choice.Store(true, Try(1)));

        const String written = ReadFile(file);
        EXPECT_TRUE(Contains(written, "\"upload\": true")) << written.c_str();
        EXPECT_TRUE(Contains(written, "\"later\": 1")) << written.c_str();
    }

}  // namespace BECore::Tests
