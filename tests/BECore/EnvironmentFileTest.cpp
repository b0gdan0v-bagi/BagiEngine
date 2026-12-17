#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <BECore/Utils/Sha256.h>
#include <Common/Printers.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr size_t kWordBytes = 4;
        constexpr size_t kVersionOffset = 1 * kWordBytes;
        constexpr size_t kWidthOffset = 2 * kWordBytes;
        constexpr size_t kHeightOffset = 3 * kWordBytes;
        constexpr size_t kLevelsOffset = 4 * kWordBytes;
        constexpr size_t kKeyLengthOffset = 5 * kWordBytes;
        constexpr size_t kHeaderBytes = 6 * kWordBytes;
        constexpr StringView kKey = "env cook test key";

        /// A small valid environment: 8 x 4 with the levels 8 x 4, 4 x 2 and 2 x 1, every texel its own value
        EnvironmentData SmallEnvironment() {
            EnvironmentData data;
            data.width = 8;
            data.height = 4;
            data.levelCount = 3;
            for (size_t i = 0; i < data.irradiance.size(); ++i) {
                data.irradiance[i] = {0.25f * static_cast<float>(i), -0.5f * static_cast<float>(i), 1.0f + static_cast<float>(i)};
            }
            const uint64_t texels = HdrImageTexelCount(data.width, data.height, data.levelCount);
            for (uint64_t i = 0; i < texels * kHdrImageComponents; ++i) {
                data.texels.push_back(FloatToHalf(0.125f * static_cast<float>(i) + 0.03125f));
            }
            return data;
        }

        void PutWord(Vector<uint8_t>& file, size_t offset, uint32_t value) {
            for (size_t i = 0; i < kWordBytes; ++i) {
                file[offset + i] = static_cast<uint8_t>((value >> (8 * i)) & 0xFF);
            }
        }

        /// Writes the digest of everything before it again, so a case can damage a field and leave the digest right
        void Reseal(Vector<uint8_t>& file) {
            const Sha256Digest digest = Sha256({file.data(), file.size() - sizeof(Sha256Digest)});
            std::copy(digest.begin(), digest.end(), file.end() - sizeof(Sha256Digest));
        }

        Span<const uint8_t> View(const Vector<uint8_t>& bytes) {
            return {bytes.data(), bytes.size()};
        }

        void ExpectRefused(const Vector<uint8_t>& file, StringView needle) {
            const auto read = ReadEnvironmentFile(View(file));
            ASSERT_FALSE(read.has_value());
            EXPECT_NE(read.error().find(String(needle)), String::npos) << read.error().c_str();
        }

    }  // namespace

    TEST(EnvironmentFileTest, HalfFloatKnownValues) {
        EXPECT_EQ(FloatToHalf(0.0f), 0x0000);
        EXPECT_EQ(FloatToHalf(-0.0f), 0x8000);
        EXPECT_EQ(FloatToHalf(1.0f), 0x3C00);
        EXPECT_EQ(FloatToHalf(0.5f), 0x3800);
        EXPECT_EQ(FloatToHalf(-2.0f), 0xC000);
        EXPECT_EQ(FloatToHalf(65504.0f), 0x7BFF);
        EXPECT_EQ(FloatToHalf(std::ldexp(1.0f, -24)), 0x0001) << "the least subnormal";
        EXPECT_EQ(FloatToHalf(std::ldexp(1.0f, -14)), 0x0400) << "the least normal";
        EXPECT_FLOAT_EQ(HalfToFloat(0x3C00), 1.0f);
        EXPECT_FLOAT_EQ(HalfToFloat(0xC000), -2.0f);
        EXPECT_FLOAT_EQ(HalfToFloat(0x7BFF), 65504.0f);
        EXPECT_FLOAT_EQ(HalfToFloat(0x0001), std::ldexp(1.0f, -24));
        EXPECT_TRUE(std::isinf(HalfToFloat(0x7C00)));
        EXPECT_TRUE(std::isnan(HalfToFloat(0x7E00)));
    }

    TEST(EnvironmentFileTest, HalfFloatClampsTheRangeAndDropsNan) {
        EXPECT_EQ(FloatToHalf(65519.0f), 0x7BFF);
        EXPECT_EQ(FloatToHalf(65520.0f), 0x7BFF) << "would round to infinity: clamped";
        EXPECT_EQ(FloatToHalf(1.0e9f), 0x7BFF);
        EXPECT_EQ(FloatToHalf(-1.0e9f), 0xFBFF);
        EXPECT_EQ(FloatToHalf(std::numeric_limits<float>::infinity()), 0x7BFF);
        EXPECT_EQ(FloatToHalf(-std::numeric_limits<float>::infinity()), 0xFBFF);
        EXPECT_EQ(FloatToHalf(std::numeric_limits<float>::quiet_NaN()), 0);
        EXPECT_EQ(FloatToHalf(std::ldexp(1.0f, -30)), 0) << "far below the least subnormal";
        EXPECT_EQ(FloatToHalf(std::numeric_limits<float>::denorm_min()), 0);
    }

    TEST(EnvironmentFileTest, HalfFloatSweepRoundTripsEveryFiniteValue) {
        for (uint32_t bits = 0; bits <= 0xFFFF; ++bits) {
            const uint16_t half = static_cast<uint16_t>(bits);
            const float value = HalfToFloat(half);
            if (!std::isfinite(value)) {
                continue;
            }
            ASSERT_EQ(FloatToHalf(value), half) << "bits " << bits;
        }
    }

    TEST(EnvironmentFileTest, HalfFloatRoundsToNearestAndTiesToEven) {
        // The float midway between two neighbouring halves is exact in float: it goes to the even one, a step above it to the upper, below it to the lower
        for (uint32_t bits = 0; bits < 0x7BFF; ++bits) {
            const uint16_t lower = static_cast<uint16_t>(bits);
            const uint16_t upper = static_cast<uint16_t>(bits + 1);
            const float middle = (HalfToFloat(lower) + HalfToFloat(upper)) * 0.5f;
            const uint16_t even = (lower & 1) == 0 ? lower : upper;
            ASSERT_EQ(FloatToHalf(middle), even) << "bits " << bits;
            ASSERT_EQ(FloatToHalf(std::nextafter(middle, std::numeric_limits<float>::infinity())), upper) << "bits " << bits;
            ASSERT_EQ(FloatToHalf(std::nextafter(middle, 0.0f)), lower) << "bits " << bits;
        }
    }

    TEST(EnvironmentFileTest, HdrImageValidationRefusesWhatCannotBeATexture) {
        const Vector<uint16_t> texels(4 * (8 * 4 + 4 * 2), 0);
        const Span<const uint16_t> view{texels.data(), texels.size()};
        EXPECT_TRUE(ValidateHdrImage({8, 4, 2, view}).has_value());
        EXPECT_FALSE(ValidateHdrImage({0, 4, 1, view}).has_value());
        EXPECT_FALSE(ValidateHdrImage({8, 0, 1, view}).has_value());
        EXPECT_FALSE(ValidateHdrImage({8, 4, 0, view}).has_value());
        EXPECT_FALSE(ValidateHdrImage({8, 4, 5, view}).has_value()) << "8 x 4 has four levels at most";
        EXPECT_FALSE(ValidateHdrImage({8, 4, 1, view}).has_value()) << "the texels of two levels for one";
        EXPECT_FALSE(ValidateHdrImage({kMaxHdrImageSide + 1, 1, 1, view}).has_value());
        EXPECT_FALSE(ValidateHdrImage({0xFFFFFFFFu, 0xFFFFFFFFu, 1, view}).has_value());
        EXPECT_EQ(HdrImageLevelSide(5, 1), 2u);
        EXPECT_EQ(HdrImageLevelSide(5, 9), 1u);
        EXPECT_EQ(HdrImageMaxLevels(8, 4), 4u);
        EXPECT_EQ(HdrImageMaxLevels(1, 1), 1u);
    }

    TEST(EnvironmentFileTest, ARoundTripIsByteIdentical) {
        const EnvironmentData data = SmallEnvironment();
        const Vector<uint8_t> file = WriteEnvironmentFile(data, kKey);
        const auto read = ReadEnvironmentFile(View(file));
        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        EXPECT_EQ(read->width, data.width);
        EXPECT_EQ(read->height, data.height);
        EXPECT_EQ(read->levelCount, data.levelCount);
        EXPECT_EQ(read->texels, data.texels);
        for (size_t i = 0; i < data.irradiance.size(); ++i) {
            EXPECT_EQ(read->irradiance[i], data.irradiance[i]);
        }
        EXPECT_EQ(WriteEnvironmentFile(*read, kKey), file);
    }

    TEST(EnvironmentFileTest, TheSourceKeyIsReadBackFromAWholeAndFromADamagedFile) {
        const Vector<uint8_t> file = WriteEnvironmentFile(SmallEnvironment(), kKey);
        const auto key = ReadEnvironmentSourceKey(View(file));
        ASSERT_TRUE(key.has_value());
        EXPECT_EQ(*key, String(kKey));
        EXPECT_TRUE(HasEnvironmentSourceKey(View(file)));

        Vector<uint8_t> damaged = file;
        damaged[damaged.size() / 2] ^= 0xFF;
        EXPECT_TRUE(HasEnvironmentSourceKey(View(damaged))) << "a damaged file is still the cook's own";

        const Vector<uint8_t> cut(file.begin(), file.begin() + kHeaderBytes + 3);
        EXPECT_FALSE(HasEnvironmentSourceKey(View(cut))) << "the key is cut off";
        const Vector<uint8_t> foreign(64, 0x41);
        EXPECT_FALSE(HasEnvironmentSourceKey(View(foreign)));
        EXPECT_FALSE(HasEnvironmentSourceKey({}));
    }

    TEST(EnvironmentFileTest, EveryTruncationIsRefused) {
        const Vector<uint8_t> file = WriteEnvironmentFile(SmallEnvironment(), kKey);
        for (size_t length = 0; length < file.size(); ++length) {
            EXPECT_FALSE(ReadEnvironmentFile({file.data(), length}).has_value()) << "length " << length;
        }
    }

    TEST(EnvironmentFileTest, AFlippedByteAnywhereIsRefused) {
        const Vector<uint8_t> file = WriteEnvironmentFile(SmallEnvironment(), kKey);
        for (size_t at = 0; at < file.size(); ++at) {
            Vector<uint8_t> damaged = file;
            damaged[at] ^= 0x01;
            EXPECT_FALSE(ReadEnvironmentFile(View(damaged)).has_value()) << "byte " << at;
        }
    }

    TEST(EnvironmentFileTest, FieldsOutOfRangeAreRefusedBeforeTheyAreUsed) {
        const Vector<uint8_t> file = WriteEnvironmentFile(SmallEnvironment(), kKey);

        Vector<uint8_t> magic = file;
        magic[0] = 'X';
        ExpectRefused(magic, "not a cooked environment");

        Vector<uint8_t> version = file;
        PutWord(version, kVersionOffset, kEnvironmentFileVersion + 1);
        Reseal(version);
        ExpectRefused(version, "version");

        Vector<uint8_t> hugeLevels = file;
        PutWord(hugeLevels, kLevelsOffset, 0xFFFFFFFFu);
        Reseal(hugeLevels);
        ExpectRefused(hugeLevels, "levels");

        Vector<uint8_t> noLevels = file;
        PutWord(noLevels, kLevelsOffset, 0);
        Reseal(noLevels);
        ExpectRefused(noLevels, "levels");

        Vector<uint8_t> tooManyLevels = file;
        PutWord(tooManyLevels, kLevelsOffset, 5);
        Reseal(tooManyLevels);
        ExpectRefused(tooManyLevels, "levels");

        Vector<uint8_t> notTwice = file;
        PutWord(notTwice, kWidthOffset, 10);
        Reseal(notTwice);
        ExpectRefused(notTwice, "twice");

        Vector<uint8_t> overflowing = file;
        PutWord(overflowing, kWidthOffset, 2);
        PutWord(overflowing, kHeightOffset, 0x80000001u);
        Reseal(overflowing);
        ExpectRefused(overflowing, "twice");

        Vector<uint8_t> wide = file;
        PutWord(wide, kWidthOffset, 2 * kEnvironmentMaxWidth);
        PutWord(wide, kHeightOffset, kEnvironmentMaxWidth);
        Reseal(wide);
        ExpectRefused(wide, "twice");

        Vector<uint8_t> hugeKey = file;
        PutWord(hugeKey, kKeyLengthOffset, 0xFFFFFFFFu);
        Reseal(hugeKey);
        ExpectRefused(hugeKey, "source key");

        Vector<uint8_t> longerKey = file;
        PutWord(longerKey, kKeyLengthOffset, static_cast<uint32_t>(kKey.size() + 1));
        Reseal(longerKey);
        ExpectRefused(longerKey, "bytes");
    }

    TEST(EnvironmentFileTest, ALengthThatIsNotTheSumOfItsPartsIsRefused) {
        Vector<uint8_t> longer = WriteEnvironmentFile(SmallEnvironment(), kKey);
        longer.push_back(0);
        ExpectRefused(longer, "bytes");
    }

    TEST(EnvironmentFileTest, ABadDigestAndANonFiniteCoefficientAreRefused) {
        Vector<uint8_t> texel = WriteEnvironmentFile(SmallEnvironment(), kKey);
        texel[kHeaderBytes + kKey.size() + 9 * 3 * 4 + 5] ^= 0x10;
        ExpectRefused(texel, "digest");

        Vector<uint8_t> coefficient = WriteEnvironmentFile(SmallEnvironment(), kKey);
        PutWord(coefficient, kHeaderBytes + kKey.size(), std::bit_cast<uint32_t>(std::numeric_limits<float>::quiet_NaN()));
        Reseal(coefficient);
        ExpectRefused(coefficient, "finite");
    }

    TEST(EnvironmentFileTest, ValidateRefusesWhatTheFileCannotHold) {
        EnvironmentData data = SmallEnvironment();
        EXPECT_TRUE(data.Validate().has_value());
        data.texels.pop_back();
        EXPECT_FALSE(data.Validate().has_value());

        data = SmallEnvironment();
        data.levelCount = 5;
        EXPECT_FALSE(data.Validate().has_value());

        data = SmallEnvironment();
        data.irradiance[3].y = std::numeric_limits<float>::infinity();
        EXPECT_FALSE(data.Validate().has_value());

        data = SmallEnvironment();
        data.width = 2 * kEnvironmentMaxWidth;
        data.height = kEnvironmentMaxWidth;
        EXPECT_FALSE(data.Validate().has_value());
    }

    TEST(EnvironmentFileTest, TheSourceKeyChangesWithEachInput) {
        const Vector<uint8_t> a{1, 2, 3, 4};
        const Vector<uint8_t> b{1, 2, 3, 5};
        const Vector<uint8_t> c{9};
        const auto key = [](std::initializer_list<const Vector<uint8_t>*> inputs) {
            Vector<Span<const uint8_t>> spans;
            for (const Vector<uint8_t>* input : inputs) {
                spans.push_back(View(*input));
            }
            return EnvironmentSourceKey({spans.data(), spans.size()});
        };
        const String keyA = key({&a});
        EXPECT_EQ(keyA, key({&a}));
        EXPECT_NE(keyA, key({&b})) << "a changed byte";
        EXPECT_NE(keyA, key({&a, &c})) << "another file";
        EXPECT_NE(key({&a, &c}), key({&c, &a})) << "the order";
        EXPECT_NE(key({&a}), key({}));
        EXPECT_LE(key({&a, &a, &a, &a, &a, &a}).size(), kEnvironmentMaxKeyLength) << "a skybox's six faces fit the file's key";
    }

    TEST(EnvironmentFileTest, TheCookedPathKeepsTheWholeSourceName) {
        EXPECT_EQ(CookedEnvironmentPath("assets/sky.hdr"), "assets/sky.hdr.env");
        EXPECT_EQ(CookedEnvironmentPath("assets/sky.skybox.xml"), "assets/sky.skybox.xml.env");
    }

}  // namespace BECore::Tests
