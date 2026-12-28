#pragma once

#include <BECore/Format/Format.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cmath>
#include <cstdint>

namespace BECore {

    class IDeserializer;
    class ISerializer;

    // What AnimatorComponent and SkeletonComponent do alike with their base clip and the layers over it. A layer index is the player's:
    // 0 is the base, `layers[i]` is i + 1.

    /// The layer called @p name; an empty name is the base
    template <typename TLayer>
    [[nodiscard]] Optional<uint32_t> FindAnimationLayer(const Vector<TLayer>& layers, PoolString name) {
        if (name.Empty()) {
            return 0u;
        }
        for (uint32_t i = 0; i < layers.size(); ++i) {
            if (layers[i].name == name) {
                return i + 1;
            }
        }
        return std::nullopt;
    }

    /// The fields that say what one layer plays
    struct LayerClip {
        PoolString& clip;
        bool& loop;
        float& speed;
    };

    /// The fields of layer @p index: for the base the ones given here, above it those of its entry in @p layers
    template <typename TLayer>
    [[nodiscard]] LayerClip ClipOfLayer(uint32_t index, PoolString& baseClip, bool& baseLoop, float& baseSpeed, Vector<TLayer>& layers) {
        if (index == 0) {
            return {baseClip, baseLoop, baseSpeed};
        }
        TLayer& layer = layers[index - 1];
        return {layer.clip, layer.loop, layer.speed};
    }

    /// @p weight kept inside the range of the field, so a save of the scene loads again without a finding
    [[nodiscard]] inline float ClampLayerWeight(float weight) {
        return weight > 0.0f ? eastl::min(weight, 1.0f) : 0.0f;
    }

    [[nodiscard]] inline bool IsFiniteAndNotNegative(float value) {
        return std::isfinite(value) && value >= 0.0f;
    }

    /**
     * @brief What `content_validate` says of the numbers and the layers of an animated component.
     * @param parts the list of a layer that masks it
     * @param part what one entry of that list is called
     */
    template <typename TLayer>
    void ReportAnimationProblems(ComponentProblems& problems, float speed, float fade, const Vector<TLayer>& layers, Vector<PoolString> TLayer::* parts, StringView part) {
        if (!IsFiniteAndNotNegative(speed)) {
            problems.Add(ContentSeverity::Error, "speed", "the speed must be a number from 0 up");
        }
        if (!IsFiniteAndNotNegative(fade)) {
            problems.Add(ContentSeverity::Error, "fade", "the fade must be a number from 0 up");
        }
        for (size_t i = 0; i < layers.size(); ++i) {
            const TLayer& layer = layers[i];
            if (layer.name.Empty()) {
                problems.Add(ContentSeverity::Error, "layers", "a layer without a name cannot be played by code or named by an event");
            } else {
                for (size_t earlier = 0; earlier < i; ++earlier) {
                    if (layers[earlier].name == layer.name) {
                        problems.Add(ContentSeverity::Error, "layers", "the layer '{}' is named twice: only the first can be played"_format(layer.name.ToStringView()));
                        break;
                    }
                }
            }
            if (!IsFiniteAndNotNegative(layer.weight)) {
                problems.Add(ContentSeverity::Error, "layers", "the weight of the layer '{}' must be a number from 0 up"_format(layer.name.ToStringView()));
            }
            if (!IsFiniteAndNotNegative(layer.speed)) {
                problems.Add(ContentSeverity::Error, "layers", "the speed of the layer '{}' must be a number from 0 up"_format(layer.name.ToStringView()));
            }
            for (const PoolString name : layer.*parts) {
                if (name.Empty()) {
                    problems.Add(ContentSeverity::Error, "layers", "a {} without a name in the layer '{}' masks nothing"_format(part, layer.name.ToStringView()));
                }
            }
        }
    }

    /// The names a component has said it does not know, so that each is said once
    template <typename TKind>
    class UnknownNames {
    public:
        /// True the first time the pair is added since Clear()
        [[nodiscard]] bool Add(TKind kind, PoolString name) {
            for (const Unknown& known : _names) {
                if (known.kind == kind && known.name == name) {
                    return false;
                }
            }
            _names.push_back({.kind = kind, .name = name});
            return true;
        }

        void Clear() {
            _names.clear();
        }

    private:
        struct Unknown {
            TKind kind;
            PoolString name;
        };

        Vector<Unknown> _names;
    };

    /// The clip time of each layer in the run state of a state dump, kept from a load until a player takes it
    class KeptLayerTimes {
    public:
        /// Writes the time @p timeOf gives for each of the @p playerLayers layers of a player; with 0, no player yet, the times still kept
        void Save(ISerializer& serializer, uint32_t playerLayers, FunctionRef<float(uint32_t)> timeOf) const;

        /// Keeps what Save() wrote. The text is untrusted: false, or an error of the reader, unless each time is a finite number from 0 up
        [[nodiscard]] bool Read(IDeserializer& deserializer);

        /// Gives @p seek, once, the time of each layer of a player of @p playerLayers that has one above 0; false when none was kept
        bool Seek(uint32_t playerLayers, FunctionRef<void(uint32_t, float)> seek);

        /// What layer @p layer plays is newer than its kept time
        void Forget(uint32_t layer);

    private:
        Vector<float> _times;
    };

}  // namespace BECore
