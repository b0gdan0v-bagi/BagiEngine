#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The most candidates of an area, and the most places of a list, one field takes
    inline constexpr size_t kMaxScatterInstances = size_t{1} << 18;

    /// One of the models a field places
    struct ScatterModel {
        BE_CLASS(ScatterModel)

        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Model)) PoolString model;  ///< a `.glb` file
        BE_REFLECT_FIELD float weight = 1.0f;                            ///< the share of the instances that take this model; 0 or less: none chosen by weight

        [[nodiscard]] bool operator==(const ScatterModel&) const = default;
    };

    /// One instance written by hand, in the space of the node
    struct ScatterPlace {
        BE_CLASS(ScatterPlace)

        BE_REFLECT_FIELD Vec3 position;
        BE_REFLECT_FIELD float turn = 0.0f;   ///< degrees about +Y
        BE_REFLECT_FIELD float scale = 1.0f;  ///< of all three axes
        BE_REFLECT_FIELD int32_t model = -1;  ///< the index of the model of the field; negative: chosen by the weights

        [[nodiscard]] bool operator==(const ScatterPlace&) const = default;
    };

    /// A picture whose red channel says how likely a candidate of an area stays: column 0 at -X, row 0 at -Z
    struct ScatterDensityMap {
        Span<const uint8_t> rgba;  ///< width x height x 4
        uint32_t width = 0;
        uint32_t height = 0;
    };

    /// What a field is placed from (`Scene/Spatial/CLAUDE.md`, "Scattered models")
    struct ScatterParams {
        Span<const float> weights;          ///< one per model
        Span<const ScatterPlace> places{};  ///< not empty: the instances, and the area is not read
        Vec2 area;                          ///< sides along X and Z, centred on the node
        float spacing = 1.0f;               ///< of the cells that give one candidate each
        uint32_t seed = 1;
        float minScale = 1.0f;
        float maxScale = 1.0f;
        float maxTurn = 0.0f;  ///< degrees to either side
        float groupSize = 10.0f;
    };

    struct ScatterInstance {
        Vec3 position;
        float sine = 0.0f;  ///< of the turn about +Y
        float cosine = 1.0f;
        float scale = 1.0f;
        float phase = 0.0f;  ///< 0 to below 1: its own turn of the sway in the wind (InstanceBatches::Bend())

        /// The instance in the space of the node
        [[nodiscard]] Mat4 ToMatrix() const;
    };

    /// A run of instances of one model in one square cell of side groupSize of local XZ
    struct ScatterGroup {
        uint32_t model = 0;
        uint32_t first = 0;  ///< in ScatterField::instances
        uint32_t count = 0;
        float phase = 0.0f;  ///< InstanceGroup::phase
    };

    struct ScatterField {
        Vector<ScatterInstance> instances;  ///< by model, then group, then an order whose every prefix of a group is an even thinning
        Vector<ScatterGroup> groups;        ///< by model, then cell
    };

    /**
     * @brief The instances of @p params, or why there are none: a value that is not finite, a size not above 0, a model that is not there, or
     * more than kMaxScatterInstances candidates or places.
     *
     * The same input gives the same bits on every platform: each number is a function of (seed, candidate or place index), so a density map that
     * changes does not move the candidates that stay.
     *
     * @param map thins the candidates of an area; null keeps them all. Not read for a list of places
     */
    [[nodiscard]] std::expected<ScatterField, String> PlaceScatter(const ScatterParams& params, const ScatterDensityMap* map = nullptr);

}  // namespace BECore
