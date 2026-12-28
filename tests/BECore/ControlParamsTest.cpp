// The checked readers of a call's params over a JsonView (Control/ControlParams.h) and the overloads of ReadControlFrames / ReadControlFrameSeconds
// that use them: what the `GetJson*` readers said for a DOM, a view says for a tape. A number past the double range is the one difference:
// the DOM refused the whole text at parse, the tape holds it and the reader refuses it.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A document and its tape; the tape borrows the text, so both live as long as the fixture
        class Params {
        public:
            explicit Params(StringView text) : _text(text) {
                EXPECT_TRUE(_tape.Parse(_text)) << _text.c_str();
            }

            Params(const Params&) = delete;
            Params& operator=(const Params&) = delete;

            [[nodiscard]] JsonView View() const {
                return JsonView(_tape, 0);
            }

        private:
            String _text;
            JsonTape _tape;
        };

    }  // namespace

    TEST(ControlParamsTest, FindParamTellsAnAbsentKeyFromAMemberAndAnyKindOfParamsFromAnObject) {
        const Params object(R"({"a":1,"b":null})");
        EXPECT_TRUE(FindParam(object.View(), "a"));
        EXPECT_TRUE(FindParam(object.View(), "b"));
        EXPECT_FALSE(FindParam(object.View(), "c"));

        for (const StringView text : {StringView("[1]"), StringView("5"), StringView("\"a\""), StringView("null")}) {
            const Params other(text);
            EXPECT_FALSE(FindParam(other.View(), "a")) << text.data();
            EXPECT_FALSE(GetParamInt(other.View(), "a"));
            EXPECT_FALSE(GetParamString(other.View(), "a"));
        }
        EXPECT_FALSE(FindParam(JsonView(), "a"));
        EXPECT_FALSE(GetParamBool(JsonView(), "a"));
    }

    TEST(ControlParamsTest, GetParamStringDecodesEscapesAndKeepsAnEmbeddedNul) {
        const Params params(R"({"plain":"abc","escaped":"a\n\"b\"é","nul":"x\u0000y","empty":"","number":1,"list":["a"]})");
        EXPECT_EQ(GetParamString(params.View(), "plain"), String("abc"));
        EXPECT_EQ(GetParamString(params.View(), "escaped"), String("a\n\"b\"\xC3\xA9"));
        const Optional<String> withNul = GetParamString(params.View(), "nul");
        ASSERT_TRUE(withNul);
        EXPECT_EQ(StringView(*withNul), StringView("x\0y", 3));
        EXPECT_EQ(GetParamString(params.View(), "empty"), String());

        EXPECT_FALSE(GetParamString(params.View(), "number"));
        EXPECT_FALSE(GetParamString(params.View(), "list"));
        EXPECT_FALSE(GetParamString(params.View(), "missing"));
    }

    TEST(ControlParamsTest, GetParamIntTakesOnlyAnIntegerThatFitsInt64) {
        const Params params(R"({"ok":42,"neg":-7,"zero":-0,"max":9223372036854775807,"min":-9223372036854775808,)"
                            R"("past":9223372036854775808,"huge":123456789012345678901234567890,"fraction":1.5,"exp":1e2,"text":"3","flag":true,"none":null})");
        EXPECT_EQ(GetParamInt(params.View(), "ok"), 42);
        EXPECT_EQ(GetParamInt(params.View(), "neg"), -7);
        EXPECT_EQ(GetParamInt(params.View(), "zero"), 0);
        EXPECT_EQ(GetParamInt(params.View(), "max"), INT64_MAX);
        EXPECT_EQ(GetParamInt(params.View(), "min"), INT64_MIN);

        for (const StringView key :
             {StringView("past"), StringView("huge"), StringView("fraction"), StringView("exp"), StringView("text"), StringView("flag"), StringView("none"), StringView("missing")}) {
            EXPECT_FALSE(GetParamInt(params.View(), key)) << key.data();
        }
    }

    TEST(ControlParamsTest, GetParamNumberTakesIntegersAndFloatsThatAreFinite) {
        const Params params(R"({"int":3,"float":2.5,"exp":1e2,"zero":-0,"big":123456789012345678901234567890,"inf":1e999,"ninf":-1e999,"text":"1","flag":false})");
        EXPECT_EQ(GetParamNumber(params.View(), "int"), 3.0);
        EXPECT_EQ(GetParamNumber(params.View(), "float"), 2.5);
        EXPECT_EQ(GetParamNumber(params.View(), "exp"), 100.0);
        const Optional<double> zero = GetParamNumber(params.View(), "zero");
        ASSERT_TRUE(zero);
        EXPECT_EQ(*zero, 0.0);
        const Optional<double> big = GetParamNumber(params.View(), "big");
        ASSERT_TRUE(big);
        EXPECT_NEAR(*big, 1.2345678901234568e29, 1e15);

        for (const StringView key : {StringView("inf"), StringView("ninf"), StringView("text"), StringView("flag"), StringView("missing")}) {
            EXPECT_FALSE(GetParamNumber(params.View(), key)) << key.data();
        }
    }

    TEST(ControlParamsTest, GetParamBoolTakesOnlyABoolean) {
        const Params params(R"({"yes":true,"no":false,"one":1,"text":"true","none":null})");
        EXPECT_EQ(GetParamBool(params.View(), "yes"), true);
        EXPECT_EQ(GetParamBool(params.View(), "no"), false);
        for (const StringView key : {StringView("one"), StringView("text"), StringView("none"), StringView("missing")}) {
            EXPECT_FALSE(GetParamBool(params.View(), key)) << key.data();
        }
    }

    TEST(ControlParamsTest, AKeyWrittenWithAnEscapeIsFound) {
        const Params params(R"({"frames":4})");
        EXPECT_EQ(GetParamInt(params.View(), "frames"), 4);
    }

    TEST(ControlParamsTest, RefuseInvalidParamsCarriesTheCodeAndTheMessage) {
        const std::expected<void, ControlError> refused = RefuseInvalidParams("no");
        ASSERT_FALSE(refused);
        EXPECT_EQ(refused.error().code, ControlErrors::kInvalidParams);
        EXPECT_EQ(refused.error().message, String("no"));
    }

    TEST(ControlParamsTest, FindGivenParamTakesANullForLeftOut) {
        const Params params(R"({"a":false,"b":null})");
        EXPECT_TRUE(FindGivenParam(params.View(), "a"));
        EXPECT_FALSE(FindGivenParam(params.View(), "b"));
        EXPECT_FALSE(FindGivenParam(params.View(), "c"));
    }

    TEST(ControlParamsTest, ReadOptionalParamIsEmptyWhenLeftOutAndReadsAValueOfItsType) {
        const Params params(R"({"flag":true,"count":3,"ratio":1.5,"name":"a","none":null})");
        for (const StringView key : {StringView("none"), StringView("missing")}) {
            const auto read = ReadOptionalParam<String>(params.View(), key);
            ASSERT_TRUE(read) << key.data();
            EXPECT_FALSE(read->has_value()) << key.data();
        }
        EXPECT_EQ(ReadOptionalParam<bool>(params.View(), "flag").value(), true);
        EXPECT_EQ(ReadOptionalParam<int64_t>(params.View(), "count").value(), 3);
        EXPECT_EQ(ReadOptionalParam<double>(params.View(), "count").value(), 3.0);
        EXPECT_EQ(ReadOptionalParam<float>(params.View(), "ratio").value(), 1.5f);
        EXPECT_EQ(ReadOptionalParam<String>(params.View(), "name").value(), String("a"));
    }

    TEST(ControlParamsTest, ReadOptionalParamRefusesAnotherTypeAndNamesTheKey) {
        const Params params(R"({"text":"1","number":1.5,"big":1e300,"low":-1e300,"inf":1e999})");
        const auto message = [](const auto& read) { return read ? String("accepted") : read.error().message; };
        EXPECT_EQ(message(ReadOptionalParam<bool>(params.View(), "text")), String("'text' has to be a boolean"));
        EXPECT_EQ(message(ReadOptionalParam<int64_t>(params.View(), "number")), String("'number' has to be an integer"));
        EXPECT_EQ(message(ReadOptionalParam<double>(params.View(), "text")), String("'text' has to be a number"));
        EXPECT_EQ(message(ReadOptionalParam<String>(params.View(), "number")), String("'number' has to be a string"));
        EXPECT_EQ(message(ReadOptionalParam<double>(params.View(), "inf")), String("'inf' has to be a number"));
        EXPECT_EQ(message(ReadOptionalParam<float>(params.View(), "big")), String("'big' has to be a number"));
        EXPECT_EQ(message(ReadOptionalParam<float>(params.View(), "low")), String("'low' has to be a number"));
        EXPECT_TRUE(ReadOptionalParam<double>(params.View(), "big"));
    }

    TEST(ControlParamsTest, ReadParamIntKeepsBothEndsOfItsRange) {
        const Params params(R"({"low":-2,"high":5,"under":-3,"over":6,"text":"1","none":null})");
        EXPECT_EQ(ReadParamInt(params.View(), "low", 0, -2, 5).value(), -2);
        EXPECT_EQ(ReadParamInt(params.View(), "high", 0, -2, 5).value(), 5);
        EXPECT_EQ(ReadParamInt(params.View(), "none", 4, -2, 5).value(), 4);
        EXPECT_EQ(ReadParamInt(params.View(), "missing", 4, -2, 5).value(), 4);
        for (const StringView key : {StringView("under"), StringView("over"), StringView("text")}) {
            const auto read = ReadParamInt(params.View(), key, 0, -2, 5);
            ASSERT_FALSE(read) << key.data();
            EXPECT_EQ(read.error().code, ControlErrors::kInvalidParams);
            EXPECT_EQ(read.error().message, Format("'{}' has to be an integer from -2 to 5", key));
        }
    }

    TEST(ControlParamsTest, ReadParamCountTakesTheFallbackForAnAbsentKeyOnlyAndRefusesNull) {
        const Params params(R"({"ok":2,"under":0,"over":4,"none":null})");
        EXPECT_EQ(ReadParamCount(params.View(), "ok", 1, 1, 3).value(), 2u);
        EXPECT_EQ(ReadParamCount(params.View(), "missing", 1, 1, 3).value(), 1u);
        for (const StringView key : {StringView("under"), StringView("over"), StringView("none")}) {
            EXPECT_FALSE(ReadParamCount(params.View(), key, 1, 1, 3)) << key.data();
        }
    }

    TEST(ControlParamsTest, ReadControlFramesOverAViewGivesTheFallbackForAnAbsentKeyAndRefusesWhatIsNotInRange) {
        const Params absent(R"({})");
        const auto fallback = ReadControlFrames(absent.View(), "frames", 7);
        ASSERT_TRUE(fallback);
        EXPECT_EQ(*fallback, 7u);

        const Params set(R"({"frames":12})");
        EXPECT_EQ(*ReadControlFrames(set.View(), "frames", 1), 12u);
        const Params limit(R"({"frames":36000})");
        EXPECT_EQ(*ReadControlFrames(limit.View(), "frames", 1), kMaxStepFrames);

        for (const StringView text : {StringView(R"({"frames":0})"), StringView(R"({"frames":36001})"), StringView(R"({"frames":-1})"), StringView(R"({"frames":1.5})"),
                                      StringView(R"({"frames":"3"})"), StringView(R"({"frames":null})"), StringView(R"({"frames":99999999999999999999})")}) {
            const Params bad(text);
            const auto frames = ReadControlFrames(bad.View(), "frames", 1);
            ASSERT_FALSE(frames) << text.data();
            EXPECT_EQ(frames.error().code, ControlErrors::kInvalidParams) << text.data();
        }
    }

    TEST(ControlParamsTest, ReadControlFrameSecondsOverAViewGivesTheDefaultForAnAbsentKeyAndRefusesWhatIsNotInRange) {
        const Params absent(R"({})");
        EXPECT_TRUE(ReadControlFrameSeconds(absent.View()));

        const Params set(R"({"dt":0.125})");
        EXPECT_EQ(*ReadControlFrameSeconds(set.View()), 0.125);
        const Params zero(R"({"dt":0})");
        EXPECT_EQ(*ReadControlFrameSeconds(zero.View()), 0.0);

        for (const StringView text : {StringView(R"({"dt":-1})"), StringView(R"({"dt":1e999})"), StringView(R"({"dt":"x"})"), StringView(R"({"dt":true})"), StringView(R"({"dt":1000000})")}) {
            const Params bad(text);
            const auto seconds = ReadControlFrameSeconds(bad.View());
            ASSERT_FALSE(seconds) << text.data();
            EXPECT_EQ(seconds.error().code, ControlErrors::kInvalidParams) << text.data();
        }
    }

    TEST(ControlParamsTest, AClientTextIsShownCutBetweenCharactersAndOnOneLine) {
        String cyrillic = "a";  // one byte in front, so the byte limit falls inside a two-byte letter
        for (int i = 0; i < 100; ++i) {
            cyrillic += "\xD0\xB6";
        }
        const String shown = ShownClientText(cyrillic);
        ASSERT_TRUE(StringView(shown).ends_with("..."));
        const StringView kept = StringView(shown).substr(0, shown.size() - 3);
        EXPECT_EQ(kept.size() % 2, 1u) << shown.c_str();
        EXPECT_EQ(ShownClientText("first\nsecond"), "first?second");
    }

}  // namespace BECore::Tests
