// `help` on the fields of `describe_type` (ControlService::SetFieldHelp, RegisterFieldHelpControl): present only while a lookup is set, never in `schema` or `list_types`.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/SchemaExport.h>
#include <BECore/FieldHelpTest.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/SceneEditor/FieldHelp.h>
#include <Widgets/SceneEditor/FieldHelpControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kProbe = "HelpProbeComponent";
        constexpr StringView kBase = "HelpProbeBase";
        constexpr StringView kCountHelp = "How many probes there are";
        constexpr StringView kSpeedHelp = "How fast a probe goes";

        /// The member `help` of the field called @p name in @p fields; empty when the field has none (or there is no such field)
        String HelpOf(JsonView fields, StringView name) {
            for (const JsonView field : fields.Items()) {
                if (StringOf(field, "name") == name) {
                    return StringOf(field, "help");
                }
            }
            return {};
        }

        bool HasField(JsonView fields, StringView name) {
            for (const JsonView field : fields.Items()) {
                if (StringOf(field, "name") == name) {
                    return true;
                }
            }
            return false;
        }

        class DescribeTypeFieldHelpTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                RegisterControlBuiltins(service);
            }

            void TearDown() override {
                UnregisterFieldHelpControl(service);
            }

            ControlReply Ask(StringView method, StringView paramsText = "{}") {
                return CallControlText(service, ++nextId, method, paramsText);
            }

            ControlReply Describe(StringView type) {
                return Ask("describe_type", Format(R"({{"name":"{}"}})", type));
            }

            void UseLookup() {
                service.SetFieldHelp([](StringView component, StringView field) {
                    if (component != kProbe) {
                        return StringView();
                    }
                    if (field == "count") {
                        return kCountHelp;
                    }
                    return field == "speed" ? kSpeedHelp : StringView();
                });
            }

            ControlService service;
            int64_t nextId = 0;
        };

        class FieldHelpControlTest : public DescribeTypeFieldHelpTest {
        protected:
            void SetUp() override {
                DescribeTypeFieldHelpTest::SetUp();
                MakeDirectory(_engine / "config");
                MakeDirectory(_game / "config");
                _files.AddContentRoot(_engine);
                _files.AddContentRoot(_game);
            }

            /// The two help files written, the table read from them and registered
            void RegisterOver(StringView engineEntries, StringView gameEntries) {
                WriteFile(_engine / "config" / "FieldHelpConfig.xml", Format("<root><entries>{}</entries></root>", engineEntries));
                WriteFile(_game / "config" / "GameFieldHelpConfig.xml", Format("<root><entries>{}</entries></root>", gameEntries));
                _files.Initialize();
                _help = FieldHelp(_files);
                _help.Reload();
                RegisterFieldHelpControl(service, _help);
            }

            TestTempFolder _folder{"DescribeHelp"};
            Path _engine{_folder.PathOf("engine")};
            Path _game{_folder.PathOf("game")};
            FileSystem _files;
            FieldHelp _help;
        };

    }  // namespace

    TEST_F(DescribeTypeFieldHelpTest, ALookupGivesHelpToTheFieldsOfFieldsAndAllFieldsThatItKnows) {
        UseLookup();

        const ControlReply reply = Describe(kProbe);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView own = MemberOf(reply.Result(), "fields");
        const JsonView all = MemberOf(reply.Result(), "allFields");
        EXPECT_EQ(HelpOf(own, "count"), kCountHelp);
        EXPECT_TRUE(HasField(own, "title"));
        EXPECT_EQ(HelpOf(own, "title"), "");
        EXPECT_EQ(HelpOf(all, "count"), kCountHelp);
        EXPECT_EQ(HelpOf(all, "speed"), kSpeedHelp) << "the field of a parent is asked with the described class";
        EXPECT_TRUE(HasField(all, "active"));
        EXPECT_EQ(HelpOf(all, "active"), "");
    }

    TEST_F(DescribeTypeFieldHelpTest, AFieldWithNoHelpHasNoHelpMember) {
        UseLookup();

        const ControlReply reply = Describe(kProbe);

        for (const JsonView field : MemberOf(reply.Result(), "allFields").Items()) {
            const String name = StringOf(field, "name");
            EXPECT_EQ(MemberOf(field, "help").IsValid(), name == "count" || name == "speed") << name.c_str();
        }
    }

    TEST_F(DescribeTypeFieldHelpTest, WithNoLookupTheAnswerIsTheOneItWasBeforeTheHelp) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        const TypeInfo* info = registry.Find(kProbe);
        ASSERT_NE(info, nullptr);

        const ControlReply reply = Describe(kProbe);

        EXPECT_EQ(String(reply.Result().Raw()), WrittenText(DescribeTypeSchema(*info, registry)));
        EXPECT_EQ(String(reply.Result().Raw()).find("\"help\""), String::npos);
    }

    TEST_F(DescribeTypeFieldHelpTest, SchemaAndListTypesNeverCarryTheHelp) {
        UseLookup();

        const ControlReply schema = Ask("schema");
        const ControlReply listed = Ask("list_types");
        EXPECT_EQ(String(schema.View().Raw()).find(kCountHelp.data()), String::npos);
        EXPECT_EQ(String(listed.View().Raw()).find(kCountHelp.data()), String::npos);
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        const TypeInfo* info = registry.Find(kProbe);
        ASSERT_NE(info, nullptr);
        EXPECT_EQ(WrittenText(MakeTypeSchemaEntry(*info, registry)).find(kCountHelp.data()), String::npos);
    }

    TEST_F(DescribeTypeFieldHelpTest, AClearedLookupStopsGivingTheHelp) {
        UseLookup();
        const ControlReply before = Describe(kProbe);
        ASSERT_NE(String(before.Result().Raw()).find(kCountHelp.data()), String::npos);

        service.SetFieldHelp({});

        const ControlReply after = Describe(kProbe);
        EXPECT_EQ(String(after.Result().Raw()).find(kCountHelp.data()), String::npos);
    }

    TEST_F(DescribeTypeFieldHelpTest, TheEnginesHelpFileAnswersThroughTheWidgetsRegistration) {
        FieldHelp help;
        help.Reload();
        RegisterFieldHelpControl(service, help);
        const FieldHelpAnswer expected = help.Find("ClickableComponent", "actionName");
        ASSERT_EQ(expected.source, FieldHelpSource::Engine) << "config/FieldHelpConfig.xml describes ClickableComponent.actionName";

        const ControlReply reply = Describe("ClickableComponent");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(HelpOf(MemberOf(reply.Result(), "allFields"), "actionName"), String(expected.text));
    }

    TEST_F(FieldHelpControlTest, TheGamesEntryWinsOverTheEnginesAndAParentsEntryAnswersItsChild) {
        RegisterOver(Format("<item component=\"{}\" field=\"count\" text=\"engine count\"/><item component=\"{}\" field=\"speed\" text=\"engine speed\"/>", kProbe, kBase),
                     Format("<item component=\"{}\" field=\"count\" text=\"game count\"/>", kProbe));

        const ControlReply reply = Describe(kProbe);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView all = MemberOf(reply.Result(), "allFields");
        EXPECT_EQ(HelpOf(all, "count"), "game count");
        EXPECT_EQ(HelpOf(all, "speed"), "engine speed");
    }

    TEST_F(FieldHelpControlTest, AFieldWhoseOnlyDescriptionIsItsTooltipAttributeHasNoHelp) {
        RegisterOver("", "");

        const ControlReply reply = Describe(kProbe);

        EXPECT_TRUE(HasField(MemberOf(reply.Result(), "allFields"), "speed"));
        EXPECT_EQ(String(reply.Result().Raw()).find("\"help\""), String::npos);
    }

}  // namespace BECore::Tests
