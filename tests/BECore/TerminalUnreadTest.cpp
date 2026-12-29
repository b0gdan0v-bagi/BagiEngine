// `terminal.json` that cannot be read now: it is not written over, and its chats stay beside the ones made meanwhile.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Terminal/TerminalChatsHost.h>
#include <Widgets/Terminal/TerminalSettings.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kStored = R"({"launcher":"claude","chats":[{"id":1,"kind":"shell","title":"Old 1","slot":1},{"id":2,"kind":"shell","title":"Old 2","slot":1}],"nextChatId":3})";

        TerminalChatsSnapshot NewChat() {
            return TerminalChatsSnapshot{{{1, TerminalLauncherKind::Shell, "New"}}, 2};
        }

        Vector<String> Titles(const Vector<TerminalRestoredChat>& chats) {
            Vector<String> titles;
            for (const TerminalRestoredChat& chat : chats) {
                titles.push_back(chat.title);
            }
            return titles;
        }

        bool IdsAreDistinct(const Vector<TerminalRestoredChat>& chats) {
            Vector<TerminalChatId> ids;
            for (const TerminalRestoredChat& chat : chats) {
                ids.push_back(chat.id);
            }
            eastl::sort(ids.begin(), ids.end());
            return eastl::adjacent_find(ids.begin(), ids.end()) == ids.end();
        }

        class ToastCounter : public SubscriptionHolder {
        public:
            ToastCounter() {
                Subscribe<EditorToastEvent, &ToastCounter::OnToast>(this);
            }

            size_t count = 0;

        private:
            void OnToast(const EditorToastEvent& /*event*/) {
                ++count;
            }
        };

    }  // namespace

    class TerminalUnreadTest : public ::testing::Test {
    protected:
        void TearDown() override {
            TerminalChatsHost::DestroyInstance();
            CoreManager::GetFrameDemand().Reset();
        }

        TestTempFolder _folder{"TerminalUnread"};
        Path _file = _folder.Root() / kTerminalSettingsFile;
    };

    TEST_F(TerminalUnreadTest, ChatsOfAFileHeldAtOpenStayBesideTheNewOnes) {
        WriteFile(_file, kStored);
        LockedFile lock(_file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        TerminalChatStore store;
        const TerminalSettings opened = store.Open(_file);
        EXPECT_TRUE(opened.unread);
        EXPECT_TRUE(opened.chats.empty());

        lock.Unlock();
        // The new chat has the id of a stored one, which the run could not know
        ASSERT_TRUE(store.Write(NewChat(), std::nullopt));

        const TerminalSettings written = LoadTerminalSettings(_file);
        EXPECT_EQ(Titles(written.chats), (Vector<String>{"New", "Old 1", "Old 2"}));
        EXPECT_TRUE(IdsAreDistinct(written.chats));
        for (const TerminalRestoredChat& chat : written.chats) {
            EXPECT_LT(chat.id, written.nextChatId);
        }
        EXPECT_EQ(written.launcher, TerminalLauncherKind::Claude) << "nothing was picked here";

        ASSERT_TRUE(store.Write(TerminalChatsSnapshot{{}, 2}, std::nullopt));
        EXPECT_EQ(Titles(LoadTerminalSettings(_file).chats), (Vector<String>{"Old 1", "Old 2"})) << "closing the new chat drops it alone";
    }

    TEST_F(TerminalUnreadTest, AFileHeldAtAWriteIsLeftAsItIsAndWrittenLater) {
        WriteFile(_file, kStored);
        TerminalChatStore store;
        TerminalSettings opened = store.Open(_file);
        ASSERT_EQ(opened.chats.size(), 2u);
        LockedFile lock(_file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        opened.chats.pop_back();
        EXPECT_FALSE(store.Write(TerminalChatsSnapshot{opened.chats, opened.nextChatId}, TerminalLauncherKind::Gemini));

        lock.Unlock();
        EXPECT_EQ(ReadFile(_file), String(kStored));
        ASSERT_TRUE(store.Write(TerminalChatsSnapshot{opened.chats, opened.nextChatId}, TerminalLauncherKind::Gemini));
        EXPECT_EQ(Titles(LoadTerminalSettings(_file).chats), (Vector<String>{"Old 1"}));
        EXPECT_EQ(LoadTerminalSettings(_file).launcher, TerminalLauncherKind::Gemini);
    }

    TEST_F(TerminalUnreadTest, ChatsPastTheLimitOfOneEditorStayInTheFile) {
        TerminalSettings stored;
        for (TerminalChatId id = 1; id <= kMaxTerminalChats; ++id) {
            stored.chats.push_back({id, TerminalLauncherKind::Shell, "Old"});
        }
        stored.nextChatId = kMaxTerminalChats + 1;
        ASSERT_TRUE(WriteTerminalSettings(_file, stored));
        LockedFile lock(_file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        {
            TerminalChatStore held;
            static_cast<void>(held.Open(_file));
            lock.Unlock();
            ASSERT_TRUE(held.Write(NewChat(), std::nullopt));
        }

        TerminalChatStore next;
        const TerminalSettings opened = next.Open(_file);
        EXPECT_EQ(opened.chats.size(), kMaxTerminalChats);
        ASSERT_TRUE(next.Write(TerminalChatsSnapshot{opened.chats, opened.nextChatId}, std::nullopt));
        const TerminalSettings written = LoadTerminalSettings(_file);
        EXPECT_EQ(written.chats.size(), kMaxTerminalChats + 1);
        EXPECT_TRUE(IdsAreDistinct(written.chats));
    }

    TEST_F(TerminalUnreadTest, TheHostTriesARefusedWriteAgainAndTellsOnce) {
        using Clock = UserFileRetry::Clock;
        const Clock::time_point start = Clock::now();
        const ToastCounter toasts;
        WriteFile(_file, kStored);
        LockedFile lock(_file);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        TerminalChatsHost& host = TerminalChatsHost::GetInstance();
        host.Open(_file, start);
        ASSERT_TRUE(host.GetChats().Add(TerminalLauncherKind::Shell));
        host.Update(start);
        host.Update(start + UserFileRetry::kWait);
        EXPECT_EQ(toasts.count, 1u);

        lock.Unlock();
        EXPECT_EQ(ReadFile(_file), String(kStored));
        // No chat changes any more: the retry alone writes
        host.Update(start + UserFileRetry::kWait * 2);
        EXPECT_EQ(LoadTerminalSettings(_file).chats.size(), 3u);
    }

}  // namespace BECore::Tests
