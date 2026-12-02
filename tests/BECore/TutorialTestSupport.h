#pragma once

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Tutorial/TutorialLibrary.h>
#include <BECore/TutorialTestTypes.h>
#include <BECore/Types/Types.h>
#include <expected>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// A document over the scripted game: the context `view` and @p tutorials, the `<tutorial>` elements
    inline String TutorialDocument(StringView tutorials) {
        return Format(R"(<Tutorials><context view="TutorialTestView"/><tutorials>{}</tutorials></Tutorials>)", tutorials);
    }

    /// A document with the one tutorial `t` of the steps @p steps
    inline String OneTutorial(StringView steps) {
        return TutorialDocument(Format(R"(<tutorial id="t"><steps>{}</steps></tutorial>)", steps));
    }

    /// `ReadTutorialLibrary` of the XML text @p xml
    inline std::expected<TutorialLibrary, Vector<String>> ReadTutorialXml(StringView xml) {
        XmlDeserializer reader;
        EXPECT_TRUE(reader.LoadFromString(xml)) << String(xml).c_str();
        return ReadTutorialLibrary(reader, "TutorialTest");
    }

    /// The messages of a refusal as one text, a line each
    inline String JoinTutorialProblems(const Vector<String>& problems) {
        String text;
        for (const String& problem : problems) {
            AppendFormat(text, "{}\n", problem);
        }
        return text;
    }

}  // namespace BECore::Tests
