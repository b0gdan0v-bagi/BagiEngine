#pragma once

#include <BECore/Config/XmlDocument.h>
#include <BECore/Config/XmlNode.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// A finding about a document: @p text with its line, where 0 is a line that is not known
    [[nodiscard]] inline String AtLine(String text, int32_t line) {
        return line == 0 ? text : Format("{} (line {})", text, line);
    }

    /**
     * @brief Reads a text that is one XML document into @p object, strictly: a wrong value or layout is a finding, never skipped
     *
     * @param document takes the text, so the caller's own checks can ask it for lines
     * @param findings gets what is wrong with the text, the errors before the warnings
     * @return false when @p object was not read at all, and then @p findings holds why
     */
    template <typename TObject>
    [[nodiscard]] bool ReadStrictDocument(XmlDocument& document, StringView xmlText, StringView rootName, TObject& object, Vector<String>& findings) {
        if (!document.LoadFromString(xmlText)) {
            findings.push_back(String("the text is not XML"));
            return false;
        }
        const XmlNode root = document.GetRoot();
        if (root.Name() != rootName) {
            findings.push_back(Format("the root element is '{}', not '{}'", root.Name(), rootName));
            return false;
        }

        XmlDeserializer deserializer;
        deserializer.SetDiagnostics(DiagnosticsMode::Error);
        deserializer.SetStrictValues(true);
        deserializer.SetStrictLayout(true);
        if (!deserializer.LoadFromXmlNode(root, &document.GetLines())) {
            findings.push_back(String("the document cannot be read"));
            return false;
        }
        object.Deserialize(deserializer);
        deserializer.FinishLoad();

        const auto add = [&findings](const DeserializeError& error) {
            findings.push_back(AtLine(error.path.empty() ? error.errorMessage : Format("{}: {}", error.path, error.errorMessage), error.line));
        };
        for (const DeserializeError& error : deserializer.GetErrors()) {
            add(error);
        }
        for (const DeserializeError& warning : deserializer.GetWarnings()) {
            add(warning);
        }
        return true;
    }

}  // namespace BECore
