#include <BECore/ScopedEditorVariable.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/ImGuiWidget.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(ImGuiIniPathTest, TheIniFileLiesInTheEditorUserFolder) {
        // Nothing is written; the person's folder is replaced so that a broken rule still names no real one
        const Path person = TestTempDirectory("ImGuiIniPathPerson");
        SetEditorPersonDirectory(person);
        const ScopeGuard restorePerson([] { SetEditorPersonDirectory({}); });
        EngineEnvironment::EnsureCoreServices();
        const ScopedEditorVariable variable;

        EXPECT_EQ(ImGuiIniPath(), person / "imgui.ini");

        const Path chosen = TestTempDirectory("ImGuiIniPathChosen");
        ScopedEditorVariable::Set(chosen.CStr());
        EXPECT_EQ(ImGuiIniPath(), chosen / "imgui.ini");
    }

}  // namespace BECore::Tests
