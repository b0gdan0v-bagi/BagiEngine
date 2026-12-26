// The record of the content files clients of the control API wrote (ControlService::FileTouches()).

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ControlFileTouchesTest : public ::testing::Test {
        protected:
            void SetUp() override {
                service.RegisterHandler("write", [this](ControlCall& call) {
                    service.ReportFileTouch(GetParamString(call.Params(), "path").value_or(String{}));
                    call.ReplyEmpty();
                });
            }

            void Write(StringView path, const IntrusivePtr<ControlClient>& client) {
                service.Post(MakeRequestText(1, "write", Format(R"({{"path":"{}"}})", path)), [](const String&) {}, client);
                service.Drain();
            }

            /// The paths of the record, the one changed longest ago first
            [[nodiscard]] Vector<String> Paths() const {
                Vector<String> paths;
                for (size_t i = 0; i < service.FileTouches().Size(); ++i) {
                    paths.push_back(service.FileTouches().At(i).path);
                }
                return paths;
            }

            ControlService service;
            IntrusivePtr<ControlClient> tool = service.OpenLocalClient("tool");
        };

    }  // namespace

    TEST_F(ControlFileTouchesTest, OnlyAWriteOfACallWithAClientIsRecorded) {
        const uint64_t before = service.FileTouches().GetVersion();

        service.ReportFileTouch("config/Outside.xml");
        Write("config/Engine.xml", {});
        Write("", tool);
        EXPECT_EQ(service.FileTouches().Size(), 0u);
        EXPECT_EQ(service.FileTouches().GetVersion(), before);

        Write("config/A.xml", tool);

        EXPECT_NE(service.FileTouches().GetVersion(), before);
        ASSERT_EQ(service.FileTouches().Size(), 1u);
        EXPECT_EQ(service.FileTouches().At(0).path, "config/A.xml");
        EXPECT_EQ(service.FileTouches().At(0).client.Get(), tool.Get());
    }

    TEST_F(ControlFileTouchesTest, AFileWrittenAgainMovesToTheNewestPlaceAndAFullRecordDropsTheOldest) {
        Write("a", tool);
        Write("b", tool);
        Write("a", tool);
        EXPECT_EQ(Paths(), (Vector<String>{"b", "a"}));

        for (size_t i = 0; i < ControlFileTouches::kCapacity - 1; ++i) {
            Write(Format("file_{}", i), tool);
        }

        ASSERT_EQ(service.FileTouches().Size(), ControlFileTouches::kCapacity);
        EXPECT_EQ(service.FileTouches().At(0).path, "a");
    }

    TEST_F(ControlFileTouchesTest, ASettledTouchStaysSettledUntilTheFileIsReportedAgain) {
        Write("a", tool);
        const uint64_t sequence = service.FileTouches().At(0).sequence;
        const uint64_t version = service.FileTouches().GetVersion();

        EXPECT_TRUE(service.FileTouches().Settle(sequence));
        EXPECT_TRUE(service.FileTouches().At(0).settled);
        EXPECT_NE(service.FileTouches().GetVersion(), version);

        Write("a", tool);
        EXPECT_FALSE(service.FileTouches().At(0).settled);
        EXPECT_FALSE(service.FileTouches().Settle(sequence)) << "the touch that was read is gone";
    }

}  // namespace BECore::Tests
