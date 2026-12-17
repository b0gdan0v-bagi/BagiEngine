// The text an agent reads at every connection: `tools/list` and `instructions` of the editor's MCP table stay within a byte budget.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Mcp/McpTable.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Bytes of the answer to `tools/list` and of `instructions`; raising one needs a reason, see the message below.
        // The jobs' three tools (job_status, job_cancel, job_list) took 850 bytes of the first and 800 of the total.
        // The document tools doc_put, doc_list_insert and doc_list_remove and the `scope` of doc_list took 1340 bytes of the first and of the total.
        // The `node`, `component` and `index` of those three tools (a node file takes them) took 820 bytes of the first and of the total.
        // scene_find, scene_duplicate_node and the `project` param of content_validate took 1395 bytes of both.
        // asset_list and asset_import (the row, its notes and the next of the import) took 1150 bytes of both.
        // model_check (its row and tool) took 260 bytes of the first and of the total.
        constexpr size_t kToolsListBudget = 24280;
        constexpr size_t kInstructionsBudget = 1250;
        constexpr size_t kTotalBudget = 25490;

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
