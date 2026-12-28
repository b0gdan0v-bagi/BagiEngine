// A program that ignores the hang-up is waited for off the main thread: a close, a restart and the end of the chat list.

#include <BECore/TerminalViewText.h>
#include <Common/TempPath.h>
#include <Common/TestShell.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <chrono>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Long beside what a call that does not wait takes, so the limits below hold on a loaded machine
        constexpr uint32_t kLongGraceMs = 4000;
        constexpr std::chrono::milliseconds kNoWaitLimit{kLongGraceMs / 2};
        constexpr size_t kStubbornChats = 3;

        /// Says `ready` once the hang-up is ignored, then stays until it is killed
        Vector<String> IgnoresTheHangUp() {
#if defined(SDL_PLATFORM_WINDOWS)
            return {String(BAGI_PTY_PROBE_PATH), String("ignore-close")};
#else
            return TestShellArguments("trap '' HUP; echo ready; while :; do sleep 0.1; done");
#endif
        }

        std::chrono::milliseconds TimeOf(FunctionRef<void()> call) {
            const auto begin = std::chrono::steady_clock::now();
            call();
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin);
        }

        class TerminalChatsEndingTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _chats = MakeUnique<TerminalChats>();
                _chats->SetWorkingDirectory(_folder.PathOf("."));
                _chats->SetKillGraceMs(kLongGraceMs);
                _chats->SetProgram(IgnoresTheHangUp());
                _chats->SetEnvironmentSource([this]() -> Optional<McpTerminalEnvironment> {
                    ++_issued;
                    return McpTerminalEnvironment{"http://127.0.0.1:1/mcp", "token", Format("terminal-{}", _issued), 1};
                });
                _chats->SetServerState([] { return McpServerState{true, 1}; });
                _chats->SetRevokeSink([](StringView) {});
            }

            TerminalChatId BeginStubborn() {
                const std::expected<TerminalChatId, String> added = _chats->Add(TerminalLauncherKind::Shell);
                EXPECT_TRUE(added);
                const TerminalChatId id = added ? *added : 0;
                EXPECT_EQ(_chats->Begin(id), TerminalBeginResult::Started);
                EXPECT_TRUE(WaitUntil([&] {
                    _chats->Update();
                    return RunsText(_chats->GetSession(id)->GetView()).find("ready") != String::npos;
                }));
                return id;
            }

            // Destroyed after the chats, whose programs sit in it
            TestTempFolder _folder{"terminal_chats_ending"};
            int _issued = 0;
            UniquePtr<TerminalChats> _chats;
        };

        TEST_F(TerminalChatsEndingTest, ACloseReturnsAtOnceAndTheProgramIsDroppedOnceItHasEnded) {
            const TerminalChatId id = BeginStubborn();

            EXPECT_LT(TimeOf([&] { EXPECT_TRUE(_chats->Close(id)); }), kNoWaitLimit);

            EXPECT_EQ(_chats->GetCount(), 0u);
            EXPECT_EQ(_chats->GetEndingCount(), 1u);
            EXPECT_TRUE(WaitUntil([&] {
                _chats->Update();
                return _chats->GetEndingCount() == 0;
            }));
        }

        TEST_F(TerminalChatsEndingTest, ARestartReturnsAtOnce) {
            const TerminalChatId id = BeginStubborn();

            EXPECT_LT(TimeOf([&] { EXPECT_EQ(_chats->Begin(id), TerminalBeginResult::Started); }), kNoWaitLimit);

            EXPECT_EQ(_chats->Find(id)->phase, TerminalSessionPhase::Running);
            EXPECT_EQ(_chats->GetEndingCount(), 1u);
        }

        TEST_F(TerminalChatsEndingTest, TheEndOfTheListWaitsForItsProgramsAllAtOnce) {
            for (size_t i = 0; i < kStubbornChats; ++i) {
                BeginStubborn();
            }

            // One after another they would take `kStubbornChats` graces
            EXPECT_LT(TimeOf([&] { _chats.reset(); }), std::chrono::milliseconds(2 * kLongGraceMs));
        }

    }  // namespace

}  // namespace BECore::Tests
