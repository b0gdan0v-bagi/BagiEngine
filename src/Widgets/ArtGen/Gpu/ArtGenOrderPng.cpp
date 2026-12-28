#include "ArtGenOrderPng.h"

#include <SDL3/SDL.h>
#include <cmath>

/// RFC 1950 (zlib), RFC 1951 (deflate) and the PNG specification: one deflate block with its own Huffman codes over LZ77 matches
namespace BECore {

    namespace {

        constexpr size_t kWindow = 32768;
        constexpr size_t kMinMatch = 3;
        constexpr size_t kMaxMatch = 258;
        constexpr size_t kMaxChain = 128;
        constexpr size_t kHashSlots = 32768;
        constexpr uint32_t kMaxCodeBits = 15;
        constexpr size_t kLiteralSymbols = 286;
        constexpr size_t kDistanceSymbols = 30;
        constexpr size_t kEndOfBlock = 256;
        constexpr size_t kFirstLengthSymbol = 257;
        constexpr size_t kCodeLengthSymbols = 19;
        constexpr size_t kRunSymbols = 3;
        constexpr uint32_t kCodeLengthBits = 4;
        constexpr uint32_t kDynamicBlock = 2;
        constexpr uint32_t kAdlerModulus = 65521;
        /// How often the matcher asks whether the block can still fit its budget
        constexpr size_t kTokensPerBoundCheck = 4096;

        constexpr Array<uint16_t, 29> kLengthBase{3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        constexpr Array<uint8_t, 29> kLengthExtra{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        constexpr Array<uint16_t, kDistanceSymbols> kDistanceBase{1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                                                  193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        constexpr Array<uint8_t, kDistanceSymbols> kDistanceExtra{0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

        /// `length` 0: the literal byte `value`; else a match of that length `value` bytes back
        struct Token {
            uint16_t length = 0;
            uint16_t value = 0;
        };

        /// The symbol whose range of @p bases holds @p value
        template <size_t Count>
        size_t SymbolOf(const Array<uint16_t, Count>& bases, uint16_t value) {
            return static_cast<size_t>(std::upper_bound(bases.begin(), bases.end(), value) - bases.begin()) - 1;
        }

        /// How often each symbol of the block's two codes occurs, and the bits that are written beside the codes
        struct Counts {
            Vector<uint32_t> literals = Vector<uint32_t>(kLiteralSymbols, 0);
            Vector<uint32_t> distances = Vector<uint32_t>(kDistanceSymbols, 0);
            uint64_t extraBits = 0;

            void Add(const Token& token) {
                if (token.length == 0) {
                    ++literals[token.value];
                    return;
                }
                const size_t length = SymbolOf(kLengthBase, token.length);
                const size_t distance = SymbolOf(kDistanceBase, token.value);
                ++literals[kFirstLengthSymbol + length];
                ++distances[distance];
                extraBits += kLengthExtra[length] + kDistanceExtra[distance];
            }
        };

        /// No prefix code writes symbols of these counts in fewer bits than their entropy
        double EntropyBits(const Vector<uint32_t>& weights) {
            double total = 0;
            double sum = 0;
            for (const uint32_t weight : weights) {
                if (weight > 0) {
                    total += weight;
                    sum += weight * std::log2(static_cast<double>(weight));
                }
            }
            return total > 0 ? total * std::log2(total) - sum : 0;
        }

        /**
         * None once the block is proven to be longer than @p maxBytes. The proof holds for the whole block from the tokens so far: the
         * entropy of all symbols is at least that of any part of them taken alone, and the extra bits only add up
         */
        Optional<Vector<Token>> FindMatches(Span<const uint8_t> data, Counts& counts, size_t maxBytes) {
            const auto tooLong = [&counts, maxBytes]() {
                return (EntropyBits(counts.literals) + EntropyBits(counts.distances) + static_cast<double>(counts.extraBits)) / 8 > static_cast<double>(maxBytes);
            };
            Vector<Token> tokens;
            Vector<int64_t> head(kHashSlots, -1);
            Vector<int64_t> previous(kWindow, -1);
            const auto slotOf = [&data](size_t at) { return ((static_cast<size_t>(data[at]) << 10) ^ (static_cast<size_t>(data[at + 1]) << 5) ^ data[at + 2]) % kHashSlots; };
            const auto remember = [&](size_t at) {
                if (at + kMinMatch <= data.size()) {
                    const size_t slot = slotOf(at);
                    previous[at % kWindow] = head[slot];
                    head[slot] = static_cast<int64_t>(at);
                }
            };
            for (size_t at = 0; at < data.size();) {
                size_t best = 0;
                size_t distance = 0;
                if (at + kMinMatch <= data.size()) {
                    const size_t limit = std::min(kMaxMatch, data.size() - at);
                    int64_t candidate = head[slotOf(at)];
                    for (size_t chain = 0; chain < kMaxChain && candidate >= 0 && at - static_cast<size_t>(candidate) <= kWindow && best < limit; ++chain) {
                        const auto from = static_cast<size_t>(candidate);
                        size_t length = 0;
                        while (length < limit && data[from + length] == data[at + length]) {
                            ++length;
                        }
                        if (length > best) {
                            best = length;
                            distance = at - from;
                        }
                        candidate = previous[from % kWindow];
                    }
                }
                if (best >= kMinMatch) {
                    tokens.push_back({static_cast<uint16_t>(best), static_cast<uint16_t>(distance)});
                } else {
                    best = 1;
                    tokens.push_back({0, data[at]});
                }
                counts.Add(tokens.back());
                if (tokens.size() % kTokensPerBoundCheck == 0 && tooLong()) {
                    return std::nullopt;
                }
                for (size_t i = 0; i < best; ++i) {
                    remember(at + i);
                }
                at += best;
            }
            if (tooLong()) {
                return std::nullopt;
            }
            return tokens;
        }

        /// The code lengths of a Huffman code of @p weights, none over kMaxCodeBits, with two symbols in use at least so the code is complete
        Vector<uint8_t> CodeLengths(Vector<uint32_t> weights) {
            auto used = std::count_if(weights.begin(), weights.end(), [](uint32_t weight) { return weight > 0; });
            for (size_t i = 0; used < 2; ++i) {
                if (weights[i] == 0) {
                    weights[i] = 1;
                    ++used;
                }
            }
            // The lightest node on top; the tie by the node number keeps the bytes the same everywhere
            const auto heavier = [](const Pair<uint64_t, size_t>& a, const Pair<uint64_t, size_t>& b) { return a.first != b.first ? a.first > b.first : a.second > b.second; };
            while (true) {
                Vector<Pair<uint64_t, size_t>> heap;
                Vector<size_t> parent(weights.size() * 2, 0);
                for (size_t symbol = 0; symbol < weights.size(); ++symbol) {
                    if (weights[symbol] > 0) {
                        heap.emplace_back(weights[symbol], symbol);
                        std::push_heap(heap.begin(), heap.end(), heavier);
                    }
                }
                const auto take = [&]() {
                    std::pop_heap(heap.begin(), heap.end(), heavier);
                    const Pair<uint64_t, size_t> node = heap.back();
                    heap.pop_back();
                    return node;
                };
                size_t root = 0;
                for (size_t node = weights.size(); heap.size() > 1; ++node) {
                    const auto first = take();
                    const auto second = take();
                    parent[first.second] = parent[second.second] = node;
                    heap.emplace_back(first.first + second.first, node);
                    std::push_heap(heap.begin(), heap.end(), heavier);
                    root = node;
                }
                Vector<uint8_t> lengths(weights.size(), 0);
                uint32_t deepest = 0;
                for (size_t symbol = 0; symbol < weights.size(); ++symbol) {
                    uint32_t depth = 0;
                    for (size_t node = symbol; weights[symbol] > 0 && node != root; node = parent[node]) {
                        ++depth;
                    }
                    lengths[symbol] = static_cast<uint8_t>(depth);
                    deepest = std::max(deepest, depth);
                }
                if (deepest <= kMaxCodeBits) {
                    return lengths;
                }
                // Flatter weights give a shallower tree
                for (uint32_t& weight : weights) {
                    weight = (weight + 1) / 2;
                }
            }
        }

        /// Bits into bytes, the lowest first
        class BitWriter {
        public:
            explicit BitWriter(Vector<uint8_t>& out) : _out(out) {}

            /// The low @p count bits of @p bits, at most 16 of them
            void Put(uint32_t bits, uint32_t count) {
                _pending |= bits << _held;
                for (_held += count; _held >= 8; _held -= 8) {
                    _out.push_back(static_cast<uint8_t>(_pending & 0xFF));
                    _pending >>= 8;
                }
            }

            /// A Huffman code, which is read from its highest bit
            void PutCode(uint32_t code, uint32_t count) {
                uint32_t reversed = 0;
                for (uint32_t i = 0; i < count; ++i) {
                    reversed = (reversed << 1) | ((code >> i) & 1);
                }
                Put(reversed, count);
            }

            void Flush() {
                Put(0, (8 - _held) % 8);
            }

        private:
            Vector<uint8_t>& _out;
            uint32_t _pending = 0;
            uint32_t _held = 0;
        };

        /// The canonical code of a set of lengths (RFC 1951, 3.2.2)
        class HuffmanCode {
        public:
            explicit HuffmanCode(Vector<uint8_t> lengths) : _lengths(std::move(lengths)), _codes(_lengths.size(), 0) {
                Array<uint32_t, kMaxCodeBits + 1> counts{};
                for (const uint8_t length : _lengths) {
                    ++counts[length];
                }
                counts[0] = 0;
                Array<uint32_t, kMaxCodeBits + 1> next{};
                for (uint32_t bits = 1; bits <= kMaxCodeBits; ++bits) {
                    next[bits] = (next[bits - 1] + counts[bits - 1]) << 1;
                }
                for (size_t symbol = 0; symbol < _lengths.size(); ++symbol) {
                    if (_lengths[symbol] > 0) {
                        _codes[symbol] = next[_lengths[symbol]]++;
                    }
                }
            }

            void Put(BitWriter& bits, size_t symbol) const {
                bits.PutCode(_codes[symbol], _lengths[symbol]);
            }

            [[nodiscard]] const Vector<uint8_t>& Lengths() const {
                return _lengths;
            }

        private:
            Vector<uint8_t> _lengths;
            Vector<uint32_t> _codes;
        };

        /// False when given up as FindMatches() does
        bool Deflate(Span<const uint8_t> data, size_t maxBytes, Vector<uint8_t>& out) {
            Counts counts;
            const Optional<Vector<Token>> tokens = FindMatches(data, counts, maxBytes);
            if (!tokens) {
                return false;
            }
            ++counts.literals[kEndOfBlock];
            const HuffmanCode literals(CodeLengths(std::move(counts.literals)));
            const HuffmanCode distances(CodeLengths(std::move(counts.distances)));

            BitWriter bits(out);
            bits.Put(1, 1);  // the last block
            bits.Put(kDynamicBlock, 2);
            bits.Put(kLiteralSymbols - kFirstLengthSymbol, 5);
            bits.Put(kDistanceSymbols - 1, 5);
            bits.Put(kCodeLengthSymbols - 4, 4);
            // The code the lengths are written in: 4 bits for each length 0..15, so each is written as it is. The three run symbols, which
            // the format lists first, are not used
            for (size_t i = 0; i < kCodeLengthSymbols; ++i) {
                bits.Put(i < kRunSymbols ? 0 : kCodeLengthBits, 3);
            }
            for (const HuffmanCode* code : {&literals, &distances}) {
                for (const uint8_t length : code->Lengths()) {
                    bits.PutCode(length, kCodeLengthBits);
                }
            }
            for (const Token& token : *tokens) {
                if (token.length == 0) {
                    literals.Put(bits, token.value);
                    continue;
                }
                const size_t length = SymbolOf(kLengthBase, token.length);
                literals.Put(bits, kFirstLengthSymbol + length);
                bits.Put(token.length - kLengthBase[length], kLengthExtra[length]);
                const size_t distance = SymbolOf(kDistanceBase, token.value);
                distances.Put(bits, distance);
                bits.Put(token.value - kDistanceBase[distance], kDistanceExtra[distance]);
            }
            literals.Put(bits, kEndOfBlock);
            bits.Flush();
            return true;
        }

        /// Each row behind the filter whose differences add up to the least, as the PNG specification suggests
        Vector<uint8_t> FilterRows(uint32_t height, size_t stride, size_t channels, Span<const uint8_t> pixels) {
            enum Filter : uint8_t { None = 0, Sub = 1, Up = 2, Paeth = 4 };  // the numbers of the format //-NoStd: local wire values
            Vector<uint8_t> out;
            out.reserve((stride + 1) * height);
            Vector<uint8_t> row(stride);
            Vector<uint8_t> best(stride);
            for (uint32_t y = 0; y < height; ++y) {
                const uint8_t* current = pixels.data() + y * stride;
                const uint8_t* previous = y > 0 ? current - stride : nullptr;
                size_t bestSum = SIZE_MAX;
                uint8_t bestFilter = None;
                for (const Filter filter : {None, Sub, Up, Paeth}) {
                    size_t sum = 0;
                    for (size_t i = 0; i < stride; ++i) {
                        const int left = i >= channels ? current[i - channels] : 0;
                        const int up = previous != nullptr ? previous[i] : 0;
                        const int corner = previous != nullptr && i >= channels ? previous[i - channels] : 0;
                        int predicted = 0;
                        if (filter == Sub) {
                            predicted = left;
                        } else if (filter == Up) {
                            predicted = up;
                        } else if (filter == Paeth) {
                            const int estimate = left + up - corner;
                            const int toLeft = std::abs(estimate - left);
                            const int toUp = std::abs(estimate - up);
                            const int toCorner = std::abs(estimate - corner);
                            predicted = toLeft <= toUp && toLeft <= toCorner ? left : (toUp <= toCorner ? up : corner);
                        }
                        row[i] = static_cast<uint8_t>(current[i] - predicted);
                        sum += static_cast<size_t>(std::abs(static_cast<int8_t>(row[i])));
                    }
                    if (sum < bestSum) {
                        bestSum = sum;
                        bestFilter = filter;
                        best.swap(row);
                    }
                }
                out.push_back(bestFilter);
                out.insert(out.end(), best.begin(), best.end());
            }
            return out;
        }

        void PutBigEndian(Vector<uint8_t>& out, uint32_t value) {
            for (int shift = 24; shift >= 0; shift -= 8) {
                out.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
            }
        }

        void PutChunk(Vector<uint8_t>& png, StringView type, Span<const uint8_t> data) {
            PutBigEndian(png, static_cast<uint32_t>(data.size()));
            const size_t start = png.size();
            png.insert(png.end(), type.begin(), type.end());
            png.insert(png.end(), data.begin(), data.end());
            PutBigEndian(png, SDL_crc32(0, png.data() + start, png.size() - start));
        }

        Optional<Vector<uint8_t>> Zlib(Span<const uint8_t> data, size_t maxBytes) {
            Vector<uint8_t> out{0x78, 0x9C};
            if (!Deflate(data, maxBytes, out)) {
                return std::nullopt;
            }
            uint32_t low = 1;
            uint32_t high = 0;
            for (const uint8_t byte : data) {
                low = (low + byte) % kAdlerModulus;
                high = (high + low) % kAdlerModulus;
            }
            PutBigEndian(out, (high << 16) | low);
            return out;
        }

    }  // namespace

    Vector<uint8_t> EncodeArtGenOrderPng(uint32_t width, uint32_t height, uint32_t channels, Span<const uint8_t> pixels) {
        // No block is proven longer than this
        return *EncodeArtGenOrderPngWithin(width, height, channels, pixels, SIZE_MAX);
    }

    Optional<Vector<uint8_t>> EncodeArtGenOrderPngWithin(uint32_t width, uint32_t height, uint32_t channels, Span<const uint8_t> pixels, size_t maxBytes) {
        const uint8_t colourType = channels == 1 ? 0 : (channels == 3 ? 2 : 6);
        Vector<uint8_t> header;
        PutBigEndian(header, width);
        PutBigEndian(header, height);
        header.insert(header.end(), {uint8_t{8}, colourType, uint8_t{0}, uint8_t{0}, uint8_t{0}});

        Vector<uint8_t> png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        PutChunk(png, "IHDR", header);
        const Optional<Vector<uint8_t>> data = Zlib(FilterRows(height, static_cast<size_t>(width) * channels, channels, pixels), maxBytes);
        if (!data) {
            return std::nullopt;
        }
        PutChunk(png, "IDAT", *data);
        PutChunk(png, "IEND", {});
        return png;
    }

}  // namespace BECore
