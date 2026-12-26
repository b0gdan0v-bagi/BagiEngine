#include <BECore/Utils/Sha256.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Span<const uint8_t> BytesOf(StringView text) {
            return Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        }

        Span<const uint8_t> BytesOf(const Vector<uint8_t>& data) {
            return Span<const uint8_t>(data.data(), data.size());
        }

        String Hex(const Sha256Digest& digest) {
            constexpr StringView kDigits = "0123456789abcdef";
            String text;
            for (const uint8_t byte : digest) {
                text.push_back(kDigits[byte >> 4]);
                text.push_back(kDigits[byte & 0xF]);
            }
            return text;
        }

        String HashOfRepeated(char c, size_t count) {
            const String text(count, c);
            return Hex(Sha256(BytesOf(StringView(text))));
        }

    }  // namespace

    TEST(Sha256Test, Fips180Vectors) {
        EXPECT_EQ(Hex(Sha256(Span<const uint8_t>())), String("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
        EXPECT_EQ(Hex(Sha256(BytesOf("abc"))), String("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        EXPECT_EQ(Hex(Sha256(BytesOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))), String("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
        EXPECT_EQ(HashOfRepeated('a', 1000000), String("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    }

    // Where the length still fits into the last block, where it does not, and an input of exactly one block
    TEST(Sha256Test, PaddingAtTheBlockEdges) {
        EXPECT_EQ(HashOfRepeated('a', 55), String("9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"));
        EXPECT_EQ(HashOfRepeated('a', 56), String("b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"));
        EXPECT_EQ(HashOfRepeated('a', 64), String("ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"));
    }

    // Pieces that stop short of a block, that fill one exactly and that run over it, against the one-shot digest of the same bytes
    TEST(Sha256Test, PiecesGiveTheDigestOfTheWhole) {
        Vector<uint8_t> data;
        for (size_t i = 0; i < 300; ++i) {
            data.push_back(static_cast<uint8_t>(i * 7));
        }
        for (const size_t piece : {size_t{1}, size_t{63}, size_t{64}, size_t{65}, size_t{128}, size_t{299}}) {
            SCOPED_TRACE(piece);
            Sha256Hasher hasher;
            for (size_t at = 0; at < data.size(); at += piece) {
                hasher.Update(BytesOf(data).subspan(at, eastl::min(piece, data.size() - at)));
                hasher.Update({});
                EXPECT_EQ(Hex(hasher.Finish()), Hex(Sha256(BytesOf(data).first(eastl::min(at + piece, data.size())))));
            }
        }
    }

    TEST(HmacSha256Test, Rfc4231Vectors) {
        const Vector<uint8_t> shortKey(20, uint8_t{0x0b});
        EXPECT_EQ(Hex(HmacSha256(BytesOf(shortKey), BytesOf("Hi There"))), String("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
        EXPECT_EQ(Hex(HmacSha256(BytesOf("Jefe"), BytesOf("what do ya want for nothing?"))), String("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
        const Vector<uint8_t> repeatedKey(20, uint8_t{0xaa});
        const Vector<uint8_t> repeatedData(50, uint8_t{0xdd});
        EXPECT_EQ(Hex(HmacSha256(BytesOf(repeatedKey), BytesOf(repeatedData))), String("773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe"));
        Vector<uint8_t> countingKey;
        for (uint8_t value = 1; value <= 25; ++value) {
            countingKey.push_back(value);
        }
        const Vector<uint8_t> countingData(50, uint8_t{0xcd});
        EXPECT_EQ(Hex(HmacSha256(BytesOf(countingKey), BytesOf(countingData))), String("82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b"));
    }

    // RFC 4231, cases 6 and 7: a key longer than a block is hashed first
    TEST(HmacSha256Test, AKeyLongerThanABlock) {
        const Vector<uint8_t> longKey(131, uint8_t{0xaa});

        EXPECT_EQ(Hex(HmacSha256(BytesOf(longKey), BytesOf("Test Using Larger Than Block-Size Key - Hash Key First"))), String("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
        EXPECT_EQ(Hex(HmacSha256(BytesOf(longKey),
                                 BytesOf("This is a test using a larger than block-size key and a larger than block-size data. The key needs to be hashed before being used by the HMAC algorithm."))),
                  String("9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2"));
    }

    TEST(Sha256Test, ConstantTimeEqualsComparesLengthAndEveryByte) {
        const uint8_t text[] = {1, 2, 3, 4};
        const uint8_t firstDiffers[] = {9, 2, 3, 4};
        const uint8_t lastDiffers[] = {1, 2, 3, 9};

        EXPECT_TRUE(ConstantTimeEquals(Span<const uint8_t>(text, 4), Span<const uint8_t>(text, 4)));
        EXPECT_TRUE(ConstantTimeEquals(Span<const uint8_t>(), Span<const uint8_t>()));
        EXPECT_FALSE(ConstantTimeEquals(Span<const uint8_t>(text, 4), Span<const uint8_t>(firstDiffers, 4)));
        EXPECT_FALSE(ConstantTimeEquals(Span<const uint8_t>(text, 4), Span<const uint8_t>(lastDiffers, 4)));
        EXPECT_FALSE(ConstantTimeEquals(Span<const uint8_t>(text, 4), Span<const uint8_t>(text, 3)));
        EXPECT_FALSE(ConstantTimeEquals(Span<const uint8_t>(), Span<const uint8_t>(text, 1)));
    }

}  // namespace BECore::Tests