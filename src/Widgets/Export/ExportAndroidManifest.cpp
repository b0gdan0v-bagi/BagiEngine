#include "ExportAndroidManifest.h"

#include <BECore/Text/Utf8.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        // Types of chunks (frameworks/base ResourceTypes.h)
        constexpr uint16_t kStringPoolChunk = 0x0001;
        constexpr uint16_t kXmlChunk = 0x0003;
        constexpr uint16_t kStartNamespaceChunk = 0x0100;
        constexpr uint16_t kEndNamespaceChunk = 0x0101;
        constexpr uint16_t kStartElementChunk = 0x0102;
        constexpr uint16_t kEndElementChunk = 0x0103;
        constexpr uint16_t kResourceMapChunk = 0x0180;

        constexpr uint16_t kChunkHeaderBytes = 8;
        /// A chunk header, then strings, styles, flags and where the strings and the styles start
        constexpr uint16_t kPoolHeaderBytes = 28;
        /// A chunk header, then the line and the comment
        constexpr uint16_t kNodeHeaderBytes = 16;
        /// Namespace and name of an element, or prefix and URI of a namespace
        constexpr uint16_t kPairBytes = 8;
        /// Where the attributes start, the size of one, their count and the 1-based places of id, class and style
        constexpr uint16_t kElementHeaderBytes = 12;
        /// Namespace, name, the text as written; then the typed value: its size, a zero, the type and the data
        constexpr uint16_t kAttributeBytes = 20;
        constexpr uint16_t kTypedValueBytes = 8;
        constexpr uint32_t kUtf8PoolFlag = 0x100;
        constexpr uint32_t kNoString = 0xFFFFFFFF;

        constexpr uint8_t kTypeString = 0x03;
        constexpr uint8_t kTypeIntDec = 0x10;
        constexpr uint8_t kTypeIntHex = 0x11;
        constexpr uint8_t kTypeIntBoolean = 0x12;
        constexpr uint32_t kTrue = 0xFFFFFFFF;

        // The resource ids of the android: attributes that are written here
        constexpr uint32_t kLabelId = 0x01010001;
        constexpr uint32_t kNameId = 0x01010003;
        constexpr uint32_t kScreenOrientationId = 0x0101001E;
        constexpr uint32_t kVersionCodeId = 0x0101021B;
        constexpr uint32_t kVersionNameId = 0x0101021C;
        constexpr uint32_t kMaxSdkVersionId = 0x01010271;
        constexpr uint32_t kRequiredId = 0x0101028E;
        constexpr uint32_t kPermissionFlagsId = 0x01010644;
        constexpr uint32_t kNeverForLocation = 0x00010000;
        constexpr StringView kAndroidNamespace = "http://schemas.android.com/apk/res/android";

        /// The values of android:screenOrientation that `android_apk.ORIENTATIONS` names: sensorLandscape, sensorPortrait, fullSensor
        constexpr uint32_t ScreenOrientation(ExportAndroidOrientation orientation) {
            switch (orientation) {
                case ExportAndroidOrientation::Landscape:
                    return 6;
                case ExportAndroidOrientation::Portrait:
                    return 7;
                case ExportAndroidOrientation::All:
                    return 10;
            }
            return 0;
        }

        /// A length of a UTF-8 pool takes one or two bytes, of a UTF-16 pool one or two units
        constexpr size_t kLongUtf8Length = 0x7F;
        constexpr size_t kMaxUtf8Length = 0x7FFF;
        constexpr size_t kLongUtf16Length = 0x7FFF;

        constexpr char16_t kHighSurrogateFirst = 0xD800;
        constexpr char16_t kLowSurrogateFirst = 0xDC00;
        constexpr char16_t kLowSurrogateLast = 0xDFFF;
        constexpr char32_t kSurrogateOffset = 0x10000;
        constexpr uint32_t kSurrogateBits = 10;

        /// Far deeper than a manifest nests, so that reading and writing a damaged one stay bounded
        constexpr size_t kMaxElementDepth = 64;

        constexpr StringView kPlayerManifest = "the manifest of the Android player";

        // --- reading -----------------------------------------------------------------------------------------------

        /// Little-endian numbers of a chunk. The caller asks Holds() before it reads
        class ChunkBytes {
        public:
            ChunkBytes() = default;
            explicit ChunkBytes(Span<const uint8_t> bytes) : _bytes(bytes) {}

            size_t Size() const {
                return _bytes.size();
            }
            bool Holds(uint64_t at, uint64_t size) const {
                return at <= _bytes.size() && size <= _bytes.size() - at;
            }
            uint8_t U8(uint64_t at) const {
                return _bytes[static_cast<size_t>(at)];
            }
            uint16_t U16(uint64_t at) const {
                return static_cast<uint16_t>(U8(at) | (U8(at + 1) << 8));
            }
            uint32_t U32(uint64_t at) const {
                return static_cast<uint32_t>(U16(at)) | (static_cast<uint32_t>(U16(at + 2)) << 16);
            }
            ChunkBytes Slice(uint64_t at, uint64_t size) const {
                return ChunkBytes(_bytes.subspan(static_cast<size_t>(at), static_cast<size_t>(size)));
            }

        private:
            Span<const uint8_t> _bytes;
        };

        /// The UTF-16 units of the UTF-8 of a pool, which may write a character beyond the first 64 K as two surrogates of three bytes each
        bool DecodePoolUtf8(const ChunkBytes& bytes, uint64_t at, uint64_t size, Vector<char16_t>& units) {
            const uint64_t end = at + size;
            while (at < end) {
                const uint8_t first = bytes.U8(at++);
                uint32_t code = first;
                uint32_t following = 0;
                uint32_t least = 0;
                if ((first & 0xE0) == 0xC0) {
                    code = first & 0x1F;
                    following = 1;
                    least = 0x80;
                } else if ((first & 0xF0) == 0xE0) {
                    code = first & 0x0F;
                    following = 2;
                    least = 0x800;
                } else if ((first & 0xF8) == 0xF0) {
                    code = first & 0x07;
                    following = 3;
                    least = kSurrogateOffset;
                } else if (first >= 0x80) {
                    return false;
                }
                if (following > end - at) {
                    return false;
                }
                for (; following > 0; --following) {
                    const uint8_t next = bytes.U8(at++);
                    if ((next & 0xC0) != 0x80) {
                        return false;
                    }
                    code = (code << 6) | (next & 0x3F);
                }
                if (code < least || code > Utf8::kMaxCodePoint) {
                    return false;
                }
                if (code >= kSurrogateOffset) {
                    code -= kSurrogateOffset;
                    units.push_back(static_cast<char16_t>(kHighSurrogateFirst + (code >> kSurrogateBits)));
                    units.push_back(static_cast<char16_t>(kLowSurrogateFirst + (code & ((1u << kSurrogateBits) - 1))));
                } else {
                    units.push_back(static_cast<char16_t>(code));
                }
            }
            return true;
        }

        /// False for a surrogate without its other half
        bool AppendUtf16(String& out, const Vector<char16_t>& units) {
            for (size_t at = 0; at < units.size(); ++at) {
                char32_t code = units[at];
                if (code >= kHighSurrogateFirst && code <= kLowSurrogateLast) {
                    if (code >= kLowSurrogateFirst || at + 1 == units.size() || units[at + 1] < kLowSurrogateFirst || units[at + 1] > kLowSurrogateLast) {
                        return false;
                    }
                    code = kSurrogateOffset + ((code - kHighSurrogateFirst) << kSurrogateBits) + (units[++at] - kLowSurrogateFirst);
                }
                Utf8::Append(out, code);
            }
            return true;
        }

        /// A length of a UTF-8 pool, @p at moved past it; none beyond the chunk
        Optional<uint32_t> ReadUtf8Length(const ChunkBytes& chunk, uint64_t& at) {
            if (!chunk.Holds(at, 1)) {
                return {};
            }
            uint32_t length = chunk.U8(at++);
            if ((length & 0x80) != 0) {
                if (!chunk.Holds(at, 1)) {
                    return {};
                }
                length = ((length & 0x7F) << 8) | chunk.U8(at++);
            }
            return length;
        }

        Optional<uint32_t> ReadUtf16Length(const ChunkBytes& chunk, uint64_t& at) {
            if (!chunk.Holds(at, 2)) {
                return {};
            }
            uint32_t length = chunk.U16(at);
            at += 2;
            if ((length & 0x8000) != 0) {
                if (!chunk.Holds(at, 2)) {
                    return {};
                }
                length = ((length & 0x7FFF) << 16) | chunk.U16(at);
                at += 2;
            }
            return length;
        }

        class ManifestReader {
        public:
            explicit ManifestReader(Span<const uint8_t> bytes) : _data(bytes) {}

            /// An error sentence says what is wrong with the file
            std::expected<ExportAndroidManifest, String> Read() {
                if (!_data.Holds(0, kChunkHeaderBytes) || _data.U16(0) != kXmlChunk || _data.U32(4) != _data.Size() || _data.U16(2) < kChunkHeaderBytes || _data.U16(2) > _data.Size()) {
                    return Fail("it is no binary XML");
                }
                uint64_t at = _data.U16(2);
                while (at < _data.Size()) {
                    if (!_data.Holds(at, kChunkHeaderBytes)) {
                        return Fail(Format("the chunk at {} has a wrong size", at));
                    }
                    const uint16_t kind = _data.U16(at);
                    const uint16_t headerSize = _data.U16(at + 2);
                    const uint32_t size = _data.U32(at + 4);
                    if (headerSize < kChunkHeaderBytes || size < headerSize || !_data.Holds(at, size)) {
                        return Fail(Format("the chunk at {} has a wrong size", at));
                    }
                    if (auto read = ReadChunk(kind, _data.Slice(at, size)); !read) {
                        return Fail(read.error());
                    }
                    at += size;
                }
                if (!_hasRoot || !_open.empty()) {
                    return Fail("its root element is missing or not closed");
                }
                return eastl::move(_manifest);
            }

        private:
            static std::unexpected<String> Fail(StringView reason) {
                return std::unexpected(Format("the binary manifest cannot be read: {}", reason));
            }

            std::expected<void, String> ReadChunk(uint16_t kind, const ChunkBytes& chunk) {
                switch (kind) {
                    case kStringPoolChunk:
                        return ReadPool(chunk);
                    case kResourceMapChunk:
                        _ids.clear();
                        for (uint64_t at = kChunkHeaderBytes; chunk.Holds(at, sizeof(uint32_t)); at += sizeof(uint32_t)) {
                            _ids.push_back(chunk.U32(at));
                        }
                        return {};
                    case kStartNamespaceChunk:
                        return ReadNamespace(chunk);
                    case kStartElementChunk:
                        return ReadElement(chunk);
                    case kEndElementChunk:
                        if (_open.empty() || !chunk.Holds(kChunkHeaderBytes, sizeof(uint32_t))) {
                            return std::unexpected(String("an element ends that did not start"));
                        }
                        _open.back()->endLine = chunk.U32(kChunkHeaderBytes);
                        _open.pop_back();
                        return {};
                    case kEndNamespaceChunk:
                        return {};
                    default:
                        return std::unexpected(Format("a chunk of type {:#06x}", kind));
                }
            }

            std::expected<void, String> ReadPool(const ChunkBytes& chunk) {
                const auto broken = []() { return std::unexpected(String("a string goes beyond the pool")); };
                if (!chunk.Holds(0, kPoolHeaderBytes)) {
                    return broken();
                }
                const uint32_t count = chunk.U32(8);
                if (chunk.U32(12) != 0) {
                    return std::unexpected(String("its strings have styles"));
                }
                _manifest.utf8 = (chunk.U32(16) & kUtf8PoolFlag) != 0;
                const uint32_t stringsAt = chunk.U32(20);
                if (!chunk.Holds(kPoolHeaderBytes, uint64_t{count} * sizeof(uint32_t))) {
                    return broken();
                }
                _strings.clear();
                Vector<char16_t> units;
                for (uint32_t index = 0; index < count; ++index) {
                    uint64_t at = uint64_t{stringsAt} + chunk.U32(kPoolHeaderBytes + uint64_t{index} * sizeof(uint32_t));
                    units.clear();
                    if (_manifest.utf8) {
                        // The count of UTF-16 units comes first, the count of bytes second
                        const Optional<uint32_t> length = ReadUtf8Length(chunk, at);
                        const Optional<uint32_t> size = length ? ReadUtf8Length(chunk, at) : Optional<uint32_t>{};
                        if (!size || !chunk.Holds(at, *size) || !DecodePoolUtf8(chunk, at, *size, units)) {
                            return broken();
                        }
                    } else {
                        const Optional<uint32_t> length = ReadUtf16Length(chunk, at);
                        if (!length || !chunk.Holds(at, uint64_t{*length} * sizeof(char16_t))) {
                            return broken();
                        }
                        for (uint32_t unit = 0; unit < *length; ++unit) {
                            units.push_back(chunk.U16(at + uint64_t{unit} * sizeof(char16_t)));
                        }
                    }
                    if (!AppendUtf16(_strings.push_back(), units)) {
                        return std::unexpected(String("a string has a surrogate without its other half"));
                    }
                }
                return {};
            }

            std::expected<String, String> Text(uint32_t index) const {
                if (index >= _strings.size()) {
                    return std::unexpected(Format("it names the string {} of {}", index, _strings.size()));
                }
                return _strings[index];
            }

            std::expected<Optional<String>, String> OptionalText(uint32_t index) const {
                if (index == kNoString) {
                    return Optional<String>{};
                }
                auto text = Text(index);
                if (!text) {
                    return std::unexpected(text.error());
                }
                return Optional<String>{eastl::move(*text)};
            }

            /// Puts the string @p index into @p out
            std::expected<void, String> Take(uint32_t index, String& out) const {
                auto text = Text(index);
                if (!text) {
                    return std::unexpected(text.error());
                }
                out = eastl::move(*text);
                return {};
            }

            std::expected<void, String> Take(uint32_t index, Optional<String>& out) const {
                auto text = OptionalText(index);
                if (!text) {
                    return std::unexpected(text.error());
                }
                out = eastl::move(*text);
                return {};
            }

            std::expected<void, String> ReadNamespace(const ChunkBytes& chunk) {
                if (!_open.empty() || _hasRoot) {
                    return std::unexpected(String("a namespace starts inside the manifest"));
                }
                if (!chunk.Holds(0, kNodeHeaderBytes + kPairBytes)) {
                    return std::unexpected(String("a namespace is cut off"));
                }
                ExportManifestNamespace& added = _manifest.namespaces.push_back();
                added.line = chunk.U32(kChunkHeaderBytes);
                if (auto taken = Take(chunk.U32(kNodeHeaderBytes), added.prefix); !taken) {
                    return taken;
                }
                return Take(chunk.U32(kNodeHeaderBytes + 4), added.uri);
            }

            std::expected<void, String> ReadElement(const ChunkBytes& chunk) {
                if (!chunk.Holds(0, kNodeHeaderBytes + kPairBytes + kElementHeaderBytes)) {
                    return std::unexpected(String("an element is cut off"));
                }
                if (_open.empty() && _hasRoot) {
                    return std::unexpected(String("it has two root elements"));
                }
                if (_open.size() >= kMaxElementDepth) {
                    return std::unexpected(String("its elements nest too deep"));
                }
                // The parent of an open element gets no other child until that one ends, so the pointers of _open stay good
                ExportManifestElement& element = _open.empty() ? _manifest.root : _open.back()->children.push_back();
                _hasRoot = true;
                _open.push_back(&element);
                element.line = chunk.U32(kChunkHeaderBytes);
                if (auto taken = Take(chunk.U32(kChunkHeaderBytes + 4), element.comment); !taken) {
                    return taken;
                }
                if (auto taken = Take(chunk.U32(kNodeHeaderBytes), element.namespaceUri); !taken) {
                    return taken;
                }
                if (auto taken = Take(chunk.U32(kNodeHeaderBytes + 4), element.name); !taken) {
                    return taken;
                }
                return ReadAttributes(chunk, element);
            }

            std::expected<void, String> ReadAttributes(const ChunkBytes& chunk, ExportManifestElement& element) const {
                constexpr uint64_t kHeaderAt = kNodeHeaderBytes + kPairBytes;
                const uint16_t start = chunk.U16(kHeaderAt);
                if (const uint16_t size = chunk.U16(kHeaderAt + 2); size != kAttributeBytes) {
                    return std::unexpected(Format("an attribute of {} bytes", size));
                }
                const uint16_t count = chunk.U16(kHeaderAt + 4);
                for (uint16_t index = 0; index < count; ++index) {
                    const uint64_t at = uint64_t{kNodeHeaderBytes} + start + uint64_t{index} * kAttributeBytes;
                    if (!chunk.Holds(at, kAttributeBytes)) {
                        return std::unexpected(String("an attribute is cut off"));
                    }
                    ExportManifestAttribute& attribute = element.attributes.push_back();
                    const uint32_t name = chunk.U32(at + 4);
                    attribute.type = chunk.U8(at + 15);
                    if (auto taken = Take(chunk.U32(at), attribute.namespaceUri); !taken) {
                        return taken;
                    }
                    if (auto taken = Take(name, attribute.name); !taken) {
                        return taken;
                    }
                    if (name < _ids.size()) {
                        attribute.resourceId = _ids[name];
                    }
                    if (attribute.type == kTypeString) {
                        if (auto taken = Take(chunk.U32(at + 16), attribute.text); !taken) {
                            return taken;
                        }
                    } else {
                        attribute.data = chunk.U32(at + 16);
                    }
                    if (auto taken = Take(chunk.U32(at + 8), attribute.raw); !taken) {
                        return taken;
                    }
                }
                return {};
            }

            ChunkBytes _data;
            ExportAndroidManifest _manifest;
            Vector<String> _strings;
            Vector<uint32_t> _ids;
            Vector<ExportManifestElement*> _open;
            bool _hasRoot = false;
        };

        // --- writing -----------------------------------------------------------------------------------------------

        void PutU16(Vector<uint8_t>& out, uint16_t value) {
            out.push_back(static_cast<uint8_t>(value));
            out.push_back(static_cast<uint8_t>(value >> 8));
        }

        void PutU32(Vector<uint8_t>& out, uint32_t value) {
            PutU16(out, static_cast<uint16_t>(value));
            PutU16(out, static_cast<uint16_t>(value >> 16));
        }

        void PutBytes(Vector<uint8_t>& out, const Vector<uint8_t>& bytes) {
            out.insert(out.end(), bytes.begin(), bytes.end());
        }

        void PutChunk(Vector<uint8_t>& out, uint16_t kind, uint16_t headerSize, const Vector<uint8_t>& body) {
            PutU16(out, kind);
            PutU16(out, headerSize);
            PutU32(out, static_cast<uint32_t>(kChunkHeaderBytes + body.size()));
            PutBytes(out, body);
        }

        void PutNode(Vector<uint8_t>& out, uint16_t kind, uint32_t line, uint32_t comment, const Vector<uint8_t>& body) {
            Vector<uint8_t> node;
            PutU32(node, line);
            PutU32(node, comment);
            PutBytes(node, body);
            PutChunk(out, kind, kNodeHeaderBytes, node);
        }

        /// The strings of a file. A name with a resource id is apart from the same text used otherwise: the system takes the id of a name from its place in
        /// the pool
        class StringPool {
        public:
            using Name = Pair<uint32_t, String>;

            /// @p names are the names with a resource id, ordered and each there once
            explicit StringPool(const Vector<Name>& names) {
                for (const Name& name : names) {
                    _ids.push_back(name.first);
                    _strings.push_back(name.second);
                }
            }

            uint32_t Text(const String& value) {
                const auto found = eastl::find(_strings.begin() + _ids.size(), _strings.end(), value);
                if (found != _strings.end()) {
                    return static_cast<uint32_t>(found - _strings.begin());
                }
                _strings.push_back(value);
                return static_cast<uint32_t>(_strings.size() - 1);
            }

            uint32_t Text(const Optional<String>& value) {
                return value ? Text(*value) : kNoString;
            }

            uint32_t NameOf(const ExportManifestAttribute& attribute) {
                if (!attribute.resourceId) {
                    return Text(attribute.name);
                }
                size_t index = 0;
                while (_ids[index] != *attribute.resourceId || _strings[index] != attribute.name) {
                    ++index;
                }
                return static_cast<uint32_t>(index);
            }

            const Vector<uint32_t>& Ids() const {
                return _ids;
            }
            const Vector<String>& Strings() const {
                return _strings;
            }

        private:
            Vector<uint32_t> _ids;
            Vector<String> _strings;
        };

        bool PutUtf8Length(Vector<uint8_t>& out, size_t length) {
            if (length > kMaxUtf8Length) {
                return false;
            }
            if (length > kLongUtf8Length) {
                out.push_back(static_cast<uint8_t>(0x80 | (length >> 8)));
            }
            out.push_back(static_cast<uint8_t>(length));
            return true;
        }

        /// False for a text too long for the pool
        bool PutPoolString(Vector<uint8_t>& out, StringView text, bool utf8) {
            Vector<uint16_t> units;
            size_t pos = 0;
            while (pos < text.size()) {
                char32_t code = Utf8::DecodeNext(text, pos);
                if (code >= kSurrogateOffset) {
                    code -= kSurrogateOffset;
                    units.push_back(static_cast<uint16_t>(kHighSurrogateFirst + (code >> kSurrogateBits)));
                    units.push_back(static_cast<uint16_t>(kLowSurrogateFirst + (code & ((1u << kSurrogateBits) - 1))));
                } else {
                    units.push_back(static_cast<uint16_t>(code));
                }
            }
            if (!utf8) {
                if (units.size() > kLongUtf16Length) {
                    PutU16(out, static_cast<uint16_t>(0x8000 | (units.size() >> 16)));
                }
                PutU16(out, static_cast<uint16_t>(units.size()));
                for (const uint16_t unit : units) {
                    PutU16(out, unit);
                }
                PutU16(out, 0);
                return true;
            }
            // Each unit on its own, so a character beyond the first 64 K is two surrogates of three bytes, as Android writes it
            Vector<uint8_t> data;
            for (const uint16_t unit : units) {
                if (unit < 0x80) {
                    data.push_back(static_cast<uint8_t>(unit));
                } else if (unit < 0x800) {
                    data.push_back(static_cast<uint8_t>(0xC0 | (unit >> 6)));
                    data.push_back(static_cast<uint8_t>(0x80 | (unit & 0x3F)));
                } else {
                    data.push_back(static_cast<uint8_t>(0xE0 | (unit >> 12)));
                    data.push_back(static_cast<uint8_t>(0x80 | ((unit >> 6) & 0x3F)));
                    data.push_back(static_cast<uint8_t>(0x80 | (unit & 0x3F)));
                }
            }
            if (!PutUtf8Length(out, units.size()) || !PutUtf8Length(out, data.size())) {
                return false;
            }
            PutBytes(out, data);
            out.push_back(0);
            return true;
        }

        std::expected<void, String> PutPool(Vector<uint8_t>& out, const Vector<String>& strings, bool utf8) {
            Vector<uint8_t> data;
            Vector<uint32_t> offsets;
            for (const String& text : strings) {
                offsets.push_back(static_cast<uint32_t>(data.size()));
                if (!PutPoolString(data, text, utf8)) {
                    return std::unexpected(Format("a text of the manifest is too long: {} bytes", text.size()));
                }
            }
            while (data.size() % sizeof(uint32_t) != 0) {
                data.push_back(0);
            }
            Vector<uint8_t> body;
            PutU32(body, static_cast<uint32_t>(strings.size()));
            PutU32(body, 0);
            PutU32(body, utf8 ? kUtf8PoolFlag : 0);
            PutU32(body, static_cast<uint32_t>(kPoolHeaderBytes + sizeof(uint32_t) * strings.size()));
            PutU32(body, 0);
            for (const uint32_t offset : offsets) {
                PutU32(body, offset);
            }
            PutBytes(body, data);
            PutChunk(out, kStringPoolChunk, kPoolHeaderBytes, body);
            return {};
        }

        void CollectNames(const ExportManifestElement& element, Vector<StringPool::Name>& names) {
            for (const ExportManifestAttribute& attribute : element.attributes) {
                if (attribute.resourceId) {
                    names.emplace_back(*attribute.resourceId, attribute.name);
                }
            }
            for (const ExportManifestElement& child : element.children) {
                CollectNames(child, names);
            }
        }

        /// By resource id, those without one behind. Ties keep the order of the element, which the two pointers into its attributes have
        bool ComesBefore(const ExportManifestAttribute* left, const ExportManifestAttribute* right) {
            if (left->resourceId.has_value() != right->resourceId.has_value()) {
                return left->resourceId.has_value();
            }
            if (left->resourceId != right->resourceId) {
                return *left->resourceId < *right->resourceId;
            }
            return left < right;
        }

        void PutElement(Vector<uint8_t>& out, const ExportManifestElement& element, StringPool& pool) {
            Vector<const ExportManifestAttribute*> attributes;
            for (const ExportManifestAttribute& attribute : element.attributes) {
                attributes.push_back(&attribute);
            }
            eastl::sort(attributes.begin(), attributes.end(), &ComesBefore);

            const auto placeOf = [&attributes](Optional<StringView> namespaceUri, StringView name) {
                for (size_t index = 0; index < attributes.size(); ++index) {
                    const ExportManifestAttribute& found = *attributes[index];
                    const bool sameNamespace = namespaceUri ? found.namespaceUri && StringView(found.namespaceUri->data(), found.namespaceUri->size()) == *namespaceUri : !found.namespaceUri;
                    if (sameNamespace && StringView(found.name.data(), found.name.size()) == name) {
                        return static_cast<uint16_t>(index + 1);
                    }
                }
                return uint16_t{0};
            };

            // The order of the calls of the pool is the order of its strings
            const uint32_t namespaceUri = pool.Text(element.namespaceUri);
            const uint32_t name = pool.Text(element.name);
            const uint32_t comment = pool.Text(element.comment);
            Vector<uint8_t> body;
            PutU32(body, namespaceUri);
            PutU32(body, name);
            PutU16(body, kElementHeaderBytes + kPairBytes);
            PutU16(body, kAttributeBytes);
            PutU16(body, static_cast<uint16_t>(attributes.size()));
            PutU16(body, placeOf(kAndroidNamespace, "id"));
            PutU16(body, placeOf({}, "class"));
            PutU16(body, placeOf({}, "style"));
            for (const ExportManifestAttribute* attribute : attributes) {
                const uint32_t attributeNamespace = pool.Text(attribute->namespaceUri);
                const uint32_t attributeName = pool.NameOf(*attribute);
                const uint32_t raw = pool.Text(attribute->raw);
                const uint32_t value = attribute->type == kTypeString ? pool.Text(attribute->text) : attribute->data;
                PutU32(body, attributeNamespace);
                PutU32(body, attributeName);
                PutU32(body, raw);
                PutU16(body, kTypedValueBytes);
                body.push_back(0);
                body.push_back(attribute->type);
                PutU32(body, value);
            }
            PutNode(out, kStartElementChunk, element.line, comment, body);
            for (const ExportManifestElement& child : element.children) {
                PutElement(out, child, pool);
            }
            Vector<uint8_t> end;
            PutU32(end, namespaceUri);
            PutU32(end, name);
            PutNode(out, kEndElementChunk, element.endLine, kNoString, end);
        }

        // --- a project's manifest ----------------------------------------------------------------------------------

        ExportManifestAttribute NumberAttribute(StringView name, uint32_t resourceId, uint8_t type, uint32_t value) {
            return ExportManifestAttribute{
                .namespaceUri = String(kAndroidNamespace.data(), kAndroidNamespace.size()), .name = String(name.data(), name.size()), .resourceId = resourceId, .type = type, .data = value};
        }

        ExportManifestAttribute TextAttribute(StringView name, uint32_t resourceId, const String& value) {
            ExportManifestAttribute attribute = NumberAttribute(name, resourceId, kTypeString, 0);
            attribute.text = value;
            attribute.raw = value;
            return attribute;
        }

        /// The attribute @p name of the android namespace, or of none
        ExportManifestAttribute* FindAttribute(ExportManifestElement& element, StringView name, bool android = true) {
            for (ExportManifestAttribute& attribute : element.attributes) {
                const bool sameNamespace =
                    android ? attribute.namespaceUri && StringView(attribute.namespaceUri->data(), attribute.namespaceUri->size()) == kAndroidNamespace : !attribute.namespaceUri;
                if (sameNamespace && StringView(attribute.name.data(), attribute.name.size()) == name) {
                    return &attribute;
                }
            }
            return nullptr;
        }

        std::expected<void, String> Replace(ExportManifestElement& element, ExportManifestAttribute value) {
            ExportManifestAttribute* found = FindAttribute(element, value.name, value.namespaceUri.has_value());
            if (!found) {
                return std::unexpected(Format("{} has no {} in <{}>", kPlayerManifest, value.name, element.name));
            }
            *found = eastl::move(value);
            return {};
        }

        /// Which of two conditions of one name would hold is anyone's guess
        std::expected<void, String> CheckNotDeclared(ExportManifestElement& root, const ExportAndroidSettings& settings) {
            for (ExportManifestElement& child : root.children) {
                const ExportManifestAttribute* named = FindAttribute(child, "name");
                if (!named || named->type != kTypeString) {
                    continue;
                }
                const auto same = [named](const auto& entry) { return entry.name == named->text; };
                const bool declared = (child.name == "uses-permission" && eastl::find_if(settings.permissions.begin(), settings.permissions.end(), same) != settings.permissions.end()) ||
                                      (child.name == "uses-feature" && eastl::find_if(settings.features.begin(), settings.features.end(), same) != settings.features.end());
                if (declared) {
                    return std::unexpected(Format("{} is already declared by {}: take it out of {}", named->text, kPlayerManifest, kExportPermissionsFile));
                }
            }
            return {};
        }

        /// The elements `android_apk.manifest_text` writes for the project's `permissions.json`, in its order, with the line @p line
        Vector<ExportManifestElement> DeclaredElements(const ExportAndroidSettings& settings, uint32_t line) {
            Vector<ExportManifestElement> elements;
            const auto add = [&elements, line](StringView tag, const String& name) -> ExportManifestElement& {
                ExportManifestElement& element = elements.push_back();
                element.name.assign(tag.data(), tag.size());
                element.line = line;
                element.endLine = line;
                element.attributes.push_back(TextAttribute("name", kNameId, name));
                return element;
            };
            for (const ExportAndroidFeature& feature : settings.features) {
                add("uses-feature", feature.name).attributes.push_back(NumberAttribute("required", kRequiredId, kTypeIntBoolean, feature.required ? kTrue : 0));
            }
            for (const ExportAndroidPermission& permission : settings.permissions) {
                ExportManifestElement& element = add("uses-permission", permission.name);
                if (permission.maxSdk) {
                    element.attributes.push_back(NumberAttribute("maxSdkVersion", kMaxSdkVersionId, kTypeIntDec, *permission.maxSdk));
                }
                if (permission.neverForLocation) {
                    element.attributes.push_back(NumberAttribute("usesPermissionFlags", kPermissionFlagsId, kTypeIntHex, kNeverForLocation));
                }
            }
            return elements;
        }

    }  // namespace

    std::expected<ExportAndroidManifest, String> ReadExportAndroidManifest(Span<const uint8_t> bytes) {
        return ManifestReader(bytes).Read();
    }

    std::expected<Vector<uint8_t>, String> WriteExportAndroidManifest(const ExportAndroidManifest& manifest) {
        Vector<StringPool::Name> names;
        CollectNames(manifest.root, names);
        eastl::sort(names.begin(), names.end());
        names.erase(eastl::unique(names.begin(), names.end()), names.end());
        StringPool pool(names);

        Vector<Pair<uint32_t, Vector<uint8_t>>> namespaces;
        for (const ExportManifestNamespace& entry : manifest.namespaces) {
            const uint32_t prefix = pool.Text(entry.prefix);
            const uint32_t uri = pool.Text(entry.uri);
            auto& [line, pair] = namespaces.push_back();
            line = entry.line;
            PutU32(pair, prefix);
            PutU32(pair, uri);
        }
        Vector<uint8_t> nodes;
        for (const auto& [line, pair] : namespaces) {
            PutNode(nodes, kStartNamespaceChunk, line, kNoString, pair);
        }
        PutElement(nodes, manifest.root, pool);
        for (auto entry = namespaces.rbegin(); entry != namespaces.rend(); ++entry) {
            PutNode(nodes, kEndNamespaceChunk, entry->first, kNoString, entry->second);
        }

        Vector<uint8_t> body;
        if (auto put = PutPool(body, pool.Strings(), manifest.utf8); !put) {
            return std::unexpected(put.error());
        }
        Vector<uint8_t> ids;
        for (const uint32_t id : pool.Ids()) {
            PutU32(ids, id);
        }
        PutChunk(body, kResourceMapChunk, kChunkHeaderBytes, ids);
        PutBytes(body, nodes);
        Vector<uint8_t> file;
        PutChunk(file, kXmlChunk, kChunkHeaderBytes, body);
        return file;
    }

    std::expected<Vector<uint8_t>, String> RewriteExportAndroidManifest(Span<const uint8_t> player, const ExportAndroidSettings& settings) {
        auto manifest = ReadExportAndroidManifest(player);
        if (!manifest) {
            return std::unexpected(manifest.error());
        }
        ExportManifestElement& root = manifest->root;
        const auto isApplication = [](const ExportManifestElement& element) { return element.name == "application"; };
        const auto isActivity = [](const ExportManifestElement& element) { return element.name == "activity"; };
        const auto application = eastl::find_if(root.children.begin(), root.children.end(), isApplication);
        if (root.name != "manifest" || eastl::count_if(root.children.begin(), root.children.end(), isApplication) != 1 ||
            eastl::none_of(application->children.begin(), application->children.end(), isActivity)) {
            return std::unexpected(Format("{} has no application with an activity", kPlayerManifest));
        }
        if (auto checked = CheckNotDeclared(root, settings); !checked) {
            return std::unexpected(checked.error());
        }

        ExportManifestAttribute package{.name = "package", .type = kTypeString, .text = settings.package, .raw = settings.package};
        Vector<Pair<ExportManifestElement*, ExportManifestAttribute>> changes;
        changes.emplace_back(&root, eastl::move(package));
        changes.emplace_back(&root, NumberAttribute("versionCode", kVersionCodeId, kTypeIntDec, settings.versionCode));
        changes.emplace_back(&root, TextAttribute("versionName", kVersionNameId, settings.versionName));
        changes.emplace_back(&*application, TextAttribute("label", kLabelId, settings.label));
        for (ExportManifestElement& activity : application->children) {
            if (isActivity(activity)) {
                changes.emplace_back(&activity, TextAttribute("label", kLabelId, settings.label));
                changes.emplace_back(&activity, NumberAttribute("screenOrientation", kScreenOrientationId, kTypeIntDec, ScreenOrientation(settings.orientation)));
            }
        }
        for (auto& [element, value] : changes) {
            if (auto replaced = Replace(*element, eastl::move(value)); !replaced) {
                return std::unexpected(replaced.error());
            }
        }

        // Last: it moves the application, which the changes point into
        const auto place = application - root.children.begin();
        const Vector<ExportManifestElement> declared = DeclaredElements(settings, application->line);
        root.children.insert(root.children.begin() + place, declared.begin(), declared.end());
        return WriteExportAndroidManifest(*manifest);
    }

}  // namespace BECore
