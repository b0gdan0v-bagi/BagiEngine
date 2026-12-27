#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlIdleExit.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>
#include <Common/ControlTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;
        using TimePoint = std::chrono::steady_clock::time_point;

        constexpr std::chrono::seconds kLimit = 60s;
        /// Any moment: the rule only compares the times it is given
        constexpr TimePoint kStart = TimePoint(1000s);

        class SwitchedKind final : public IControlJobKind {
        public:
            [[nodiscard]] uint64_t GetOperation() const override {
                return operation;
            }

            [[nodiscard]] bool IsRunning() const override {
                return running;
            }

            void Read(ControlJobReading& reading) override {
                reading.state = running ? ControlJobState::Running : ControlJobState::Succeeded;
            }

            ControlJobLineWindow ReadLines(uint64_t, size_t, Vector<ControlJobLine>&) override {
                return {};
            }

            void Cancel() override {}

            uint64_t operation = 0;
            bool running = false;
        };

        void SetClients(ControlService& service, uint32_t clients) {
            service.SetServerStatus({.listening = true, .port = 1, .clients = clients});
        }

    }  // namespace

    TEST(ControlIdleExitTest, SaysToQuitAtTheLimitAndNotBefore) {
        ControlService service;
        ControlIdleExit idle(kLimit);
        EXPECT_FALSE(idle.Update(service, kStart));
        EXPECT_FALSE(idle.Update(service, kStart + kLimit - 1ms));
        EXPECT_TRUE(idle.Update(service, kStart + kLimit));
    }

    TEST(ControlIdleExitTest, NeverQuitsWithoutALimit) {
        ControlService service;
        ControlIdleExit unset;
        ControlIdleExit zero(0s);
        for (ControlIdleExit* idle : {&unset, &zero}) {
            EXPECT_FALSE(idle->Update(service, kStart));
            EXPECT_FALSE(idle->Update(service, kStart + 24h * 365));
        }
    }

    TEST(ControlIdleExitTest, AConnectedClientHoldsItAndTheTimeStartsAgainOnceItLeft) {
        ControlService service;
        ControlIdleExit idle(kLimit);
        EXPECT_FALSE(idle.Update(service, kStart));
        SetClients(service, 1);
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 3));
        SetClients(service, 0);
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 4 - 1ms));
        EXPECT_TRUE(idle.Update(service, kStart + kLimit * 4));
    }

    TEST(ControlIdleExitTest, AConnectionThatCameAndWentBetweenTwoChecksStartsTheTimeAgain) {
        ControlService service;
        ControlIdleExit idle(kLimit);
        EXPECT_FALSE(idle.Update(service, kStart));
        service.CloseConnectionClient(service.OpenConnectionClient());
        service.Drain();
        EXPECT_FALSE(idle.Update(service, kStart + kLimit));
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 2 - 1ms));
        EXPECT_TRUE(idle.Update(service, kStart + kLimit * 2));
    }

    TEST(ControlIdleExitTest, AQuietCallOfALocalClientStartsTheTimeAgain) {
        ControlService service;
        service.RegisterHandler("look", [](ControlCall& call) { call.Reply([](JsonWriter& writer) { writer.Null(); }); });
        service.DescribeMethod("look", {.summary = "reads", .quiet = true});
        const IntrusivePtr<ControlClient> agent = service.OpenLocalClient("agent");
        ControlIdleExit idle(kLimit);
        EXPECT_FALSE(idle.Update(service, kStart));
        service.Post(MakeRequestText(1, "look"), [](const String&) {}, agent);
        service.Drain();
        EXPECT_FALSE(idle.Update(service, kStart + kLimit));
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 2 - 1ms));
        EXPECT_TRUE(idle.Update(service, kStart + kLimit * 2));
    }

    TEST(ControlIdleExitTest, ARunningJobHoldsItAndTheTimeStartsAgainAfterItEnds) {
        ControlService service;
        SwitchedKind kind;
        const ControlJobKindHandle handle = service.Jobs().RegisterKind("export", kind);
        ControlIdleExit idle(kLimit);
        EXPECT_FALSE(idle.Update(service, kStart));
        kind.operation = 1;
        kind.running = true;
        ASSERT_TRUE(service.Jobs().Adopt("export", IntrusivePtr<ControlClient>(), 0).has_value());
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 3));
        kind.running = false;
        service.Jobs().Poll();
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 4 - 1ms));
        EXPECT_TRUE(idle.Update(service, kStart + kLimit * 4));
    }

    TEST(ControlIdleExitTest, APendingDeferredCallHoldsIt) {
        ControlService service;
        service.RegisterHandler("wait", [](ControlCall& call) { call.DeferFrames(1, [](ControlCall& done) { done.Reply([](JsonWriter& writer) { writer.Null(); }); }); });
        ControlIdleExit idle(kLimit);
        EXPECT_FALSE(idle.Update(service, kStart));
        service.Post(MakeRequestText(1, "wait"), [](const String&) {});
        service.Drain();
        ASSERT_TRUE(service.HasPendingCall());
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 3));
        service.EndFrame();
        ASSERT_FALSE(service.HasPendingCall());
        // The answer of the call is itself a use, so the time starts at the check that sees it
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 4));
        EXPECT_TRUE(idle.Update(service, kStart + kLimit * 5));
    }

}  // namespace BECore::Tests
