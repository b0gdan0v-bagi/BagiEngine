#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/UI/UIWindows.h>
#include <Common/Printers.h>
#include <Events/SubscriptionHolder.h>
#include <Events/UIWindowEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Every event of the windows as one line each ("+shop", "+reward:gold", "-shop"), and what a case wants done on one of them
        class Listener : public SubscriptionHolder {
        public:
            Listener() {
                Subscribe<UIWindowEvents::UIWindowOpenedEvent, &Listener::OnOpened>(this);
                Subscribe<UIWindowEvents::UIWindowClosedEvent, &Listener::OnClosed>(this);
            }

            Vector<String> lines;
            MoveOnlyFunction<void(StringView line)> onLine;

        private:
            void OnOpened(const UIWindowEvents::UIWindowOpenedEvent& event) {
                Note(event.value.Empty() ? "+{}"_format(event.window.ToStringView()) : "+{}:{}"_format(event.window.ToStringView(), event.value.ToStringView()));
            }

            void OnClosed(const UIWindowEvents::UIWindowClosedEvent& event) {
                Note("-{}"_format(event.window.ToStringView()));
            }

            void Note(const String& line) {
                lines.push_back(line);
                if (onLine) {
                    onLine(StringView(line));
                }
            }
        };

        class UIWindowsTest : public ::testing::Test {
        protected:
            void TearDown() override {
                Windows().Clear();
            }

            static UIWindows& Windows() {
                return CoreManager::GetUIWindows();
            }

            /// The stack, bottom first, as "a,b"
            static String Stack() {
                String out;
                for (const UIOpenWindow& open : Windows().GetStack()) {
                    if (!out.empty()) {
                        out += ",";
                    }
                    const StringView name = open.window.ToStringView();
                    out.append(name.data(), name.size());
                }
                return out;
            }
        };

        const PoolString kA = "a"_intern;
        const PoolString kB = "b"_intern;
        const PoolString kC = "c"_intern;
        const PoolString kReward = "reward"_intern;

    }  // namespace

    TEST_F(UIWindowsTest, TheStackClosesFromTheTop) {
        Windows().Open(kA);
        Windows().Open(kB);
        Windows().Open(kC);
        EXPECT_EQ(Stack(), "a,b,c");
        EXPECT_EQ(Windows().GetTop(), kC);

        EXPECT_TRUE(Windows().CloseTop());
        EXPECT_TRUE(Windows().CloseTop());
        EXPECT_EQ(Stack(), "a");
        EXPECT_TRUE(Windows().CloseTop());
        EXPECT_FALSE(Windows().CloseTop());
        EXPECT_TRUE(Windows().GetTop().Empty());
    }

    TEST_F(UIWindowsTest, OpeningAnOpenWindowRaisesItAndKeepsItsSerial) {
        Windows().Open(kA);
        Windows().Open(kB);
        const uint32_t serial = Windows().Find(kA)->serial;

        Listener listener;
        Windows().Open(kA);
        EXPECT_EQ(Stack(), "b,a");
        EXPECT_EQ(Windows().Find(kA)->serial, serial);
        EXPECT_TRUE(listener.lines.empty());

        const uint64_t version = Windows().GetVersion();
        Windows().Open(kA);
        EXPECT_EQ(Windows().GetVersion(), version) << "the window on top is not opened again";

        EXPECT_TRUE(Windows().Close(kA));
        Windows().Open(kA);
        EXPECT_NE(Windows().Find(kA)->serial, serial);
    }

    TEST_F(UIWindowsTest, AWindowInTheMiddleCanBeClosed) {
        Windows().Open(kA);
        Windows().Open(kB);
        Windows().Open(kC);
        EXPECT_TRUE(Windows().Close(kB));
        EXPECT_EQ(Stack(), "a,c");
        EXPECT_FALSE(Windows().Close(kB));
    }

    TEST_F(UIWindowsTest, TheQueueShowsOneAtATimeAndTheNextOnClose) {
        Listener listener;
        Windows().Enqueue(kReward, "gold"_intern);
        Windows().Enqueue(kReward, "gems"_intern);
        Windows().Enqueue(kB);
        EXPECT_EQ(Stack(), "reward");
        EXPECT_EQ(Windows().GetQueue().size(), 2u);
        const uint32_t first = Windows().Find(kReward)->serial;

        // A window that was opened directly does not hold the queue, and closing it brings nothing
        Windows().Open(kA);
        EXPECT_TRUE(Windows().Close(kA));
        EXPECT_EQ(Stack(), "reward");

        EXPECT_TRUE(Windows().Close(kReward));
        EXPECT_EQ(Stack(), "reward");
        EXPECT_NE(Windows().Find(kReward)->serial, first) << "the same id from the queue is another opening";
        EXPECT_TRUE(Windows().CloseTop());
        EXPECT_EQ(Stack(), "b");
        EXPECT_TRUE(Windows().GetQueue().empty());

        const Vector<String> expected = {"+reward:gold", "+a", "-a", "-reward", "+reward:gems", "-reward", "+b"};
        EXPECT_EQ(listener.lines, expected);
    }

    TEST_F(UIWindowsTest, AQueuedPopUpOpensOnTopOfWhatIsOpen) {
        Windows().Open(kA);
        Windows().Enqueue(kB);
        EXPECT_EQ(Stack(), "a,b");
    }

    TEST_F(UIWindowsTest, TheQueueTakesOverAWindowThatIsOpenAlready) {
        Windows().Open(kReward);
        Windows().Open(kA);
        Listener listener;
        Windows().Enqueue(kReward, "gold"_intern);
        Windows().Enqueue(kB);
        EXPECT_EQ(Stack(), "a,reward") << "the second entry waits for the first";
        const Vector<String> expected = {"+reward:gold"};
        EXPECT_EQ(listener.lines, expected);

        EXPECT_TRUE(Windows().Close(kReward));
        EXPECT_EQ(Stack(), "a,b");
    }

    TEST_F(UIWindowsTest, ClearDropsTheStackAndTheQueueWithNoEvents) {
        Windows().Open(kA);
        Windows().Enqueue(kB);
        Windows().Enqueue(kC);
        Listener listener;
        const uint64_t version = Windows().GetVersion();

        Windows().Clear();

        EXPECT_TRUE(Windows().GetStack().empty());
        EXPECT_TRUE(Windows().GetQueue().empty());
        EXPECT_GT(Windows().GetVersion(), version);
        EXPECT_TRUE(listener.lines.empty());
    }

    TEST_F(UIWindowsTest, AHandlerMayOpenAndCloseAndItsEventsComeAfterThoseBefore) {
        Windows().Enqueue(kReward);
        Windows().Enqueue(kB);
        Listener listener;
        listener.onLine = [](StringView line) {
            if (line == "-reward") {
                // The next pop-up is in the model already, though its event is still to come
                EXPECT_EQ(Windows().GetTop(), kB);
                EXPECT_TRUE(Windows().Close(kB));
                Windows().Open(kC);
                EXPECT_EQ(Windows().GetTop(), kC);
            }
        };

        EXPECT_TRUE(Windows().Close(kReward));

        const Vector<String> expected = {"-reward", "+b", "-b", "+c"};
        EXPECT_EQ(listener.lines, expected);
        EXPECT_EQ(Stack(), "c");
    }

    TEST_F(UIWindowsTest, ClearInAHandlerDropsTheEventsThatAreNotDeliveredYet) {
        Windows().Enqueue(kReward);
        Windows().Enqueue(kB);
        Listener listener;
        listener.onLine = [](StringView line) {
            if (line == "-reward") {
                Windows().Clear();
                Windows().Open(kC);
            }
        };

        EXPECT_TRUE(Windows().Close(kReward));

        const Vector<String> expected = {"-reward", "+c"};
        EXPECT_EQ(listener.lines, expected);
    }

}  // namespace BECore::Tests
