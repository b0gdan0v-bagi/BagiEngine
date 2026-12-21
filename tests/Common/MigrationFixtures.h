#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Format/Format.h>
#include <BECore/Migrate/MigrationFile.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/Steps/EngineSteps.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <BECore/Types/Types.h>
#include <Common/TestFiles.h>
#include <algorithm>
#include <cstdint>
#include <gtest/gtest.h>

/// The fixture folders of the migration steps (`tools/migrate/tests/fixtures/<step>/`) and a run of one engine step over a text
namespace BECore::Tests::MigrationTwin {

    inline Path FixtureFolder(const char* step) {
        return Path(__FILE__).Parent().Parent().Parent() / "tools" / "migrate" / "tests" / "fixtures" / step;
    }

    /// The cases of a fixture folder with a `<case>.before.xml`, sorted: those with an `<case>.after.xml` when @p paired, else those without
    inline Vector<String> FixtureNames(const Path& folder, bool paired) {
        Vector<String> names;
        const StringView suffix = ".before.xml";
        const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView file, FileKind) {
            if (file.size() > suffix.size() && file.substr(file.size() - suffix.size()) == suffix) {
                const String name(file.substr(0, file.size() - suffix.size()));
                if (PathExists(folder / Format("{}.after.xml", name)) == paired) {
                    names.push_back(name);
                }
            }
            return true;
        });
        EXPECT_TRUE(walked.has_value()) << folder.CStr() << ": " << (walked ? "" : walked.error().c_str());
        std::sort(names.begin(), names.end());
        return names;
    }

    /// The names of the pairs
    inline Vector<String> CaseNames(const Path& folder) {
        return FixtureNames(folder, true);
    }

    /// The names of the files a step refuses: a `before` with no `after`
    inline Vector<String> RefusalNames(const Path& folder) {
        return FixtureNames(folder, false);
    }

    /// What one step makes of a text
    struct StepRun {
        String text;  ///< The document after the step, refused or not
        Vector<Migrate::MigrationNote> notes;
        Vector<Migrate::MigrationNote> failures;
    };

    /// Runs the engine's step that takes a file of @p fromVersion over @p source
    inline StepRun RunStep(uint32_t fromVersion, StringView source) {
        StepRun run;
        auto parsed = Migrate::XmlTextDocument::Parse(source);
        if (!parsed) {
            ADD_FAILURE() << parsed.error().ToString().c_str();
            return run;
        }
        for (const Migrate::MigrationStep& step : Migrate::EngineMigrationSteps()) {
            if (step.fromVersion != fromVersion) {
                continue;
            }
            Migrate::MigrationContext context;
            step.run(**parsed, context);
            run.text = (*parsed)->ToText();
            run.notes = std::move(context.Notes());
            run.failures = std::move(context.Failures());
            return run;
        }
        ADD_FAILURE() << "no step from version " << fromVersion;
        return run;
    }

    /// What the documents rule of the engine's step from @p fromVersion makes of a document named @p fileName
    inline StepRun RunDocumentStep(uint32_t fromVersion, StringView fileName, StringView source) {
        StepRun run;
        auto parsed = Migrate::XmlTextDocument::Parse(source);
        if (!parsed) {
            ADD_FAILURE() << parsed.error().ToString().c_str();
            return run;
        }
        for (const Migrate::MigrationStep& step : Migrate::EngineMigrationSteps()) {
            if (step.fromVersion != fromVersion || step.documents == nullptr) {
                continue;
            }
            Migrate::MigrationContext context;
            step.documents(**parsed, fileName, context);
            run.text = (*parsed)->ToText();
            run.notes = std::move(context.Notes());
            run.failures = std::move(context.Failures());
            return run;
        }
        ADD_FAILURE() << "no step over documents from version " << fromVersion;
        return run;
    }

    /// ExpectStepFixtures for the documents rule; @p fileNameOf gives the name a case's file has in a project
    inline void ExpectDocumentFixtures(uint32_t fromVersion, const Path& folder, String (*fileNameOf)(StringView caseName)) {
        for (const String& name : CaseNames(folder)) {
            SCOPED_TRACE(name.c_str());
            const String after = ReadFile(folder / Format("{}.after.xml", name));
            const StepRun migrated = RunDocumentStep(fromVersion, fileNameOf(name), ReadFile(folder / Format("{}.before.xml", name)));
            EXPECT_TRUE(migrated.failures.empty());
            EXPECT_STREQ(migrated.text.c_str(), after.c_str());
            const StepRun again = RunDocumentStep(fromVersion, fileNameOf(name), after);
            EXPECT_STREQ(again.text.c_str(), after.c_str());
            EXPECT_TRUE(again.notes.empty());
            EXPECT_TRUE(again.failures.empty());
        }
        for (const String& name : RefusalNames(folder)) {
            SCOPED_TRACE(name.c_str());
            auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps());
            ASSERT_TRUE(registry.has_value()) << registry.error().c_str();
            const Migrate::MigrationFileResult refused = Migrate::ProcessDocumentFile(fileNameOf(name), ReadFile(folder / Format("{}.before.xml", name)), *registry);
            EXPECT_FALSE(refused.failures.empty());
            EXPECT_FALSE(refused.after.has_value());
        }
    }

    /// The values of @p attribute (empty where it is absent) of the elements of @p source whose @p key is @p value
    inline Vector<String> ValuesWhere(StringView source, StringView key, StringView value, StringView attribute) {
        Vector<String> values;
        auto parsed = Migrate::XmlTextDocument::Parse(source);
        if (!parsed) {
            ADD_FAILURE() << parsed.error().ToString().c_str();
            return values;
        }
        for (const Migrate::XmlTextElement* element : (*parsed)->Root().Descendants()) {
            if (StringView(element->Get(key).value_or(String{})) == value) {
                values.push_back(element->Get(attribute).value_or(String{}));
            }
        }
        return values;
    }

    /// The content file @p source under every step of the engine
    inline Migrate::MigrationFileResult ProcessWithEngineSteps(StringView source) {
        auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps());
        if (!registry) {
            ADD_FAILURE() << registry.error().c_str();
            return {};
        }
        return Migrate::ProcessContentFile("config/nodes/X.xml", source, *registry);
    }

    /**
     * @brief The contract of a step over its fixtures
     *
     * A `before` gives its `after` byte for byte, the `after` comes out unchanged, and a `before` with no `after` is refused and
     * gets no new text.
     */
    inline void ExpectStepFixtures(uint32_t fromVersion, const Path& folder) {
        for (const String& name : CaseNames(folder)) {
            SCOPED_TRACE(name.c_str());
            const String after = ReadFile(folder / Format("{}.after.xml", name));
            const StepRun migrated = RunStep(fromVersion, ReadFile(folder / Format("{}.before.xml", name)));
            EXPECT_TRUE(migrated.failures.empty());
            EXPECT_STREQ(migrated.text.c_str(), after.c_str());
            const StepRun again = RunStep(fromVersion, after);
            EXPECT_STREQ(again.text.c_str(), after.c_str());
            EXPECT_TRUE(again.notes.empty());
            EXPECT_TRUE(again.failures.empty());
        }
        for (const String& name : RefusalNames(folder)) {
            SCOPED_TRACE(name.c_str());
            const Migrate::MigrationFileResult refused = ProcessWithEngineSteps(ReadFile(folder / Format("{}.before.xml", name)));
            EXPECT_FALSE(refused.failures.empty());
            EXPECT_FALSE(refused.after.has_value());
        }
    }

    /// The line @p line (from 1) of @p text
    inline String LineOf(StringView text, uint32_t line) {
        for (uint32_t at = 1; at < line && !text.empty(); ++at) {
            const size_t end = text.find('\n');
            text.remove_prefix(end == StringView::npos ? text.size() : end + 1);
        }
        return String(text.substr(0, text.find('\n')));
    }

}  // namespace BECore::Tests::MigrationTwin
