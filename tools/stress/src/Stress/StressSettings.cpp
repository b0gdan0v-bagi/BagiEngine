#include "StressSettings.h"

#include <BECore/UI/UIValueText.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore::Stress {

    namespace {

#ifdef STRESS_WITH_RMLUI
        constexpr StringView kSceneNames[] = {"sprites", "entities", "ui", "cube", "physics", "cubes", "crowd", "physics3d", "vegetation", "terrain", "ride", "rmlui"};
#else
        constexpr StringView kSceneNames[] = {"sprites", "entities", "ui", "cube", "physics", "cubes", "crowd", "physics3d", "vegetation", "terrain", "ride"};
#endif
        constexpr StringView kLanguageNames[] = {"en", "ru"};
        constexpr StringView kMeasureNames[] = {"work", "cpu", "frame"};
        constexpr StringView kPhysicsModeNames[] = {"settled", "shaken"};
        constexpr StringView kPhysicsShapeNames[] = {"sphere", "box", "capsule", "hull", "mixed"};
        constexpr StringView kPhysicsFloorNames[] = {"box", "mesh"};
        constexpr StringView kTerrainLayersNames[] = {"off", "plain", "detiled"};
        // The steps of StressPost in the order of its members, the views of PostView after `Picture`, then `all`
        constexpr StringView kPostNames[] = {"tonemap", "bloom", "fxaa", "lut", "vignette", "dof", "taa", "motionblur", "ssr", "depth", "normals", "motion", "all"};
        constexpr size_t kPostSteps = 9;
        constexpr size_t kPostAll = std::size(kPostNames) - 1;
        constexpr char kPostSeparator = ',';
        constexpr StringView kNoPostText = "none";
        constexpr StringView kAmbientOcclusionNames[] = {"low", "medium", "high"};
        constexpr StringView kNoAmbientOcclusionText = "none";

        // The tables are indexed by the enum value (ToFlagValue, Parse*): a value added to an enum without a name would read past the end
        static_assert(std::size(kSceneNames) == EnumUtils<StressScene>::Count());
        static_assert(std::size(kLanguageNames) == EnumUtils<StressLanguage>::Count());
        static_assert(std::size(kMeasureNames) == EnumUtils<StressMeasure>::Count());
        static_assert(std::size(kPhysicsModeNames) == EnumUtils<StressPhysicsMode>::Count());
        static_assert(std::size(kPhysicsShapeNames) == EnumUtils<StressPhysicsShape>::Count());
        static_assert(std::size(kPhysicsFloorNames) == EnumUtils<StressPhysicsFloor>::Count());
        static_assert(std::size(kTerrainLayersNames) == EnumUtils<StressTerrainLayers>::Count());
        static_assert(std::size(kPostNames) == kPostSteps + EnumUtils<PostView>::Count(), "`Picture` has no name, `all` has one");
        static_assert(std::size(kAmbientOcclusionNames) == EnumUtils<AmbientOcclusionQuality>::Count());

        /// The names as the text of an error: `a, b, c`
        String JoinNames(Span<const StringView> names) {
            String joined;
            for (size_t i = 0; i < names.size(); ++i) {
                if (i != 0) {
                    joined.append(", ");
                }
                joined.append(names[i].data(), names[i].size());
            }
            return joined;
        }

        /// The index of @p text in @p names (any case), or nullopt
        template <size_t N>
        Optional<size_t> IndexOf(const StringView (&names)[N], StringView text) {
            for (size_t i = 0; i < N; ++i) {
                if (AsciiText::EqualsIgnoreCase(names[i], text)) {
                    return i;
                }
            }
            return std::nullopt;
        }

        /// The whole of @p text as a number; nullopt for an empty text, a sign, a trailing character or a number that does not fit
        Optional<uint32_t> ParseNumber(StringView text) {
            uint32_t value = 0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (error != std::errc{} || end != text.data() + text.size()) {
                return std::nullopt;
            }
            return value;
        }

        String FlagError(StringView flag, StringView what) {
            return Format("{}: {}", flag, what);
        }

        /// Reads the number of a valued flag into @p target when the flag is there; an error when it is wrong
        Optional<String> ReadNumber(const CommandLine& line, StringView flag, uint32_t minimum, uint32_t maximum, uint32_t& target) {
            const auto value = line.FindValue(flag);
            if (!value) {
                return line.HasFlag(flag) ? Optional(FlagError(flag, "needs a value")) : std::nullopt;
            }
            const auto number = ParseNumber(*value);
            if (!number || *number < minimum || *number > maximum) {
                return FlagError(flag, Format("'{}' is not a whole number from {} to {}", *value, minimum, maximum));
            }
            target = *number;
            return std::nullopt;
        }

        /// ReadNumber for a decimal number
        Optional<String> ReadDecimal(const CommandLine& line, StringView flag, double minimum, double maximum, double& target) {
            const auto value = line.FindValue(flag);
            if (!value) {
                return line.HasFlag(flag) ? Optional(FlagError(flag, "needs a value")) : std::nullopt;
            }
            const auto number = UIText::ParseFiniteFloat(*value);
            if (!number || *number < minimum || *number > maximum) {
                return FlagError(flag, Format("'{}' is not a number from {} to {}", *value, minimum, maximum));
            }
            target = *number;
            return std::nullopt;
        }

        /// The error of a bare flag that was given a value (`--stress-ramp=1`), or nullopt
        Optional<String> CheckBareFlag(const CommandLine& line, StringView flag) {
            return line.FindValue(flag) ? Optional(FlagError(flag, "is a flag without a value")) : std::nullopt;
        }

        /// Reads the comma list of `--stress-post` into @p target when the flag is there; an error when it is wrong
        Optional<String> ReadPost(const CommandLine& line, StringView flag, StressPost& target) {
            const auto value = line.FindValue(flag);
            if (!value) {
                return line.HasFlag(flag) ? Optional(FlagError(flag, "needs a value")) : std::nullopt;
            }
            StressPost post;
            bool* const steps[] = {&post.tonemap, &post.bloom, &post.fxaa, &post.lut, &post.vignette, &post.dof, &post.taa, &post.motionBlur, &post.screenReflections};
            static_assert(std::size(steps) == kPostSteps, "a name of kPostNames for each step");
            for (size_t begin = 0; begin <= value->size();) {
                const size_t end = std::min(value->find(kPostSeparator, begin), value->size());
                const StringView name = value->substr(begin, end - begin);
                const auto index = IndexOf(kPostNames, name);
                if (!index) {
                    return FlagError(flag, Format("'{}' is not one of: {}", name, JoinNames(kPostNames)));
                }
                for (size_t step = 0; step < std::size(steps); ++step) {
                    *steps[step] = *steps[step] || *index == step || *index == kPostAll;
                }
                if (*index >= kPostSteps && *index != kPostAll) {
                    const auto view = static_cast<PostView>(*index - kPostSteps + 1);
                    if (post.view != PostView::Picture && post.view != view) {
                        return FlagError(flag, "'depth', 'normals' and 'motion' each replace the picture: ask for one of them");
                    }
                    post.view = view;
                }
                begin = end + 1;
            }
            post.tonemap = true;
            target = post;
            return std::nullopt;
        }

        /// Reads the choice of a valued flag into @p target when the flag is there; an error when it is wrong
        template <typename E, size_t N>
        Optional<String> ReadChoice(const CommandLine& line, StringView flag, const StringView (&names)[N], E& target) {
            const auto value = line.FindValue(flag);
            if (!value) {
                return line.HasFlag(flag) ? Optional(FlagError(flag, "needs a value")) : std::nullopt;
            }
            const auto index = IndexOf(names, *value);
            if (!index) {
                return FlagError(flag, Format("'{}' is not one of: {}", *value, JoinNames(names)));
            }
            target = static_cast<E>(*index);
            return std::nullopt;
        }

        /// ReadChoice for a flag whose absence is a choice of its own: @p target stays empty without it
        template <typename E, size_t N>
        Optional<String> ReadOptionalChoice(const CommandLine& line, StringView flag, const StringView (&names)[N], Optional<E>& target) {
            if (!line.HasFlag(flag) && !line.FindValue(flag)) {
                return std::nullopt;
            }
            E choice{};
            Optional<String> error = ReadChoice(line, flag, names, choice);
            if (!error) {
                target = choice;
            }
            return error;
        }

    }  // namespace

    std::expected<StressSettings, String> ParseStressSettings(const CommandLine& commandLine) {
        StressSettings settings;

        const Optional<String> errors[] = {
            ReadChoice(commandLine, StressFlags::kScene, kSceneNames, settings.scene),
            ReadNumber(commandLine, StressFlags::kCount, 1, kMaxCount, settings.count),
            ReadNumber(commandLine, StressFlags::kFrames, 1, kMaxFrames, settings.frames),
            ReadNumber(commandLine, StressFlags::kWarmup, 0, kMaxFrames, settings.warmup),
            CheckBareFlag(commandLine, StressFlags::kRamp),
            ReadChoice(commandLine, StressFlags::kMeasure, kMeasureNames, settings.measure),
            ReadDecimal(commandLine, StressFlags::kBudgetMs, kMinRampBudgetMs, kMaxRampBudgetMs, settings.budgetMs),
            CheckBareFlag(commandLine, StressFlags::kInterleave),
            CheckBareFlag(commandLine, StressFlags::kNoBatching),
            CheckBareFlag(commandLine, StressFlags::kNoShadow),
            CheckBareFlag(commandLine, StressFlags::kNoCulling),
            CheckBareFlag(commandLine, StressFlags::kLod),
            ReadPost(commandLine, StressFlags::kPost, settings.post),
            ReadOptionalChoice(commandLine, StressFlags::kAmbientOcclusion, kAmbientOcclusionNames, settings.ambientOcclusion),
            ReadNumber(commandLine, StressFlags::kAtlases, kMinAtlases, kMaxAtlases, settings.atlases),
            ReadChoice(commandLine, StressFlags::kLanguage, kLanguageNames, settings.language),
            ReadNumber(commandLine, StressFlags::kSpriteSize, 1, kMaxSpriteSize, settings.load.spriteSize),
            ReadNumber(commandLine, StressFlags::kWorld, 1, kMaxWorld, settings.load.world),
            ReadNumber(commandLine, StressFlags::kChurn, 1, kMaxCount, settings.load.churn),
            CheckBareFlag(commandLine, StressFlags::kMix),
            ReadChoice(commandLine, StressFlags::kPhysicsMode, kPhysicsModeNames, settings.load.physicsMode),
            ReadNumber(commandLine, StressFlags::kPhysicsThreads, 1, kMaxPhysicsThreads, settings.load.physicsThreads),
            ReadChoice(commandLine, StressFlags::kPhysicsShape, kPhysicsShapeNames, settings.load.physicsShape),
            ReadChoice(commandLine, StressFlags::kPhysicsFloor, kPhysicsFloorNames, settings.load.physicsFloor),
            ReadNumber(commandLine, StressFlags::kDecals, 1, kMaxDecals, settings.load.decals),
            ReadChoice(commandLine, StressFlags::kTerrainLayers, kTerrainLayersNames, settings.load.terrainLayers),
        };
        for (const auto& error : errors) {
            if (error) {
                return std::unexpected(*error);
            }
        }

        settings.framesGiven = commandLine.FindValue(StressFlags::kFrames).has_value();
        settings.ramp = commandLine.HasFlag(StressFlags::kRamp);
        settings.interleave = commandLine.HasFlag(StressFlags::kInterleave);
        settings.noBatching = commandLine.HasFlag(StressFlags::kNoBatching);
        settings.noShadow = commandLine.HasFlag(StressFlags::kNoShadow);
        settings.noCulling = commandLine.HasFlag(StressFlags::kNoCulling);
        settings.lod = commandLine.HasFlag(StressFlags::kLod);
        settings.load.mix = commandLine.HasFlag(StressFlags::kMix);
        if (settings.measure == StressMeasure::Frame && !commandLine.FindValue(StressFlags::kBudgetMs)) {
            settings.budgetMs = kDefaultFrameBudgetMs;
        }
        return settings;
    }

    StringView ToFlagValue(StressScene scene) {
        return kSceneNames[static_cast<size_t>(scene)];
    }

    StringView ToFlagValue(StressMeasure measure) {
        return kMeasureNames[static_cast<size_t>(measure)];
    }

    StringView ToFlagValue(StressLanguage language) {
        return kLanguageNames[static_cast<size_t>(language)];
    }

    String ToFlagValue(const StressPost& post) {
        const bool steps[] = {post.tonemap,
                              post.bloom,
                              post.fxaa,
                              post.lut,
                              post.vignette,
                              post.dof,
                              post.taa,
                              post.motionBlur,
                              post.screenReflections,
                              post.view == PostView::Depth,
                              post.view == PostView::Normals,
                              post.view == PostView::Motion};
        static_assert(std::size(steps) == kPostAll, "a name of kPostNames for each step and view");
        String text;
        for (size_t step = 0; step < std::size(steps); ++step) {
            if (!steps[step]) {
                continue;
            }
            if (!text.empty()) {
                text.push_back(kPostSeparator);
            }
            text.append(kPostNames[step].data(), kPostNames[step].size());
        }
        return text.empty() ? String(kNoPostText.data(), kNoPostText.size()) : text;
    }

    StringView ToFlagValue(Optional<AmbientOcclusionQuality> quality) {
        return quality ? kAmbientOcclusionNames[static_cast<size_t>(*quality)] : kNoAmbientOcclusionText;
    }

    bool IsLoadIn3D(StressScene scene) {
        return scene == StressScene::Cubes || scene == StressScene::Crowd || scene == StressScene::Vegetation || scene == StressScene::Terrain || scene == StressScene::Ride;
    }

    StringView ToFlagValue(StressPhysicsMode mode) {
        return kPhysicsModeNames[static_cast<size_t>(mode)];
    }

    StringView ToFlagValue(StressPhysicsShape shape) {
        return kPhysicsShapeNames[static_cast<size_t>(shape)];
    }

    StringView ToFlagValue(StressPhysicsFloor floor) {
        return kPhysicsFloorNames[static_cast<size_t>(floor)];
    }

    StringView ToFlagValue(StressTerrainLayers layers) {
        return kTerrainLayersNames[static_cast<size_t>(layers)];
    }

    bool IsPhysicsScene(StressScene scene) {
        return scene == StressScene::Physics || scene == StressScene::Physics3D;
    }

    bool HasReadyState(StressScene scene) {
        return IsPhysicsScene(scene) || scene == StressScene::Ride;
    }

    Optional<StressScene> ParseScene(StringView text) {
        const auto index = IndexOf(kSceneNames, text);
        return index ? Optional(static_cast<StressScene>(*index)) : std::nullopt;
    }

    Optional<StressLanguage> ParseLanguage(StringView text) {
        const auto index = IndexOf(kLanguageNames, text);
        return index ? Optional(static_cast<StressLanguage>(*index)) : std::nullopt;
    }

    String SceneChoices() {
        return JoinNames(kSceneNames);
    }

    String LanguageChoices() {
        return JoinNames(kLanguageNames);
    }

}  // namespace BECore::Stress
