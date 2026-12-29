// What XmlDeserializer makes of a text without strict values, and what XmlSerializer writes: both are what content and save files
// already hold, so a number here moves only with the format.

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/Printers.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        template <typename T>
        struct LenientCase {
            const char* text;
            T expected;
        };

        /// `<root a="TEXT"><e>TEXT</e></root>`: the same text as an attribute and as a child element
        void Load(XmlDeserializer& deserializer, const char* text) {
            const String xml = Format("<root a=\"{}\"><e>{}</e></root>", text, text);
            EXPECT_TRUE(deserializer.LoadFromString(StringView(xml)));
        }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        template <typename T, size_t N>
        void ExpectLenient(const LenientCase<T> (&cases)[N]) {
            for (const LenientCase<T>& testCase : cases) {
                SCOPED_TRACE(testCase.text);
                XmlDeserializer deserializer;
                Load(deserializer, testCase.text);

                T fromElement = static_cast<T>(42);
                EXPECT_TRUE(deserializer.Read("e", fromElement));
                EXPECT_EQ(fromElement, testCase.expected);

                T fromAttribute = static_cast<T>(42);
                EXPECT_TRUE(deserializer.ReadAttribute("a", fromAttribute));
                EXPECT_EQ(fromAttribute, testCase.expected);

                EXPECT_FALSE(deserializer.HasErrors());
            }
        }

        template <typename T>
        void ExpectMissingKey() {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<root/>"));

            T value = static_cast<T>(1);
            EXPECT_FALSE(deserializer.ReadAttribute("a", value));
            EXPECT_EQ(value, static_cast<T>(1));
            EXPECT_FALSE(deserializer.HasErrors());

            EXPECT_FALSE(deserializer.Read("e", value));
            EXPECT_EQ(value, static_cast<T>(1));
            ASSERT_EQ(deserializer.GetErrors().size(), 1u);
            EXPECT_EQ(deserializer.GetErrors()[0].path, "e");
            EXPECT_EQ(deserializer.GetErrors()[0].errorMessage, "Element not found");
        }

        /// Strict values refuse the text for the element and for the attribute alike
        template <typename T>
        void ExpectStrictRefusal() {
            XmlDeserializer deserializer;
            deserializer.SetStrictValues(true);
            Load(deserializer, "abc");

            T value = static_cast<T>(1);
            EXPECT_FALSE(deserializer.Read("e", value));
            EXPECT_FALSE(deserializer.ReadAttribute("a", value));
            EXPECT_EQ(value, static_cast<T>(1));
            EXPECT_EQ(deserializer.GetErrors().size(), 2u);
        }

        template <typename T>
        void ExpectWritten(T value, StringView expected) {
            XmlSerializer serializer;
            serializer.Write("e", value);
            serializer.WriteAttribute("a", value);

            const pugi::xml_node& root = serializer.GetRootNode();
            EXPECT_EQ(StringView(root.child("e").text().get()), expected);
            EXPECT_EQ(StringView(root.attribute("a").value()), expected);
        }
#pragma GCC diagnostic pop

    }  // namespace

    TEST(XmlLenientValuesTest, BoolIsTrueOnlyForTrueAndOne) {
        // Narrower than pugi's as_bool, which looks at the first character alone
        const LenientCase<bool> cases[] = {{"true", true}, {"1", true},  {"false", false}, {"0", false},     {"True", false}, {"yes", false}, {"t", false},
                                           {"10", false},  {"2", false}, {" true", false}, {"true ", false}, {"abc", false},  {"", false}};
        ExpectLenient(cases);
    }

    TEST(XmlLenientValuesTest, SignedIntegers) {
        const LenientCase<int8_t> small[] = {{"-128", int8_t{-128}}, {" +7", int8_t{7}},   {"0x10", int8_t{16}}, {"12abc", int8_t{12}},       {"1.5", int8_t{1}},         {"abc", int8_t{0}},
                                             {"", int8_t{0}},        {"200", int8_t{-56}}, {"-200", int8_t{56}}, {"99999999999", int8_t{-1}}, {"-99999999999", int8_t{0}}};
        ExpectLenient(small);

        const LenientCase<int16_t> medium[] = {{"-32768", int16_t{-32768}}, {"abc", int16_t{0}},          {"40000", int16_t{-25536}},
                                               {"-40000", int16_t{25536}},  {"99999999999", int16_t{-1}}, {"-99999999999", int16_t{0}}};
        ExpectLenient(medium);

        // A value out of the 32 bit range stops at its end
        const LenientCase<int32_t> wide[] = {{"-2147483648", INT32_MIN}, {"2147483647", INT32_MAX}, {"abc", 0}, {"99999999999", INT32_MAX}, {"-99999999999", INT32_MIN}};
        ExpectLenient(wide);

        const LenientCase<int64_t> widest[] = {{"-9223372036854775808", INT64_MIN}, {"9223372036854775807", INT64_MAX},  {"99999999999", int64_t{99999999999}}, {"abc", int64_t{0}},
                                               {"99999999999999999999", INT64_MAX}, {"-99999999999999999999", INT64_MIN}};
        ExpectLenient(widest);
    }

    TEST(XmlLenientValuesTest, UnsignedIntegers) {
        // A negative text stops at zero, one over the 32 bit range at its end, and a narrow type keeps the low bits
        const LenientCase<uint8_t> small[] = {{"255", uint8_t{255}}, {"0x10", uint8_t{16}}, {"abc", uint8_t{0}}, {"300", uint8_t{44}}, {"-1", uint8_t{0}}, {"99999999999", uint8_t{255}}};
        ExpectLenient(small);

        const LenientCase<uint16_t> medium[] = {{"65535", uint16_t{65535}}, {"abc", uint16_t{0}}, {"70000", uint16_t{4464}}, {"-1", uint16_t{0}}, {"99999999999", uint16_t{65535}}};
        ExpectLenient(medium);

        const LenientCase<uint32_t> wide[] = {{"4294967295", UINT32_MAX}, {"abc", 0u}, {"-1", 0u}, {"99999999999", UINT32_MAX}};
        ExpectLenient(wide);

        const LenientCase<uint64_t> widest[] = {
            {"18446744073709551615", UINT64_MAX}, {"99999999999", uint64_t{99999999999}}, {"abc", uint64_t{0}}, {"-1", uint64_t{0}}, {"99999999999999999999", UINT64_MAX}};
        ExpectLenient(widest);
    }

    TEST(XmlLenientValuesTest, FloatingPoint) {
        const float floatInfinity = std::numeric_limits<float>::infinity();
        const LenientCase<float> narrow[] = {{"116.67", 116.67f}, {" -2.5", -2.5f}, {"1.5abc", 1.5f}, {"0x10", 16.0f}, {"abc", 0.0f}, {"", 0.0f}, {"1e999", floatInfinity}, {"-inf", -floatInfinity}};
        ExpectLenient(narrow);

        const double doubleInfinity = std::numeric_limits<double>::infinity();
        const LenientCase<double> wide[] = {{"0.1", 0.1}, {"-1e300", -1e300}, {"abc", 0.0}, {"", 0.0}, {"1e999", doubleInfinity}};
        ExpectLenient(wide);

        XmlDeserializer deserializer;
        Load(deserializer, "nan");
        float value = 0.0f;
        EXPECT_TRUE(deserializer.ReadAttribute("a", value));
        EXPECT_TRUE(std::isnan(value));
    }

    TEST(XmlLenientValuesTest, MissingKey) {
        ExpectMissingKey<bool>();
        ExpectMissingKey<int8_t>();
        ExpectMissingKey<uint8_t>();
        ExpectMissingKey<int16_t>();
        ExpectMissingKey<uint16_t>();
        ExpectMissingKey<int32_t>();
        ExpectMissingKey<uint32_t>();
        ExpectMissingKey<int64_t>();
        ExpectMissingKey<uint64_t>();
        ExpectMissingKey<float>();
        ExpectMissingKey<double>();
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(XmlLenientValuesTest, MissingTextKey) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString("<root/>"));

        String text = "kept";
        PoolString pooled = "kept"_intern;
        EXPECT_FALSE(deserializer.ReadAttribute("a", text));
        EXPECT_FALSE(deserializer.ReadAttribute("a", pooled));
        EXPECT_FALSE(deserializer.HasErrors());

        EXPECT_FALSE(deserializer.Read("e", text));
        EXPECT_FALSE(deserializer.Read("e", pooled));
        EXPECT_EQ(deserializer.GetErrors().size(), 2u);
        EXPECT_EQ(text, "kept");
        EXPECT_EQ(pooled, "kept"_intern);
    }
#pragma GCC diagnostic pop

    TEST(XmlLenientValuesTest, EveryNumberAndBoolIsStrictWhenAsked) {
        ExpectStrictRefusal<bool>();
        ExpectStrictRefusal<int8_t>();
        ExpectStrictRefusal<uint8_t>();
        ExpectStrictRefusal<int16_t>();
        ExpectStrictRefusal<uint16_t>();
        ExpectStrictRefusal<int32_t>();
        ExpectStrictRefusal<uint32_t>();
        ExpectStrictRefusal<int64_t>();
        ExpectStrictRefusal<uint64_t>();
        ExpectStrictRefusal<float>();
        ExpectStrictRefusal<double>();
    }

    TEST(XmlLenientValuesTest, WrittenText) {
        ExpectWritten(true, "true");
        ExpectWritten(false, "false");
        ExpectWritten(int8_t{-128}, "-128");
        ExpectWritten(uint8_t{255}, "255");
        ExpectWritten(int16_t{-32768}, "-32768");
        ExpectWritten(uint16_t{65535}, "65535");
        ExpectWritten(int32_t{INT32_MIN}, "-2147483648");
        ExpectWritten(uint32_t{UINT32_MAX}, "4294967295");
        ExpectWritten(int64_t{INT64_MIN}, "-9223372036854775808");
        ExpectWritten(uint64_t{UINT64_MAX}, "18446744073709551615");
        ExpectWritten(116.67f, "116.67");
        ExpectWritten(-0.0f, "-0");
        ExpectWritten(1e20f, "1e+20");
        ExpectWritten(0.1, "0.1");
        ExpectWritten(1.0 / 3.0, "0.3333333333333333");
        ExpectWritten("a text", "a text");
        // A view into a longer text is written by its length
        ExpectWritten(StringView("cut here", 3), "cut");
        ExpectWritten("pooled"_intern, "pooled");
    }

}  // namespace BECore::Tests
