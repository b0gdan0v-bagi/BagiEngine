#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Types/Types.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The object a saved value is under when a suite names no other
    inline constexpr StringView kSavedRoot = "State";

    /// Path and message of every error, one line each
    inline String ErrorsOf(const IDeserializer& reader) {
        String out;
        for (const DeserializeError& report : reader.GetErrors()) {
            AppendFormat(out, "{}: {}\n", report.path, report.errorMessage);
        }
        return out;
    }

    /// The errors of ErrorsOf(), then the warnings in the same form
    inline String ReportsOf(const IDeserializer& reader) {
        String out = ErrorsOf(reader);
        for (const DeserializeError& report : reader.GetWarnings()) {
            AppendFormat(out, "{}: {}\n", report.path, report.errorMessage);
        }
        return out;
    }

    template <typename TValue>
    String SaveXml(const TValue& value, StringView root = kSavedRoot) {
        XmlSerializer serializer;
        if (serializer.BeginObject(root)) {
            value.Serialize(serializer);
            serializer.EndObject();
        }
        return serializer.SaveToString();
    }

    template <typename TValue>
    Vector<uint8_t> SaveBinary(const TValue& value, StringView root = kSavedRoot) {
        BinarySerializer serializer;
        if (serializer.BeginObject(root)) {
            value.Serialize(serializer);
            serializer.EndObject();
        }
        return serializer.GetData();
    }

    /// Reads the object @p root of a loaded @p reader into @p target; false, with nothing read, when there is no such object
    template <typename TReader, typename TValue>
    [[nodiscard]] bool ReadReflected(TReader& reader, TValue& target, StringView root = kSavedRoot) {
        if (!reader.BeginObject(root)) {
            return false;
        }
        target.Deserialize(reader);
        reader.EndObject();
        return true;
    }

    /// ReadReflected() that fails the test without the object, and answers ReportsOf()
    template <typename TReader, typename TValue>
    String ReadAndReport(TReader& reader, TValue& target, StringView root = kSavedRoot) {
        EXPECT_TRUE(ReadReflected(reader, target, root));
        return ReportsOf(reader);
    }

    /// Loads the XML text @p xml into @p target with a reader in its default state; every report, one text
    template <typename TValue>
    String LoadSavedXml(const String& xml, TValue& target, StringView root = kSavedRoot) {
        XmlDeserializer reader;
        EXPECT_TRUE(reader.LoadFromString(xml)) << xml.c_str();
        return ReadAndReport(reader, target, root);
    }

    /// LoadSavedXml() for the binary form
    template <typename TValue>
    String LoadSavedBinary(const Vector<uint8_t>& data, TValue& target, StringView root = kSavedRoot) {
        BinaryDeserializer reader;
        EXPECT_TRUE(reader.LoadFromBuffer(data));
        return ReadAndReport(reader, target, root);
    }

}  // namespace BECore::Tests
