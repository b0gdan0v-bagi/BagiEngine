#pragma once

// What the suites that load a `Value` from a document share. The document types are those of ValueTestTypes.h

#include <BECore/Format/Format.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/ReflectedRoundTrip.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    inline constexpr StringView kState = "State";
    inline constexpr StringView kContext = R"(<context caster="ValueUnitStats" cast="ValueCastInfo"/>)";

    /// Loads `<root><State>@p children</State></root>` into @p target; the caller has the link scope open. Every error and warning, one text
    template <typename Struct>
    String LoadXml(StringView children, Struct& target, DiagnosticsMode diagnostics = DiagnosticsMode::Off, bool strict = false) {
        XmlDeserializer reader;
        reader.SetDiagnostics(diagnostics);
        reader.SetStrictValues(strict);
        const String xml = Format("<root><State>{}</State></root>", children);
        EXPECT_TRUE(reader.LoadFromString(xml)) << xml.c_str();
        return ReadAndReport(reader, target);
    }

}  // namespace BECore::Tests
