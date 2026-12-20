#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Common/Printers.h>
#include <Widgets/AppPanel/AppCommandForm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        AppCommandForm FormOf(AppCommandParamType type, bool required) {
            const Array<AppCommandParam, 1> params{{{"value", type, required, ""}}};
            return AppCommandForm(Span<const AppCommandParam>(params.data(), params.size()));
        }

        void Type(AppCommandForm& form, size_t field, StringView text) {
            char* buffer = form.GetFields()[field].text;
            ASSERT_LE(text.size(), kMaxCommandFieldLength);
            buffer[text.copy(buffer, text.size())] = '\0';
        }

        /// The arguments of a form of one parameter holding @p text, or the form's error line
        String Built(AppCommandParamType type, bool required, StringView text) {
            AppCommandForm form = FormOf(type, required);
            Type(form, 0, text);
            const auto built = form.BuildArguments();
            return built ? *built : built.error();
        }

    }  // namespace

    TEST(AppCommandFormTest, EveryTypeBecomesAMemberInTheOrderOfTheParameters) {
        const Array<AppCommandParam, 5> params{{{"label", AppCommandParamType::String, true, ""},
                                                {"seed", AppCommandParamType::Integer, true, ""},
                                                {"speed", AppCommandParamType::Number, false, ""},
                                                {"open", AppCommandParamType::Boolean, false, ""},
                                                {"hands", AppCommandParamType::Json, false, ""}}};
        AppCommandForm form(Span<const AppCommandParam>(params.data(), params.size()));
        Type(form, 0, "east \"1\"");
        Type(form, 1, " -9223372036854775807 ");
        Type(form, 2, "1.5e3");
        form.GetFields()[3].flag = true;
        Type(form, 4, R"({"a":[1,null]})");

        const auto built = form.BuildArguments();

        ASSERT_TRUE(built.has_value()) << built.error().c_str();
        EXPECT_EQ(*built, R"({"label":"east \"1\"","seed": -9223372036854775807 ,"speed":1.5e3,"open":true,"hands":{"a":[1,null]}})");
        JsonTape tape;
        EXPECT_TRUE(tape.Parse(*built).has_value());
    }

    TEST(AppCommandFormTest, AnEmptyOptionalFieldIsLeftOutAndASwitchIsAlwaysWritten) {
        EXPECT_EQ(Built(AppCommandParamType::String, false, ""), "{}");
        EXPECT_EQ(Built(AppCommandParamType::Integer, false, "  "), "{}");
        EXPECT_EQ(Built(AppCommandParamType::Number, false, ""), "{}");
        EXPECT_EQ(Built(AppCommandParamType::Json, false, " \t"), "{}");
        EXPECT_EQ(Built(AppCommandParamType::Boolean, false, ""), R"({"value":false})");
    }

    TEST(AppCommandFormTest, SpacesAreAValueOfAString) {
        EXPECT_EQ(Built(AppCommandParamType::String, true, "  "), R"({"value":"  "})");
    }

    TEST(AppCommandFormTest, AnEmptyRequiredFieldIsAnErrorThatNamesIt) {
        EXPECT_EQ(Built(AppCommandParamType::String, true, ""), "'value' is required");
        EXPECT_EQ(Built(AppCommandParamType::Integer, true, " "), "'value' is required");
        EXPECT_EQ(Built(AppCommandParamType::Number, true, ""), "'value' is required");
        EXPECT_EQ(Built(AppCommandParamType::Json, true, ""), "'value' is required");
    }

    TEST(AppCommandFormTest, ATextThatIsNotAnIntegerIsRefused) {
        for (const StringView text : {"1.5", "1e3", "abc", "+1", "01", "1 2", "9223372036854775808", "\"1\"", "true"}) {
            EXPECT_EQ(Built(AppCommandParamType::Integer, false, text), "'value' has to be an integer") << String(text).c_str();
        }
    }

    TEST(AppCommandFormTest, ATextThatIsNotAFiniteNumberIsRefused) {
        for (const StringView text : {"nan", "inf", "1e999", "-1e999", "x", ".5", "1.", "[1]", "\"1\""}) {
            EXPECT_EQ(Built(AppCommandParamType::Number, false, text), "'value' has to be a finite number") << String(text).c_str();
        }
    }

    TEST(AppCommandFormTest, AJsonTextThatDoesNotParseIsAOneLineError) {
        const String deep(kMaxCommandFieldLength, '[');
        for (const StringView text : {StringView("{"), StringView("[1,]"), StringView("tru"), StringView("1 2"), StringView("\"\x01\""), StringView(deep.data(), deep.size())}) {
            const String built = Built(AppCommandParamType::Json, false, text);
            EXPECT_TRUE(StringView(built.data(), built.size()).starts_with("'value' is not a JSON value: ")) << built.c_str();
            EXPECT_EQ(built.find('\n'), String::npos);
        }
    }

    TEST(AppCommandFormTest, BytesThatAreNotUtf8StillMakeValidArguments) {
        AppCommandForm form = FormOf(AppCommandParamType::String, true);
        Type(form, 0, "a\xff\xfe");

        const auto built = form.BuildArguments();

        ASSERT_TRUE(built.has_value());
        JsonTape tape;
        EXPECT_TRUE(tape.Parse(*built).has_value()) << built->c_str();
    }

}  // namespace BECore::Tests
