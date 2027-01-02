#pragma once

#include <BECore/Application/CommandLine.h>
#include <BECore/Renderer/Render3D/AmbientOcclusion.h>
#include <BECore/Renderer/Render3D/PostSettings.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore::Stress {

    /// `RmlUi` exists only in a build with the RmlUi host (STRESS_WITH_RMLUI, set by tools/stress/CMakeLists.txt); an `#if` cannot sit inside the macro's arguments
#ifdef STRESS_WITH_RMLUI
    CORE_ENUM(StressScene, uint8_t, Sprites, Entities, Ui, Cube, Physics, Cubes, Crowd, Physics3D, Vegetation, Terrain, Ride, RmlUi)
#else
    CORE_ENUM(StressScene, uint8_t, Sprites, Entities, Ui, Cube, Physics, Cubes, Crowd, Physics3D, Vegetation, Terrain, Ride)
#endif
    /// Which time the ramp holds to its budget: `work` is the frame without the Present stage, `cpu` the whole CPU frame, `frame` the interval from the
    /// frame before, which is what a vsynced display shows (CLAUDE.md, "Fixed mode")
    CORE_ENUM(StressMeasure, uint8_t, Work, Cpu, Frame)
    CORE_ENUM(StressLanguage, uint8_t, En, Ru)
    /// What the balls of the scene `physics` do: settled, they rest and fall asleep; shaken, the box moves and none sleeps
    CORE_ENUM(StressPhysicsMode, uint8_t, Settled, Shaken)
    /// The shape of the objects of the scene `physics3d`; `Mixed` is every kind but the sphere's alone, in turn (BallField3D::ShapeOf)
    CORE_ENUM(StressPhysicsShape, uint8_t, Sphere, Box, Capsule, Hull, Mixed)
    /// What the box of the scene `physics3d` has for a floor: a box shape, or the mesh of a model on the same kinematic body
    CORE_ENUM(StressPhysicsFloor, uint8_t, Box, Mesh)
    /// What the tiles of the scene `terrain` are drawn with: a plain tint, the four layers of the stock `Terrain` family, or those with `detile` and `variation`
    CORE_ENUM(StressTerrainLayers, uint8_t, Off, Plain, Detiled)

    /// The largest object count the app builds (`--stress-count`, `set_count`)
    inline constexpr uint32_t kMaxCount = 4000000;
    inline constexpr uint32_t kDefaultCount = 2000;
    /// The longest run the flags may ask for (`--stress-frames`, `--stress-warmup`)
    inline constexpr uint32_t kMaxFrames = 1000000;
    inline constexpr uint32_t kDefaultFrames = 3000;
    inline constexpr uint32_t kDefaultWarmup = 120;
    inline constexpr uint32_t kMinAtlases = 1;
    inline constexpr uint32_t kMaxAtlases = 8;
    inline constexpr uint32_t kDefaultAtlases = 4;
    /// The frame time a step of the ramp must keep unless the flag says otherwise: a frame that fits 60 fps (1000 / 60, rounded down)
    inline constexpr double kDefaultRampBudgetMs = 16.6;
    /// The default of the measure `frame`: above the interval of a 60 Hz display, below that of a missed refresh
    inline constexpr double kDefaultFrameBudgetMs = 20.0;
    inline constexpr double kMinRampBudgetMs = 1.0;
    inline constexpr double kMaxRampBudgetMs = 1000.0;
    /// The largest side `--stress-sprite-size` takes: the height of the view, so a sprite of any allowed side fits the field
    inline constexpr uint32_t kMaxSpriteSize = 1080;
    /// The largest world `--stress-world` takes, in views per side
    inline constexpr uint32_t kMaxWorld = 8;
    /// The most decals `--stress-decals` takes
    inline constexpr uint32_t kMaxDecals = 65536;
    /// The most threads `--stress-physics-threads` takes: Box2D's limit of workers
    inline constexpr uint32_t kMaxPhysicsThreads = 32;

    /// The names of the flags of the command line (the whole spelling, so a message and a test quote it as typed)
    namespace StressFlags {
        inline constexpr StringView kScene = "--stress-scene";
        inline constexpr StringView kCount = "--stress-count";
        inline constexpr StringView kFrames = "--stress-frames";
        inline constexpr StringView kWarmup = "--stress-warmup";
        inline constexpr StringView kRamp = "--stress-ramp";
        inline constexpr StringView kMeasure = "--stress-measure";
        inline constexpr StringView kBudgetMs = "--stress-budget-ms";
        inline constexpr StringView kInterleave = "--stress-interleave";
        inline constexpr StringView kNoBatching = "--stress-no-batching";
        inline constexpr StringView kNoShadow = "--stress-no-shadow";
        inline constexpr StringView kNoCulling = "--stress-no-culling";
        inline constexpr StringView kLod = "--stress-lod";
        inline constexpr StringView kPost = "--stress-post";
        inline constexpr StringView kAmbientOcclusion = "--stress-ao";
        inline constexpr StringView kAtlases = "--stress-atlases";
        inline constexpr StringView kLanguage = "--stress-language";
        inline constexpr StringView kSpriteSize = "--stress-sprite-size";
        inline constexpr StringView kWorld = "--stress-world";
        inline constexpr StringView kChurn = "--stress-churn";
        inline constexpr StringView kMix = "--stress-mix";
        inline constexpr StringView kPhysicsMode = "--stress-physics-mode";
        inline constexpr StringView kPhysicsThreads = "--stress-physics-threads";
        inline constexpr StringView kPhysicsShape = "--stress-physics-shape";
        inline constexpr StringView kPhysicsFloor = "--stress-physics-floor";
        inline constexpr StringView kDecals = "--stress-decals";
        inline constexpr StringView kTerrainLayers = "--stress-terrain-layers";
    }  // namespace StressFlags

    /// What loads the `sprites`, `cubes`, `physics`, `physics3d` and `terrain` scenes beyond their plain field; the loads combine, the defaults are the plain field, and the line of a run carries each
    struct StressLoad {
        uint32_t spriteSize = 0;  // the side of every sprite (1..kMaxSpriteSize); 0: each has its own, from the spread of SpriteField
        uint32_t world = 1;       // the field is this many views wide and tall (1..kMaxWorld); above 1 `sprites` moves an emulated camera over it, `cubes` widens field and floor
        uint32_t churn = 0;       // so many of the oldest objects are replaced every update, in `physics` every fixed step (up to kMaxCount; all when it exceeds the count)
        bool mix = false;         // the objects of the field are sprites, texts, shapes and particle emitters (SpriteField's MixKindOf) on several layers
        StressPhysicsMode physicsMode = StressPhysicsMode::Shaken;
        uint32_t physicsThreads = 0;                                   // the threads the physics world asks for (1..kMaxPhysicsThreads); 0: the engine's own setting
        StressPhysicsShape physicsShape = StressPhysicsShape::Sphere;  // `physics3d` only
        StressPhysicsFloor physicsFloor = StressPhysicsFloor::Box;     // `physics3d` only
        uint32_t decals = 0;                                           // `cubes` only: decals in a grid on the floor (up to kMaxDecals), wider than the view when many
        StressTerrainLayers terrainLayers = StressTerrainLayers::Off;  // `terrain` only
    };

    /// The steps of the 3D post chain a run asks for (`--stress-post`), each with fixed settings (StressPost.h). A step other than the tonemap runs only
    /// with a tonemap, so the parser turns `tonemap` on with any of them
    struct StressPost {
        bool tonemap = false;
        bool bloom = false;
        bool fxaa = false;
        bool lut = false;
        bool vignette = false;
        bool dof = false;  // depth of field
        bool taa = false;  // temporal anti-aliasing
        bool motionBlur = false;
        bool screenReflections = false;     // `ssr`: the screen-space reflections; the scene `cubes` makes its floor smooth for them
        PostView view = PostView::Picture;  // `depth`, `normals` or `motion`: it replaces the picture and its steps, so `all` asks for neither

        bool operator==(const StressPost&) const = default;
    };

    /// What a run is asked to do; the defaults are what a plain `BagiStress` shows
    struct StressSettings {
        StressScene scene = StressScene::Sprites;
        uint32_t count = kDefaultCount;  // 1..kMaxCount
        uint32_t frames = kDefaultFrames;
        bool framesGiven = false;  // `--stress-frames` was on the command line: a fixed run (the default `frames` alone starts none)
        uint32_t warmup = kDefaultWarmup;
        bool ramp = false;
        StressMeasure measure = StressMeasure::Work;
        double budgetMs = kDefaultRampBudgetMs;  // the frame time the ramp holds its measure to
        bool interleave = false;                 // a new atlas and blend mode on every sprite instead of runs (the worst case for a batcher)
        bool noBatching = false;                 // the renderer's 2D batcher is turned off at the first update: the comparison of a GPU backend with and without it
        bool noShadow = false;                   // the scenes in 3D (IsLoadIn3D) draw no shadow map
        bool noCulling = false;                  // the scenes in 3D (IsLoadIn3D) also draw what the camera and the light's box cannot see
        bool lod = false;                        // the scene `crowd` shows its figure with levels of detail
        StressPost post;                         // the scenes in 3D (IsLoadIn3D) draw through these steps of the post chain
        // The scenes in 3D (IsLoadIn3D) take an ambient occlusion of this quality; empty: none
        Optional<AmbientOcclusionQuality> ambientOcclusion;
        uint32_t atlases = kDefaultAtlases;
        StressLanguage language = StressLanguage::En;
        StressLoad load;

        /// A run that measures and quits (the fixed mode or the ramp) instead of just showing the scene
        bool IsMeasuring() const {
            return ramp || framesGiven;
        }
    };

    /**
     * @brief The settings the `--stress-*` flags of @p commandLine ask for.
     *
     * | Flag | Value |
     * |------|-------|
     * | --stress-scene= | sprites, entities, ui, cube, physics, cubes, crowd, physics3d, vegetation, terrain, ride, rmlui only with STRESS_WITH_RMLUI (any case) |
     * | --stress-count= | 1..kMaxCount |
     * | --stress-frames= | 1..kMaxFrames |
     * | --stress-warmup= | 0..kMaxFrames |
     * | --stress-ramp | bare flag (the ramp starts at kRampStart: StressGame ignores --stress-count then; it wins over --stress-frames) |
     * | --stress-measure= | work, cpu, frame |
     * | --stress-budget-ms= | a decimal from kMinRampBudgetMs to kMaxRampBudgetMs; without it kDefaultRampBudgetMs, kDefaultFrameBudgetMs for `frame` |
     * | --stress-interleave | bare flag |
     * | --stress-no-batching | bare flag |
     * | --stress-no-shadow | bare flag |
     * | --stress-no-culling | bare flag |
     * | --stress-lod | bare flag |
     * | --stress-post= | a comma list of tonemap, bloom, fxaa, lut, vignette, dof, taa, motionblur, ssr, or all, and one of depth, normals, motion, in any order (any case); each implies tonemap |
     * | --stress-ao= | low, medium, high (any case) |
     * | --stress-atlases= | kMinAtlases..kMaxAtlases |
     * | --stress-language= | en, ru |
     * | --stress-sprite-size= | 1..kMaxSpriteSize |
     * | --stress-world= | 1..kMaxWorld |
     * | --stress-churn= | 1..kMaxCount |
     * | --stress-mix | bare flag |
     * | --stress-physics-mode= | settled, shaken |
     * | --stress-physics-threads= | 1..kMaxPhysicsThreads |
     * | --stress-physics-shape= | sphere, box, capsule, hull, mixed (the scene `physics3d`) |
     * | --stress-physics-floor= | box, mesh (the scene `physics3d`) |
     * | --stress-decals= | 1..kMaxDecals (the scene `cubes`) |
     * | --stress-terrain-layers= | off, plain, detiled (the scene `terrain`) |
     *
     * A flag that is wrong (a bad or empty value, a value on a bare flag, no value on a valued one) is an error that names the flag;
     * the caller decides what to do with it, nothing is defaulted silently. Flags of other parts of the program are ignored.
     */
    std::expected<StressSettings, String> ParseStressSettings(const CommandLine& commandLine);

    /// The spelling of a value on the command line and in the control API: lowercase (`sprites`, `work`, `en`)
    StringView ToFlagValue(StressScene scene);
    StringView ToFlagValue(StressMeasure measure);
    StringView ToFlagValue(StressLanguage language);
    StringView ToFlagValue(StressPhysicsMode mode);
    StringView ToFlagValue(StressPhysicsShape shape);
    StringView ToFlagValue(StressPhysicsFloor floor);
    StringView ToFlagValue(StressTerrainLayers layers);
    /// The steps in the order `tonemap,bloom,fxaa,lut,vignette,dof,taa,motionblur,ssr` and then the view, joined by commas, as the flag takes them; `none` for no step
    String ToFlagValue(const StressPost& post);
    /// `none` without a quality
    StringView ToFlagValue(Optional<AmbientOcclusionQuality> quality);

    /// A scene whose objects are bodies of a physics world: a run of it measures only once the pile has reached the state to measure (StressContext::IsReadyToMeasure)
    [[nodiscard]] bool IsPhysicsScene(StressScene scene);

    /// A scene that a run measures only once it says so (StressContext::SetReadyToMeasure): a physics scene, and `ride`, whose world has to be loaded
    [[nodiscard]] bool HasReadyState(StressScene scene);

    /// A scene whose load is 3D alone, with a shadow map: without 3D there is nothing to measure
    [[nodiscard]] bool IsLoadIn3D(StressScene scene);

    /// The value as the flag and the control API spell it (any case); nullopt for anything else
    Optional<StressScene> ParseScene(StringView text);
    Optional<StressLanguage> ParseLanguage(StringView text);

    /// Every value `ParseScene` / `ParseLanguage` takes, as `a, b, c`, for an error message
    String SceneChoices();
    String LanguageChoices();

}  // namespace BECore::Stress
