// The canonical encoding behind HashSerializer: a stored format, so its hashes are pinned by literal values (Reflection/CanonicalSerializer.h).

#include <BECore/Reflection/HashSerializer.h>
#include <bit>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        // Every expected hash comes from a Python implementation of the encoding as CanonicalSerializer.h states it, never from the C++ under test

        template <typename TCalls>
        uint64_t HashOf(TCalls&& calls) {
            HashSerializer hash;
            calls(hash);
            return hash.Hash();
        }

    }  // namespace

    TEST(HashSerializer, NoCallIsTheOffsetBasis) {
        EXPECT_EQ(HashSerializer{}.Hash(), 0xcbf29ce484222325ull);
    }

    TEST(HashSerializer, IntegersKeepTheWidthOfTheirType) {
        const uint64_t hash = HashOf([](HashSerializer& s) {
            s.WriteAttribute("b", true);
            s.WriteAttribute("i8", int8_t{-2});
            s.WriteAttribute("u8", uint8_t{200});
            s.WriteAttribute("i16", int16_t{-300});
            s.WriteAttribute("u16", uint16_t{40000});
            s.WriteAttribute("i32", int32_t{-100000});
            s.WriteAttribute("u32", uint32_t{3000000000u});
            s.WriteAttribute("i64", int64_t{-5000000000});
            s.WriteAttribute("u64", uint64_t{18000000000000000000ull});
        });
        EXPECT_EQ(hash, 0x6fd7a31252961917ull);
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(HashSerializer, FloatsHashAsTheirBitsWithOneZeroAndOneNaN) {
        const uint64_t hash = HashOf([](HashSerializer& s) {
            s.Write("f", 1.5f);
            s.Write("d", -2.25);
            s.WriteAttribute("zf", -0.0f);
            s.WriteAttribute("zd", -0.0);
            s.WriteAttribute("nf", std::bit_cast<float>(uint32_t{0xffc00001u}));
            s.WriteAttribute("nd", std::bit_cast<double>(uint64_t{0xfff4000000000007ull}));
        });
        EXPECT_EQ(hash, 0x9637d01e9882d3eaull);
    }

    TEST(HashSerializer, TextsAndScopesAreWrittenWithTheirLengths) {
        const uint64_t hash = HashOf([](HashSerializer& s) {
            s.BeginObject("root");
            s.WriteAttribute("name", StringView("Гном"));
            s.Write("note", StringView());
            size_t count = 1;
            s.BeginArray("list", "item", count);
            s.BeginArrayElement();
            s.WriteAttribute("value", int32_t{7});
            s.EndArrayElement();
            s.EndArray();
            s.EndObject();
        });
        EXPECT_EQ(hash, 0x7dd48ad72007705full);
    }

    TEST(HashSerializer, BothZerosAndEveryNaNHashAlike) {
        const auto of = [](float value, double wide) {
            return HashOf([value, wide](HashSerializer& s) {
                s.WriteAttribute("f", value);
                s.WriteAttribute("d", wide);
            });
        };
        EXPECT_EQ(of(-0.0f, -0.0), of(0.0f, 0.0));
        EXPECT_EQ(of(-std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<double>::signaling_NaN()), of(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()));
        EXPECT_NE(of(0.0f, 0.0), of(std::numeric_limits<float>::denorm_min(), 0.0));
    }

    TEST(HashSerializer, CallKindsAndNamesAreToldApart) {
        const uint64_t attribute = HashOf([](HashSerializer& s) { s.WriteAttribute("a", int32_t{1}); });
        EXPECT_NE(attribute, HashOf([](HashSerializer& s) { s.Write("a", int32_t{1}); }));
        EXPECT_NE(attribute, HashOf([](HashSerializer& s) { s.WriteAttribute("b", int32_t{1}); }));
        EXPECT_NE(HashOf([](HashSerializer& s) { s.WriteAttribute("ab", StringView("c")); }), HashOf([](HashSerializer& s) { s.WriteAttribute("a", StringView("bc")); }));
        EXPECT_NE(HashOf([](HashSerializer& s) { s.BeginObject("a"); }), HashOf([](HashSerializer& s) {
                      size_t count = 0;
                      s.BeginArray("a", "item", count);
                  }));
    }
#pragma GCC diagnostic pop

    TEST(HashSerializer, TheElementNameAndTheCountOfAnArrayAreNoPartOfTheHash) {
        const auto of = [](StringView elementName, size_t announced) {
            return HashOf([elementName, announced](HashSerializer& s) {
                size_t count = announced;
                s.BeginArray("list", elementName, count);
                s.EndArray();
            });
        };
        EXPECT_EQ(of("item", 0), of("entry", 5));
    }

}  // namespace BECore::Tests
