#include <BECore/Control/ControlService.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Physics/PhysicsDebugControl.h>
#include <Physics/PhysicsDebugDraw.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// A ControlService of its own over the switch of the process, which every case puts back
    class PhysicsDebugControlTest : public ::testing::Test {
    protected:
        void SetUp() override {
            before = PhysicsDebugDraw::GetInstance().GetOptions();
            PhysicsDebugDraw::GetInstance().GetOptions() = {};
            RegisterPhysicsDebugControl(service);
        }

        void TearDown() override {
            PhysicsDebugDraw::GetInstance().GetOptions() = before;
        }

        /// The answer's `result`, or a view that is not valid with the error code in @c lastError
        JsonView Call(StringView paramsText = {}) {
            reply = CallControlText(service, 1, "physics_debug_draw", paramsText);
            lastError = reply.Text().empty() ? String("no answer") : reply.ErrorCode();
            return reply.Result();
        }

        PhysicsDebugDrawOptions before;
        ControlService service;
        ControlReply reply;
        String lastError;
    };

    TEST_F(PhysicsDebugControlTest, ACallWithoutParamsReadsTheOptions) {
        PhysicsDebugDraw::GetInstance().GetOptions().bounds = true;

        const JsonView answer = Call();
        ASSERT_TRUE(answer.IsObject()) << lastError.c_str();
        EXPECT_EQ(BoolOf(answer, "enabled"), Optional<bool>(false));
        EXPECT_EQ(BoolOf(answer, "shapes"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(answer, "bounds"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(answer, "contacts"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(answer, "joints"), Optional<bool>(true));
    }

    TEST_F(PhysicsDebugControlTest, ACallSetsWhatItGivesAndLeavesTheRest) {
        const JsonView answer = Call(R"({"enabled":true,"joints":false})");
        ASSERT_TRUE(answer.IsObject()) << lastError.c_str();
        EXPECT_EQ(BoolOf(answer, "enabled"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(answer, "joints"), Optional<bool>(false));

        const PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
        EXPECT_TRUE(options.enabled);
        EXPECT_FALSE(options.joints);
        EXPECT_TRUE(options.shapes);
        EXPECT_FALSE(options.bounds);
        EXPECT_TRUE(options.contacts);
    }

    TEST_F(PhysicsDebugControlTest, AWrongTypeIsRefusedAndChangesNothing) {
        // The good param comes first: nothing is applied before every given one has been read
        for (const char* params : {R"({"enabled":true,"joints":1})", R"({"enabled":"true"})"}) {
            EXPECT_FALSE(Call(params).IsValid()) << params;
            EXPECT_EQ(lastError, "invalid_params") << params;
            const PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
            EXPECT_FALSE(options.enabled) << params;
            EXPECT_TRUE(options.joints) << params;
            EXPECT_TRUE(options.shapes) << params;
        }
    }

    TEST_F(PhysicsDebugControlTest, ANullParamIsLeftOut) {
        const JsonView answer = Call(R"({"enabled":true,"shapes":null})");
        ASSERT_TRUE(answer.IsObject()) << lastError.c_str();
        EXPECT_EQ(BoolOf(answer, "enabled"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(answer, "shapes"), Optional<bool>(true));
    }

}  // namespace BECore::Tests
