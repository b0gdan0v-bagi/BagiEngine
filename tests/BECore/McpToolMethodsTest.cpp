// Every tool of the MCP table is a method the editor registers. A file of its own: some of them come from editor widgets.

#include <Apps/StateDumpControl.h>
#include <BECore/Audio/AudioControl.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControl.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/ProjectNotesControl.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Input/InputSequenceControl.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Profiler/ProfilerControl.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/RenderQualityControl.h>
#include <BECore/Scenario/EngineScenarioHost.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlFind.h>
#include <BECore/Scene/SceneControlImport.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <BECore/Scene/ScenePickControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Scene/Spatial/FrameCostControl.h>
#include <BECore/Scene/Spatial/SceneClickControl.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIControl.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/EditorStateControl.h>
#include <Common/EngineEnvironment.h>
#include <CoreSDL/SDLScreenshot.h>
#include <LuauHost/ScriptControl.h>
#include <Physics/PhysicsWalkControl.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/AssetInspector/AssetFilesControl.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/AssetInspector/TerrainFilesControl.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/Export/Device/ExportDevice.h>
#include <Widgets/Export/Device/ExportDeviceControl.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/AgentChangesControl.h>
#include <Widgets/Feedback/ProjectHistoryControl.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <Widgets/PanelAssets/PanelRootControl.h>
#include <Widgets/SceneEditor/EditorSelectionControl.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(McpToolMethodsTest, EveryToolOfTheTableIsAMethodOfTheEditorOrTheGuide) {
        EngineEnvironment::EnsureCoreServices();
        const auto table = McpTable::LoadEngine(CoreManager::GetFileSystem());
        ASSERT_TRUE(table.has_value()) << table.error().c_str();

        // The handlers are only registered, never called, so what they would reach is not made
        SceneEditHistory history;
        ContentDocuments documents;
        EditorDocuments panels;
        ViewportCaptureSlot viewport;
        AudioManager audio;
        AgentChanges changes;
        ProjectHistorySession projectHistory;
        ArtGenSession artGen;
        ExportDevice device;
        ControlService service;
        ExportDeviceControl deviceControl;
        const auto scene = []() -> Scene* { return nullptr; };
        const auto editor = [] { return true; };
        RegisterControlBuiltins(service);
        RegisterSceneControl(service, scene, {}, &history);
        RegisterSceneFindControl(service, scene);
        RegisterSceneNodeControl(service, scene, &history);
        RegisterSceneSnapshotControl(service, scene);
        RegisterSceneStructureControl(service, scene, [] { return false; }, history);
        RegisterSceneComponentsControl(service, scene, history);
        RegisterSceneListsControl(service, scene, history, [] { return false; });
        RegisterScenePutControl(service, scene, [] { return false; }, history);
        RegisterSceneImportControl(service, scene, [] { return false; }, history, CoreManager::GetFileSystem());
        RegisterSceneSaveControl(service, scene, []() -> ConfigManager* { return nullptr; });
        RegisterScenePickControl(service, scene, [] { return false; });
        RegisterSceneClickControl(service, scene);
        RegisterFrameCostControl(service, scene, CoreManager::GetRenderQuality(), CoreManager::GetFrameStats());
        RegisterRenderQualityControl(service, CoreManager::GetRenderQuality());
        RegisterAudioControl(service, audio);
        RegisterSceneUndoControl(service, scene, history, {&documents, &panels, editor});
        RegisterDocumentControl(service, documents, panels, editor);
        RegisterContentValidateControl(service, {scene, []() -> ConfigManager* { return nullptr; }, []() -> const TextureLibrary* { return nullptr; }, &documents, &panels, editor});
        RegisterEditorStateControl(service, panels);
        RegisterEditorSelectionControl(service);
        RegisterViewportControl(service, viewport);
        RegisterScriptControl(service);
        RegisterProfilerControl(service);
        RegisterPlayControl(service, CoreManager::GetPlaySession(), CoreManager::GetTime(), [] { return RunMode::Editor; });
        RegisterUIControl(service);
        RegisterInputControl(service);
        RegisterInputMapControl(service, CoreManager::GetInputMap());
        RegisterInputSequenceControl(service, CoreManager::GetInputMap());
        RegisterScreenshotControl(service);
        deviceControl.Register(service, device);
        RegisterEditorCommandControl(service, [] { return GetEditorCommands(); }, [] { return Vector<String>(); });
        RegisterPanelRootControl(service);
        RegisterAgentChangesControl(service, changes);
        RegisterProjectHistoryControl(service, projectHistory);
        RegisterProjectNotesControl(service, CoreManager::GetFileSystem());
        RegisterJobsControl(service);
        RegisterStateDumpControl(service);
        RegisterPhysicsWalkControl(service);
        const auto assets = New<AssetInspectorWidget>();
        RegisterAssetFilesControl(service, *assets);
        RegisterTerrainFilesControl(service, *assets);
        artGen.RegisterControl(service);
        EngineScenarioHost scenarioHost([] { return RunMode::Editor; });
        const ScenarioControl scenarios(service, scenarioHost, CoreManager::GetFileSystem());

        const auto methods = service.GetMethods();
        for (const McpTool& tool : (*table)->GetTools()) {
            const bool registered = std::any_of(methods.begin(), methods.end(), [&tool](const ControlMethodListing& method) { return method.name == tool.name; });
            EXPECT_EQ(registered, tool.run != McpToolRun::Guide && tool.run != McpToolRun::Howto) << tool.name.c_str();
        }
        UnregisterTerrainFilesControl(service);
        UnregisterAssetFilesControl(service);
        UnregisterAgentChangesControl(service);
        UnregisterProjectHistoryControl(service);
        UnregisterPanelRootControl(service);
        UnregisterEditorCommandControl(service);
        UnregisterViewportControl(service);
        UnregisterEditorSelectionControl(service);
    }

}  // namespace BECore::Tests
