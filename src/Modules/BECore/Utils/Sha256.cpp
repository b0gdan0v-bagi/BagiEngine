#include "Sha256.h"

namespace BECore {

    namespace {

        constexpr size_t kBlockSize = Sha256Hasher::kBlockSize;
        constexpr size_t kLengthFieldSize = 8;  // the message length in bits, big-endian, closes the last block
        constexpr size_t kWordBytes = 4;
        constexpr size_t kWordsPerBlock = 16;
        constexpr size_t kRounds = 64;
        constexpr uint8_t kPaddingMarker = 0x80;
        constexpr uint8_t kInnerPad = 0x36;
        constexpr uint8_t kOuterPad = 0x5C;

        using State = Array<uint32_t, 8>;
        using Block = Array<uint8_t, kBlockSize>;

        constexpr State kInitialState = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

        constexpr Array<uint32_t, kRounds> kRoundConstants = {0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
                                                              0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
                                                              0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
                                                              0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
                                                              0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
                                                              0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

        constexpr uint32_t RotateRight(uint32_t value, int bits) {
            return (value >> bits) | (value << (32 - bits));
        }

        void ProcessBlock(State& state, const uint8_t* block) {
            Array<uint32_t, kRounds> schedule{};
            for (size_t i = 0; i < kWordsPerBlock; ++i) {
                const uint8_t* word = block + i * kWordBytes;
                schedule[i] = (static_cast<uint32_t>(word[0]) << 24) | (static_cast<uint32_t>(word[1]) << 16) | (static_cast<uint32_t>(word[2]) << 8) | static_cast<uint32_t>(word[3]);
            }
            for (size_t i = kWordsPerBlock; i < kRounds; ++i) {
                const uint32_t early = schedule[i - 15];
                const uint32_t late = schedule[i - 2];
                const uint32_t sigma0 = RotateRight(early, 7) ^ RotateRight(early, 18) ^ (early >> 3);
                const uint32_t sigma1 = RotateRight(late, 17) ^ RotateRight(late, 19) ^ (late >> 10);
                schedule[i] = schedule[i - 16] + sigma0 + schedule[i - 7] + sigma1;
            }

            uint32_t a = state[0];
            uint32_t b = state[1];
            uint32_t c = state[2];
            uint32_t d = state[3];
            uint32_t e = state[4];
            uint32_t f = state[5];
            uint32_t g = state[6];
            uint32_t h = state[7];

            for (size_t i = 0; i < kRounds; ++i) {
                const uint32_t sum1 = RotateRight(e, 6) ^ RotateRight(e, 11) ^ RotateRight(e, 25);
                const uint32_t choice = (e & f) ^ (~e & g);
                const uint32_t first = h + sum1 + choice + kRoundConstants[i] + schedule[i];
                const uint32_t sum0 = RotateRight(a, 2) ^ RotateRight(a, 13) ^ RotateRight(a, 22);
                const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);

                h = g;
                g = f;
                f = e;
                e = d + first;
                d = c;
                c = b;
                b = a;
                a = first + sum0 + majority;
            }

            const State mixed = {a, b, c, d, e, f, g, h};
            for (size_t i = 0; i < state.size(); ++i) {
                state[i] += mixed[i];
            }
        }

        /// Hashes @p data and the padding into @p state, which has already taken @p hashedBytes (whole blocks) of the same message
        Sha256Digest PadAndDigest(State state, Span<const uint8_t> data, size_t hashedBytes) {
            const size_t fullBlocks = data.size() / kBlockSize;
            for (size_t i = 0; i < fullBlocks; ++i) {
                ProcessBlock(state, data.data() + i * kBlockSize);
            }

            // The rest, the 0x80 marker and the length take one block, or two when the length does not fit after the marker
            Array<uint8_t, kBlockSize * 2> tail{};
            const size_t remainder = data.size() - fullBlocks * kBlockSize;
            if (remainder > 0) {
                std::memcpy(tail.data(), data.data() + fullBlocks * kBlockSize, remainder);
            }
            tail[remainder] = kPaddingMarker;
            const size_t tailSize = (remainder + 1 + kLengthFieldSize <= kBlockSize) ? kBlockSize : kBlockSize * 2;

            const uint64_t bitLength = static_cast<uint64_t>(hashedBytes + data.size()) * 8;
            for (size_t i = 0; i < kLengthFieldSize; ++i) {
                tail[tailSize - 1 - i] = static_cast<uint8_t>(bitLength >> (8 * i));
            }
            for (size_t offset = 0; offset < tailSize; offset += kBlockSize) {
                ProcessBlock(state, tail.data() + offset);
            }

            Sha256Digest digest{};
            for (size_t i = 0; i < state.size(); ++i) {
                for (size_t byte = 0; byte < kWordBytes; ++byte) {
                    digest[i * kWordBytes + byte] = static_cast<uint8_t>(state[i] >> (24 - 8 * byte));
                }
            }
            return digest;
        }

        /// The state after the key block of HMAC, each of its bytes mixed with @p pad
        State KeyedState(const Block& key, uint8_t pad) {
            Block block{};
            for (size_t i = 0; i < block.size(); ++i) {
                block[i] = static_cast<uint8_t>(key[i] ^ pad);
            }
            State state = kInitialState;
            ProcessBlock(state, block.data());
            return state;
        }

    }  // namespace

    Sha256Hasher::Sha256Hasher() : _state(kInitialState) {}

    void Sha256Hasher::Update(Span<const uint8_t> data) {
        if (data.empty()) {
            return;
        }
        size_t taken = 0;
        if (_pendingSize > 0) {
            taken = eastl::min(data.size(), kBlockSize - _pendingSize);
            std::memcpy(_pending.data() + _pendingSize, data.data(), taken);
            _pendingSize += taken;
            if (_pendingSize < kBlockSize) {
                return;
            }
            ProcessBlock(_state, _pending.data());
            _hashedBytes += kBlockSize;
            _pendingSize = 0;
        }
        for (; data.size() - taken >= kBlockSize; taken += kBlockSize) {
            ProcessBlock(_state, data.data() + taken);
            _hashedBytes += kBlockSize;
        }
        _pendingSize = data.size() - taken;
        if (_pendingSize > 0) {
            std::memcpy(_pending.data(), data.data() + taken, _pendingSize);
        }
    }

    Sha256Digest Sha256Hasher::Finish() const {
        return PadAndDigest(_state, Span<const uint8_t>(_pending.data(), _pendingSize), _hashedBytes);
    }

    Sha256Digest Sha256(Span<const uint8_t> data) {
        Sha256Hasher hasher;
        hasher.Update(data);
        return hasher.Finish();
    }

    String Sha256Hex(const Sha256Digest& digest) {
        String text;
        text.reserve(digest.size() * 2);
        for (const uint8_t byte : digest) {
            text += "{:02x}"_format(byte);
        }
        return text;
    }

    Sha256Digest HmacSha256(Span<const uint8_t> key, Span<const uint8_t> data) {
        // A key longer than a block is replaced by its hash; a shorter one is filled with zeros
        Block keyBlock{};
        if (key.size() > kBlockSize) {
            const Sha256Digest hashed = Sha256(key);
            std::memcpy(keyBlock.data(), hashed.data(), hashed.size());
        } else if (!key.empty()) {
            std::memcpy(keyBlock.data(), key.data(), key.size());
        }
        const Sha256Digest inner = PadAndDigest(KeyedState(keyBlock, kInnerPad), data, kBlockSize);
        return PadAndDigest(KeyedState(keyBlock, kOuterPad), Span<const uint8_t>(inner.data(), inner.size()), kBlockSize);
    }

    bool ConstantTimeEquals(Span<const uint8_t> a, Span<const uint8_t> b) {
        if (a.size() != b.size()) {
            return false;
        }
        unsigned difference = 0;
        for (size_t i = 0; i < a.size(); ++i) {
            difference |= static_cast<unsigned>(a[i] ^ b[i]);
        }
        return difference == 0;
    }

}  // namespace BECore
