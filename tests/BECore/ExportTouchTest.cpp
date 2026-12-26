#include <BECore/ExportTrees.h>
#include <BECore/ExportWebCases.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Export/ExportTouch.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Path EngineRoot() {
            return Path(__FILE__).Parent().Parent().Parent();
        }

        Vector<String> CaseNames(const JsonView& entry, StringView key) {
            Vector<String> names;
            if (const Optional<JsonView> list = entry.Find(key)) {
                for (const JsonView item : list->Items()) {
                    String name;
                    EXPECT_TRUE(item.ReadText(name));
                    names.push_back(eastl::move(name));
                }
            }
            return names;
        }

    }  // namespace

    TEST(ExportTouchTest, APhoneCannotGiveWhatTheExportScriptSays) {
        const String text = ReadFile(EngineRoot() / "tools" / "export" / "tests" / "touch_cases.json");
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text).has_value());
        const JsonView cases(tape, 0);
        ASSERT_GT(cases.Size(), 0u);

        for (const JsonView entry : cases.Items()) {
            const String title = CaseText(entry, "name");
            SCOPED_TRACE(title.c_str());
            const TestTempFolder folder{"export_touch"};
            const Path content(folder.PathOf("content"));
            const Path engine(folder.PathOf("engine"));
            WriteFile(engine / "config/InputActions.xml", CaseText(entry, "engine"));
            ASSERT_NO_FATAL_FAILURE(WriteCaseProject(content, entry));
            const ExportTree before = ReadExportTree(content);

            const auto names = FindExportWithoutTouch(content, engine);

            ASSERT_TRUE(names.has_value()) << names.error().c_str();
            EXPECT_EQ(*names, CaseNames(entry, "expected"));
            EXPECT_EQ(ReadExportTree(content), before);
        }
    }

    TEST(ExportTouchTest, TheSampleAndTheTemplatesArePlayedByTouch) {
        const Path player = EngineRoot() / "tools" / "player";
        Vector<Path> projects{player / "projects" / "sample"};
        const Path templates = player / "templates";
        const auto listed = WalkDirectory(templates.View(), WalkMode::Folder, [&](StringView name, FileKind kind) {
            if (kind == FileKind::Directory) {
                projects.push_back(templates / name);
            }
            return true;
        });
        ASSERT_TRUE(listed.has_value());
        ASSERT_GT(projects.size(), 1u);

        for (const Path& project : projects) {
            SCOPED_TRACE(project.CStr());
            const auto names = FindExportWithoutTouch(project, EngineRoot());
            ASSERT_TRUE(names.has_value()) << names.error().c_str();
            EXPECT_TRUE(names->empty()) << names->front().c_str();
        }
    }

}  // namespace BECore::Tests
