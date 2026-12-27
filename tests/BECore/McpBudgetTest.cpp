// The text an agent reads at every connection: `tools/list` and `instructions` of the editor's MCP table stay within a byte budget.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Mcp/McpTable.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Bytes of the answer to `tools/list` and of `instructions`. Every agent reads both every turn, so a new tool pays for itself by a cut elsewhere in
        // `tools/list` before a constant is raised, and a raise states its reason.
        // `paused` of `play` has its bytes: an agent holds the app by it, where the only other way is a toggle whose state it cannot name. `frame_stats`,
        // `script_profile` and `audio_set` have theirs: what a person reads in a panel or sets with a slider had no call of an agent. `old` of
        // `script_write` has its own: a fix of one line sends one line. `asset_make` has its own: a shape or a blip a person makes in the Asset
        // Browser has no other call. `input_play` has its own: a person plays by holding keys while the app runs, which a call per press and per `step`
        // does not do in a number of turns an agent has. `script_state` has its own: what a script holds in `self` shows in no scene read, so a mechanic
        // could only be checked by playing up to it. `components` of `scene_add_node` and `count`, `step` and `columns` of `scene_duplicate_node` have theirs:
        // a node or a grid that took a call per component and per copy takes one. `state_dump` and `state_load` have theirs: the other rows have no prose left that the guide could take.
        // `scene_move_component` and `index` / `script` of `script_state` have theirs: the scripts of one node run in their order, which no other call changes,
        // and one of several is read only when named. `terrain_edit` and `terrain_paint` have theirs: a height map is a binary file and a weight map a
        // picture, so no other call shapes or paints the ground; their grammar is in the guide topic `tools`.
        // `editor_changes` and `editor_change_settle` have theirs: what an agent changed and the person has not decided on has no other read.
        // The four `artgen_*` have theirs: an order to the machine that draws is followed and accepted by the seeds of its variants, which no
        // panel field or command row answers. `artgen_inbox` has its own: art that arrived while nobody looked has no other read.
        // `frame_costs` has its own: what makes a 3D frame heavy shows in no other read, and no row had prose left to cut for it.
        // `render_quality_preview` has its own: what a weaker device draws shows in no other call, and no row had prose left to cut for it.
        // `artgen_sources` has its own: which place makes the art has no other read or write.
        // `device_screenshot` has its own: a picture reaches a client only as a tool's image, and no row had prose left to cut for it.
        // The three `scenario_*` have theirs: a project of data and scripts has no Python and no other way to write or run a playtest of its own
        // `project_history` and `project_restore` have theirs: a script or a deleted file an agent wants back has no other call, `undo` reaching no file.
        // `walk_to` has its own: a person walks a hero by the keys while they look, which takes an agent a call per turn of the way and a wall between
        // takes its own steering; the other rows have no prose left that the guide could take.
        // `replace` and `person_agreed` of `asset_import` have theirs: a file that content uses cannot be deleted and imported again, so no other calls replace it
        // The camera, the framed node and `ui` of `viewport_screenshot` have theirs: a look from another side had no call but moving a camera node of the scene
        // `frames` and `every` of it have theirs: movement shows in no single picture, and a `step` with a screenshot per moment costs a turn each
        constexpr size_t kToolsListBudget = 29200;
        constexpr size_t kInstructionsBudget = 1250;
        constexpr size_t kTotalBudget = 30450;

        constexpr const char* kHowToCut = "Both texts are loaded into every turn of every agent. Cut before raising a budget (tools/control/CLAUDE.md, \"The editor's own MCP "
                                          "server\"): move prose to tools/control/guide/tools.md, shorten the row of tools/control/bagi_native_texts.py, then run "
                                          "tools/control/export_mcp.py.";

    }  // namespace

    class McpBudgetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(McpBudgetTest, ToolsListAndInstructionsStayWithinTheirBudget) {
        auto table = McpTable::LoadEngine(CoreManager::GetFileSystem());
        ASSERT_TRUE(table.has_value()) << table.error().c_str();

        const size_t toolsList = (*table)->GetToolsListResult().size();
        const size_t instructions = (*table)->GetInstructions().size();

        EXPECT_LE(toolsList, kToolsListBudget) << "tools/list is " << toolsList << " bytes, budget " << kToolsListBudget << ". " << kHowToCut;
        EXPECT_LE(instructions, kInstructionsBudget) << "instructions are " << instructions << " bytes, budget " << kInstructionsBudget << ". " << kHowToCut;
        EXPECT_LE(toolsList + instructions, kTotalBudget) << "tools/list and instructions are " << toolsList + instructions << " bytes, budget " << kTotalBudget << ". " << kHowToCut;
    }

}  // namespace BECore::Tests
