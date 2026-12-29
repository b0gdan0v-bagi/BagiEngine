// The writers against the limits of the readers (Reflection/ReaderLimits.h): what a serializer writes one below a limit and at it, the
// deserializer of the same format reads back equal. The refusals of the readers above the limits are ReaderLimitsTest.cpp.
//
// Left out, each row for its reason:
// - above a limit: the binary writer refuses (BinarySerializerTest.cpp), the XML writer does not know the limits;
// - a binary stream or a save file at kMaxBinaryStreamBytes: SaveGameTest pins the size of a save;
// - a JSON document at kMaxJsonDocumentBytes: too heavy for a Debug test.

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        CORE_ENUM(WireFormat, uint8_t, Binary, Xml, Json)

        String ErrorsOf(const IDeserializer& reader) {
            String text;
            for (const DeserializeError& error : reader.GetErrors()) {
                AppendFormat(text, "{}: {}\n", error.path, error.errorMessage);
            }
            return text;
        }

        template <typename TRead>
        void ReadBack(IDeserializer& reader, bool loaded, TRead&& read) {
            ASSERT_TRUE(loaded) << ErrorsOf(reader).c_str();
            read(reader);
            EXPECT_FALSE(reader.HasErrors()) << ErrorsOf(reader).c_str();
        }

        /// @p write fills the writer of @p format, @p read checks what the reader of the same format makes of it
        template <typename TWrite, typename TRead>
        void RoundTrip(WireFormat format, TWrite&& write, TRead&& read) {
            switch (format) {
                case WireFormat::Binary: {
                    BinarySerializer writer;
                    write(writer);
                    BinaryDeserializer reader;
                    const bool loaded = reader.LoadFromBuffer(writer.GetData());
                    ReadBack(reader, loaded, read);
                    break;
                }
                case WireFormat::Xml: {
                    XmlSerializer writer;
                    write(writer);
                    const String text = writer.SaveToString();
                    XmlDeserializer reader;
                    const bool loaded = reader.LoadFromString(text);
                    ReadBack(reader, loaded, read);
                    break;
                }
                case WireFormat::Json: {
                    String text;
                    JsonWriter json(text);
                    JsonStreamSerializer writer(json);
                    write(writer);
                    writer.Finish();
                    ASSERT_TRUE(json.IsValid());
                    JsonDeserializer reader;
                    const bool loaded = reader.Load(StringView(text));
                    ReadBack(reader, loaded, read);
                    break;
                }
            }
        }

        void ArrayElements(WireFormat format, size_t size) {
            Vector<int32_t> written;
            written.reserve(size);
            for (size_t i = 0; i < size; ++i) {
                written.push_back(static_cast<int32_t>(i));
            }
            RoundTrip(
                format, [&](ISerializer& writer) { Ser::Save(writer, written, "list"); },
                [&](IDeserializer& reader) {
                    Vector<int32_t> read;
                    ASSERT_TRUE(Ser::Load(reader, read, "list"));
                    ASSERT_EQ(read.size(), written.size());
                    EXPECT_TRUE(read == written);
                });
        }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        void PoolStringBytes(WireFormat format, size_t size) {
            // Two texts, so that neither value can be read from the other's place
            const PoolString attribute = PoolString::Intern(StringView(String(size, 'a')));
            const PoolString element = PoolString::Intern(StringView(String(size, 'e')));
            RoundTrip(
                format,
                [&](ISerializer& writer) {
                    writer.WriteAttribute("attr", attribute);
                    writer.Write("element", element);
                },
                [&](IDeserializer& reader) {
                    PoolString readAttribute;
                    PoolString readElement;
                    ASSERT_TRUE(reader.ReadAttribute("attr", readAttribute));
                    ASSERT_TRUE(reader.Read("element", readElement));
                    EXPECT_EQ(readAttribute, attribute);
                    EXPECT_EQ(readElement, element);
                });
        }

        /// @p levels objects inside each other, a number in the innermost
        void NestedObjects(WireFormat format, size_t levels) {
            const int32_t written = static_cast<int32_t>(levels);
            RoundTrip(
                format,
                [&](ISerializer& writer) {
                    for (size_t i = 0; i < levels; ++i) {
                        ASSERT_TRUE(writer.BeginObject("a")) << "level " << i;
                    }
                    writer.Write("v", written);
                    for (size_t i = 0; i < levels; ++i) {
                        writer.EndObject();
                    }
                },
                [&](IDeserializer& reader) {
                    for (size_t i = 0; i < levels; ++i) {
                        ASSERT_TRUE(reader.BeginObject("a")) << "level " << i;
                    }
                    int32_t read = 0;
                    ASSERT_TRUE(reader.Read("v", read));
                    EXPECT_EQ(read, written);
                    for (size_t i = 0; i < levels; ++i) {
                        reader.EndObject();
                    }
                });
        }

        /// @p levels arrays of one element inside each other, a number in the innermost element
        void NestedArrays(WireFormat format, size_t levels) {
            const int32_t written = static_cast<int32_t>(levels);
            RoundTrip(
                format,
                [&](ISerializer& writer) {
                    for (size_t i = 0; i < levels; ++i) {
                        size_t count = 1;
                        ASSERT_TRUE(writer.BeginArray("a", "item", count)) << "level " << i;
                        ASSERT_TRUE(writer.BeginArrayElement()) << "level " << i;
                    }
                    writer.Write("v", written);
                    for (size_t i = 0; i < levels; ++i) {
                        writer.EndArrayElement();
                        writer.EndArray();
                    }
                },
                [&](IDeserializer& reader) {
                    for (size_t i = 0; i < levels; ++i) {
                        size_t count = 0;
                        ASSERT_TRUE(reader.BeginArray("a", "item", count)) << "level " << i;
                        ASSERT_EQ(count, 1u);
                        ASSERT_TRUE(reader.BeginArrayElement()) << "level " << i;
                    }
                    int32_t read = 0;
                    ASSERT_TRUE(reader.Read("v", read));
                    EXPECT_EQ(read, written);
                    for (size_t i = 0; i < levels; ++i) {
                        reader.EndArrayElement();
                        reader.EndArray();
                    }
                });
        }
#pragma GCC diagnostic pop

        /// A document of exactly @p bytes bytes: one long text, as long as what the rest of the document leaves
        void DocumentBytes(WireFormat format, size_t bytes) {
            ASSERT_EQ(format, WireFormat::Xml) << "the only format whose document limit is walked here";
            const auto documentOf = [](const String& text) {
                XmlSerializer writer;
                writer.WriteAttribute("text", StringView(text));
                return writer.SaveToString();
            };
            const size_t around = documentOf(String("x")).size() - 1;
            const String written(bytes - around, 'x');
            const String document = documentOf(written);
            ASSERT_EQ(document.size(), bytes);

            XmlDeserializer reader;
            const bool loaded = reader.LoadFromString(document);
            ReadBack(reader, loaded, [&](IDeserializer& loadedReader) {
                String read;
                ASSERT_TRUE(loadedReader.ReadAttribute("text", read));
                ASSERT_EQ(read.size(), written.size());
                EXPECT_TRUE(read == written);
            });
        }

        struct LimitRow {
            const char* name;
            WireFormat format;
            size_t limit;  ///< The largest size the reader of the format takes, in what @p roundTrip counts
            void (*roundTrip)(WireFormat format, size_t size);
        };

        // Each format counts depth its own way. Binary: an object or an array element is a level under the document's scope. XML: the root,
        // every object, array and element is an entry. JSON: the root object, every object, array and element is a container.
        constexpr LimitRow kRows[] = {
            {"array elements", WireFormat::Binary, ReaderLimits::kMaxArrayElements, ArrayElements},
            {"array elements", WireFormat::Xml, ReaderLimits::kMaxArrayElements, ArrayElements},
            {"array elements", WireFormat::Json, ReaderLimits::kMaxArrayElements, ArrayElements},
            {"PoolString bytes", WireFormat::Binary, ReaderLimits::kMaxPoolStringBytes, PoolStringBytes},
            {"PoolString bytes", WireFormat::Xml, ReaderLimits::kMaxPoolStringBytes, PoolStringBytes},
            {"PoolString bytes", WireFormat::Json, ReaderLimits::kMaxPoolStringBytes, PoolStringBytes},
            {"nested objects", WireFormat::Binary, BinaryFormat::MaxDepth, NestedObjects},
            {"nested objects", WireFormat::Xml, ReaderLimits::kMaxXmlNesting - 1, NestedObjects},
            {"nested objects", WireFormat::Json, ReaderLimits::kMaxJsonNesting - 1, NestedObjects},
            {"nested arrays", WireFormat::Binary, BinaryFormat::MaxDepth, NestedArrays},
            {"nested arrays", WireFormat::Xml, (ReaderLimits::kMaxXmlNesting - 1) / 2, NestedArrays},
            {"nested arrays", WireFormat::Json, (ReaderLimits::kMaxJsonNesting - 1) / 2, NestedArrays},
            {"document bytes", WireFormat::Xml, ReaderLimits::kMaxXmlDocumentBytes, DocumentBytes},
        };

    }  // namespace

    TEST(ReaderLimitsRoundTripTest, WhatAWriterWritesBelowAndAtALimitItsReaderReads) {
        static_assert(std::size(kRows) > 0);
        for (const LimitRow& row : kRows) {
            for (const size_t size : {row.limit - 1, row.limit}) {
                SCOPED_TRACE(Format("{}, {}, {}", row.name, EnumUtils<WireFormat>::ToString(row.format), size).c_str());
                row.roundTrip(row.format, size);
            }
        }
    }

}  // namespace BECore::Tests
