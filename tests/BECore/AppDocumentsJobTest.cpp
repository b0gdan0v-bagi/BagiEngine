#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlService.h>
#include <BECore/TestAppDocument.h>
#include <Common/ControlTestSupport.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppDocuments/AppDocumentsModel.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// `editor_command` over the Documents model and one document whose `fill` is a job
        class AppDocumentsJobTest : public ::testing::Test, public SubscriptionHolder {
        protected:
            void SetUp() override {
                IntrusivePtr<TestAppDocument> added = New<TestAppDocument>("number"_intern);
                added->hasOperation = true;
                added->files[String("first")] = 1;
                document = added.Get();
                ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(added)));
                ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(StringView("number/first")));

                model = New<AppDocumentsModel>();
                model->Initialize();
                Subscribe<EditorCommandEvent, &AppDocumentsJobTest::OnCommand>(this);

                for (const EditorCommand& row : GetEditorCommands()) {
                    rows.push_back(row);
                }
                rows.push_back({"number.add"_intern, EditorCommandCategory::App, "Add", std::nullopt, false});
                rows.push_back({"number.fill"_intern, EditorCommandCategory::App, "Fill", std::nullopt, false});
                RegisterEditorCommandControl(service, [this] { return Span<const EditorCommand>(rows.data(), rows.size()); }, [] { return Vector<String>(); });
                RegisterJobsControl(service);
            }

            void TearDown() override {
                UnregisterEditorCommandControl(service);
                model.Reset();
                AppDocuments::DestroyInstance();
            }

            ControlReply Call(StringView method, StringView params) {
                return CallControlText(service, ++lastId, method, params);
            }

            /// Posts `editor_command` and lets the frame it was deferred to end
            ControlReply Run(StringView params) {
                ControlReply reply;
                service.Post(MakeRequestText(++lastId, "editor_command", params), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
                service.Drain();
                service.EndFrame();
                return reply;
            }

            String State(StringView jobId) {
                const String params = Format(R"({{"id":"{}"}})", jobId);
                const ControlReply reply = Call("job_status", StringView(params));
                return String(StringOf(reply.Result(), "state"));
            }

            ControlService service;
            Vector<EditorCommand> rows;
            TestAppDocument* document = nullptr;
            IntrusivePtr<AppDocumentsModel> model;
            int64_t lastId = 0;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                model->RunCommand(event.commandId.ToStringView(), StringView(event.argument));
            }
        };

    }  // namespace

    TEST_F(AppDocumentsJobTest, ACommandThatStartsAnOperationAnswersItsJobWhichEndsWithIt) {
        const ControlReply ran = Run(R"({"id":"number.fill"})");
        ASSERT_TRUE(ran.IsOk()) << ran.Text().data();
        const String job = String(StringOf(ran.Result(), "job"));
        ASSERT_FALSE(job.empty()) << ran.Text().data();

        EXPECT_EQ(State(StringView(job)), "running");
        document->operation.End(ControlJobState::Succeeded);
        service.EndFrame();
        EXPECT_EQ(State(StringView(job)), "succeeded");
    }

    TEST_F(AppDocumentsJobTest, ARunThatStartsNothingHasNoJob) {
        document->operation.Start();  // a person's run is under way
        const ControlReply refused = Run(R"({"id":"number.fill"})");
        ASSERT_TRUE(refused.IsOk()) << refused.Text().data();
        EXPECT_FALSE(refused.Result().Find("job")) << refused.Text().data();

        const ControlReply added = Run(R"({"id":"number.add","argument":"2"})");
        ASSERT_TRUE(added.IsOk()) << added.Text().data();
        EXPECT_FALSE(added.Result().Find("job")) << added.Text().data();
        EXPECT_EQ(document->GetValue(), 3);

        document->operation.End(ControlJobState::Succeeded);
        AppDocuments::GetInstance().RequestClose();
        AppDocuments::GetInstance().AnswerDiscard();
        const ControlReply closed = Run(R"({"id":"number.fill"})");
        ASSERT_TRUE(closed.IsOk()) << closed.Text().data();
        EXPECT_FALSE(closed.Result().Find("job")) << closed.Text().data();
    }

    TEST_F(AppDocumentsJobTest, ASecondRunIsASecondJobAndCancelReachesTheOperation) {
        const ControlReply first = Run(R"({"id":"number.fill"})");
        const String firstJob = String(StringOf(first.Result(), "job"));
        document->operation.End(ControlJobState::Succeeded);
        service.EndFrame();

        const ControlReply second = Run(R"({"id":"number.fill"})");
        const String secondJob = String(StringOf(second.Result(), "job"));
        ASSERT_FALSE(secondJob.empty()) << second.Text().data();
        EXPECT_NE(secondJob, firstJob);

        const String params = Format(R"({{"id":"{}"}})", secondJob);
        const ControlReply cancelled = Call("job_cancel", StringView(params));
        ASSERT_TRUE(cancelled.IsOk()) << cancelled.Text().data();
        EXPECT_EQ(document->operation.cancels, 1);
        EXPECT_EQ(State(StringView(secondJob)), "cancelled");
        EXPECT_EQ(State(StringView(firstJob)), "succeeded");
    }

    TEST_F(AppDocumentsJobTest, AJobOutlivesTheEditorsWidgetsAndTheDocumentsEndCancelsIt) {
        const ControlReply ran = Run(R"({"id":"number.fill"})");
        const String job = String(StringOf(ran.Result(), "job"));
        ASSERT_FALSE(job.empty()) << ran.Text().data();

        UnregisterEditorCommandControl(service);  // the Play run mode
        service.EndFrame();
        EXPECT_EQ(State(StringView(job)), "running");

        model.Reset();
        AppDocuments::DestroyInstance();
        service.EndFrame();
        EXPECT_EQ(State(StringView(job)), "cancelled");
    }

}  // namespace BECore::Tests
