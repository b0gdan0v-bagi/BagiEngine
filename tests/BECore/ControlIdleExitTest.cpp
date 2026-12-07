#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlIdleExit.h>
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
        // The answer of the call is itself in the journal, so the time starts at the check that sees it
        EXPECT_FALSE(idle.Update(service, kStart + kLimit * 4));
        EXPECT_TRUE(idle.Update(service, kStart + kLimit * 5));
    }

}  // namespace BECore::Tests
