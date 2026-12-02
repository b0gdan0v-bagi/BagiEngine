#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Tutorial/TutorialHost.h>
#include <BECore/Tutorial/TutorialLibrary.h>
#include <BECore/TutorialTestTypes.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Values/Context.h>
#include <EASTL/algorithm.h>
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

    /// The library of the XML text @p xml; a refusal fails the case and gives an empty library
    inline TutorialLibrary RequireTutorials(StringView xml) {
        auto loaded = ReadTutorialXml(xml);
        if (!loaded.has_value()) {
            ADD_FAILURE() << JoinTutorialProblems(loaded.error()).c_str();
            return {};
        }
        return std::move(*loaded);
    }

    /// The scripted game: a case writes `view` and the conditions read it at the first level of the library's context
    class ScriptedTutorialGame final : public ITutorialHost {
    public:
        explicit ScriptedTutorialGame(const TutorialLibrary& library) : context(library.context) {
            if (library.context.Size() > 0) {
                context.Set(0, view);
            }
        }

        const Context* GetTutorialContext() override {
            return readable ? &context : nullptr;
        }

        bool HasTutorialSituation(PoolString name) const override {
            return eastl::find(situations.begin(), situations.end(), name) != situations.end();
        }

        bool PrepareTutorialSituation(PoolString name, StringView argument) override {
            requests.push_back(Format("{}:{}", name.ToStringView(), argument));
            return !prepare || prepare();
        }

        Optional<Rect> GetTutorialRect(PoolString name) override {
            return name == "spot"_intern ? spot : Optional<Rect>{};
        }

        TutorialTestData::TutorialTestView view;
        Context context;
        /// The string table the runners of this game take
        UIStrings strings;
        /// False: the game has nothing to read now
        bool readable = true;
        /// The situations the game says it can make
        Vector<PoolString> situations;
        /// What was asked for, `name:argument` each
        Vector<String> requests;
        /// What the game does when asked, its answer included; empty: it can
        MoveOnlyFunction<bool()> prepare;
        /// Where the thing the game calls `spot` is; empty: not on screen
        Optional<Rect> spot;
    };

}  // namespace BECore::Tests
