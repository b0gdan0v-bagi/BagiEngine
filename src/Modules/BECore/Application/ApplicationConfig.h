#pragma once

#include <BECore/Application/FramePacingSettings.h>
#include <BECore/Application/RunMode.h>
#include <BECore/Control/ControlSettings.h>
#include <BECore/FileSystem/FileWatchSetting.h>
#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/AssetSettings.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class ConfigManager;

    /// The names of the four attributes of ApplicationConfig that are control settings (the field names without the `_`);
    /// ResolveControlSettings tells their errors from those of `mode` and `type` by these.
    namespace ApplicationConfigFields {
        inline constexpr StringView kControl = "control";
        inline constexpr StringView kControlPort = "controlPort";
        inline constexpr StringView kManualClock = "manualClock";
        inline constexpr StringView kHeadless = "headless";
    }  // namespace ApplicationConfigFields

    /// The value of `taskFrameBudgetMs` that leaves the default frame budget of TaskManager as it is
    inline constexpr double kNoTaskFrameBudget = -1.0;

    /// The colour a frame is opened with when the config has no `clearColor`
    inline constexpr Color kDefaultClearColor{20, 20, 100, 255};

    /**
     * @brief The root attributes of config/ApplicationConfig.xml, read through the reflection.
     *
     * `type`, `renderer` and `path` say which ApplicationFabric starts, which renderer it creates and where its window config is;
     * `fallbackRenderer` is the renderer a fabric creates when `renderer` cannot start on this machine or is not in the build (empty: the
     * start fails);
     * `mode` asks for the run mode (RunMode.h); `control`, `controlPort`, `manualClock` and `headless` are the settings of the control
     * API (ControlSettings.h, the command line is applied over them); `taskFrameBudgetMs` is the time per frame, in milliseconds, that a
     * single-thread build gives to the background tasks (TaskManager::SetFrameBudget; a negative or missing value keeps the default of
     * TaskManager); `physicsThreads` is how many threads a physics world steps with, 0 for those of the task pool and the stepping one (read as a
     * world is built); `fileWatch` is whether the FileWatcher runs (FileWatchSetting.h); `clearColor` (a child element `<clearColor r g b a/>`, not an
     * attribute) is the colour the application opens every frame with (IRenderer::BeginFrame); `framePacing` (a child element too,
     * FramePacingSettings.h) says whether frames run on demand; `assets` (a child element, AssetSettings.h) is how resources load in the
     * background. Every field has the default of a missing attribute.
     */
    struct ApplicationConfig {
        BE_CLASS(ApplicationConfig)

        BE_REFLECT_FIELD String _type;
        BE_REFLECT_FIELD String _renderer;
        BE_REFLECT_FIELD String _fallbackRenderer;
        BE_REFLECT_FIELD String _path;
        BE_REFLECT_FIELD RunMode _mode = RunMode::Editor;
        BE_REFLECT_FIELD bool _control = false;
        BE_REFLECT_FIELD uint16_t _controlPort = kDefaultControlPort;
        BE_REFLECT_FIELD bool _manualClock = false;
        BE_REFLECT_FIELD bool _headless = false;
        BE_REFLECT_FIELD double _taskFrameBudgetMs = kNoTaskFrameBudget;
        BE_REFLECT_FIELD uint32_t _physicsThreads = 0;
        BE_REFLECT_FIELD FileWatchSetting _fileWatch = FileWatchSetting::Auto;
        BE_REFLECT_FIELD Color _clearColor = kDefaultClearColor;
        BE_REFLECT_FIELD FramePacingSettings _framePacing;
        BE_REFLECT_FIELD AssetSettings _assets;
    };

    /// An ApplicationConfig and what went wrong while reading it. A field with an error keeps its default. `warnings` are the
    /// findings of a deserializer in the mode Warn (an unknown key); they never stop a start-up.
    struct ApplicationConfigLoad {
        ApplicationConfig config;
        Vector<DeserializeError> errors;
        Vector<DeserializeError> warnings;
        bool found = false;  // false when there is no config named ApplicationConfig; config then holds the defaults
    };

    /**
     * @brief Reads the ApplicationConfig from @p deserializer (positioned at the root of the config).
     *
     * Switches the deserializer to strict values (IDeserializer::SetStrictValues): a boolean that is not true / false / 1 / 0 and a
     * port that is not a number from 0 to 65535 are errors, not zero. Ends the read with FinishLoad() and keeps the errors and the
     * warnings of the deserializer (its diagnostics mode is the caller's: CreateDeserializer sets it). Writes no log; the caller
     * decides what to do with them. `found` of the result is true.
     */
    ApplicationConfigLoad LoadApplicationConfig(IDeserializer& deserializer);

    /**
     * @brief The config named @p configName of @p configs. A missing config gives the defaults and `found == false`. Writes no log.
     *
     * A project may come from somebody else, so while one is open, `control`, `controlPort`, `manualClock` and `headless` are those of
     * the program's file (OpenProgramConfig; the defaults without one), even when the project's file does not load. The project's errors
     * in these four are dropped and `warnings` names each one its file set to something else. Every other field is the winning file's.
     */
    ApplicationConfigLoad LoadApplicationConfig(const ConfigManager& configs, PoolString configName);

    /// LoadApplicationConfig of the ConfigManager of the CoreManager. (The name is a parameter so that a test can ask for a config that
    /// does not exist.)
    ApplicationConfigLoad LoadApplicationConfig(PoolString configName);

    ApplicationConfigLoad LoadApplicationConfig();

    /// Whether the open project, which may come from somebody else, has a file of the config @p name, one that does not load too
    [[nodiscard]] bool IsProjectConfig(const ConfigManager& configs, PoolString name);

    /// The config @p name as the program ships it, for a setting a project must not choose: `<name>.xml`, else `<name>.bin`, of the highest
    /// `config` layer outside the open project. Null when no such layer has it or it does not load (a warning)
    [[nodiscard]] UniquePtr<IDeserializer> OpenProgramConfig(const ConfigManager& configs, PoolString name);

}  // namespace BECore
