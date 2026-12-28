#pragma once

// The registration of every control method, for the tests that walk them.

#include <Apps/AppControl.h>
#include <Apps/StateDumpControl.h>
#include <BECore/Audio/AudioControl.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControl.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Input/InputSequenceControl.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Profiler/ProfilerControl.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/RenderQualityControl.h>
#include <BECore/Scenario/EngineScenarioHost.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlFind.h>
#include <BECore/Scene/SceneControlGroup.h>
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
#include <BECore/UI/UIControl.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/EditorStateControl.h>
#include <CoreSDL/SDLScreenshot.h>
#include <LuauHost/ScriptControl.h>
#include <Physics/PhysicsDebugControl.h>
#include <Physics/PhysicsSimulationControl.h>
#include <Physics/PhysicsWalkControl.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/AssetInspector/AssetFilesControl.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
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
#include <Widgets/Todo/TodoContextControl.h>
#include <Widgets/Todo/TodoContextSource.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>

namespace BECore::Tests {

    struct RegisteredMethod {
        String name;
        Vector<ControlParamInfo> params;  ///< none for a method nobody described
    };

    /// Every method this binary can register without a window: a service of its own with each registration, and the engine's service, which catches
    /// a registration that CoreManager gained. Handlers are never called, so what they would reach is not made
    inline Vector<RegisteredMethod> RegisteredMethods() {
        SceneEditHistory history;
        ContentDocuments documents;
        EditorDocuments panels;
        ViewportCaptureSlot viewport;
        AudioManager audio;
        AgentChanges changes;
        ProjectHistorySession projectHistory;
        TodoContextSource todoContext;
        ArtGenSession artGen;
        ExportDevice device;
        ControlService service;
        ExportDeviceControl deviceControl;
        const auto scene = []() -> Scene* { return nullptr; };
        const auto editor = [] { return true; };
        const auto no = [] { return false; };
        RegisterControlBuiltins(service);
        RegisterAppControl(service);
        RegisterStateDumpControl(service);
        RegisterSceneControl(service, scene, {}, &history);
        RegisterSceneFindControl(service, scene);
        RegisterSceneNodeControl(service, scene, &history);
        RegisterSceneSnapshotControl(service, scene);
        RegisterSceneStructureControl(service, scene, no, history);
        RegisterSceneComponentsControl(service, scene, history);
        RegisterSceneListsControl(service, scene, history, no);
        RegisterScenePutControl(service, scene, no, history);
        RegisterSceneImportControl(service, scene, no, history, CoreManager::GetFileSystem());
        RegisterSceneSaveControl(service, scene, []() -> ConfigManager* { return nullptr; });
        RegisterScenePickControl(service, scene, no);
        RegisterSceneClickControl(service, scene);
        RegisterSceneGroupControl(service, scene, history);
        RegisterSceneUndoControl(service, scene, history, {&documents, &panels, editor});
        RegisterFrameCostControl(service, scene, CoreManager::GetRenderQuality(), CoreManager::GetFrameStats());
        RegisterRenderQualityControl(service, CoreManager::GetRenderQuality());
        RegisterAudioControl(service, audio);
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
        RegisterTodoContextControl(service, todoContext);
        RegisterJobsControl(service);
        RegisterPhysicsDebugControl(service);
        RegisterPhysicsSimulationControl(service);
        RegisterPhysicsWalkControl(service);
        const auto assets = New<AssetInspectorWidget>();
        RegisterAssetFilesControl(service, *assets);
        RegisterAssetInspectorControl(service, *assets);
        RegisterTerrainFilesControl(service, *assets);
        artGen.RegisterControl(service);
        EngineScenarioHost scenarioHost([] { return RunMode::Editor; });
        const ScenarioControl scenarios(service, scenarioHost, CoreManager::GetFileSystem());

        Vector<RegisteredMethod> methods;
        const auto add = [&methods](const ControlService& from) {
            for (const ControlMethodListing& method : from.GetMethods()) {
                // A test of the shard may have left a method of its own on the engine's service
                const bool known = eastl::any_of(methods.begin(), methods.end(), [&method](const RegisteredMethod& kept) { return kept.name == method.name; });
                if (!StringView(method.name).starts_with("test_") && !known) {
                    methods.push_back({method.name, method.info != nullptr ? method.info->params : Vector<ControlParamInfo>()});
                }
            }
        };
        add(service);
        add(CoreManager::GetControlService());

        UnregisterTerrainFilesControl(service);
        UnregisterAssetInspectorControl(service);
        UnregisterAssetFilesControl(service);
        UnregisterAgentChangesControl(service);
        UnregisterProjectHistoryControl(service);
        UnregisterTodoContextControl(service);
        UnregisterPanelRootControl(service);
        UnregisterEditorCommandControl(service);
        UnregisterViewportControl(service);
        UnregisterEditorSelectionControl(service);
        return methods;
    }

}  // namespace BECore::Tests
