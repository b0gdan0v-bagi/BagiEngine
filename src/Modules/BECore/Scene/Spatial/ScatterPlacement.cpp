#include "ScatterPlacement.h"

#include <BECore/Format/Format.h>
#include <BECore/Math/SinCos.h>
#include <BECore/Random/SplitMix64.h>
#include <BECore/Utils/EnumUtils.h>
#include <EASTL/sort.h>
#include <Generated/ScatterPlacement.gen.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace BECore {

    /// The independent numbers one candidate or place asks for. A new one goes at the end: the position is part of the hash, so the fields
    /// already authored stay where they are
    CORE_ENUM(ScatterStream, uint8_t, JitterX, JitterZ, Keep, Scale, Turn, Model, Order, Phase)

    namespace {

        constexpr float kRadiansPerDegree = std::numbers::pi_v<float> / 180.0f;
        constexpr float kDegreesPerTurn = 360.0f;
        constexpr int kUnitBits = 24;  // a float holds them exactly
        constexpr float kUnitScale = 1.0f / (1u << kUnitBits);
        constexpr float kMapChannelMax = 255.0f;
        constexpr size_t kMapChannels = 4;
        /// How far from the node a group cell may lie, in cells: the indices stay in an int32_t
        constexpr double kMaxCellIndex = 1.0e9;

        [[nodiscard]] uint64_t Mix(uint64_t x) {
            return SplitMix64Finalize(x + kSplitMix64Step);
        }

        [[nodiscard]] uint64_t Hash(uint32_t seed, uint64_t serial, ScatterStream stream) {
            const uint64_t streamKey = (static_cast<uint64_t>(stream) + 1u) * kSplitMix64Step;
            return Mix(Mix(Mix(seed) ^ serial) ^ streamKey);
        }

        /// In [0, 1)
        [[nodiscard]] float Unit(uint32_t seed, uint64_t serial, ScatterStream stream) {
            return static_cast<float>(Hash(seed, serial, stream) >> (64 - kUnitBits)) * kUnitScale;
        }

        struct Placed {
            uint32_t model = 0;
            int32_t cellX = 0;
            int32_t cellZ = 0;
            uint32_t index = 0;  // of the candidate or place
            uint64_t order = 0;
            ScatterInstance instance;
        };

        [[nodiscard]] bool IsFinite(const Vec3& value) {
            return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
        }

        /// Why the values every source reads make no field; empty when they do
        [[nodiscard]] Optional<String> FindBadValue(const ScatterParams& params) {
            if (params.weights.empty()) {
                return String("there is no model");
            }
            if (!std::all_of(params.weights.begin(), params.weights.end(), [](float weight) { return std::isfinite(weight); })) {
                return String("a weight of a model is not a finite number");
            }
            if (!std::isfinite(params.minScale) || !std::isfinite(params.maxScale) || !std::isfinite(params.maxTurn)) {
                return String("minScale, maxScale and maxTurn are finite numbers");
            }
            if (!(std::isfinite(params.groupSize) && params.groupSize > 0.0f)) {
                return Format("the group size {} is not above 0", params.groupSize);
            }
            return std::nullopt;
        }

        /// The model the weights give to @p index; none when no weight is above 0
        [[nodiscard]] Optional<uint32_t> ChooseModel(Span<const float> weights, uint32_t seed, uint64_t index) {
            double total = 0.0;
            for (const float weight : weights) {
                total += std::max(weight, 0.0f);
            }
            const double drawn = static_cast<double>(Unit(seed, index, ScatterStream::Model)) * total;
            double below = 0.0;
            Optional<uint32_t> chosen;
            for (uint32_t model = 0; model < weights.size(); ++model) {
                if (weights[model] > 0.0f) {
                    chosen = model;
                    below += weights[model];
                    if (drawn < below) {
                        break;
                    }
                }
            }
            return chosen;
        }

        /// Gathers the instances of one field: the variation, the model and the cell of each
        class Gathering {
        public:
            explicit Gathering(const ScatterParams& params) : _params(params) {}

            /// Adds the instance of @p index; why not, when it cannot be had
            [[nodiscard]] Optional<String> Add(uint32_t index, const Vec3& position, float turn, float scale, int32_t model) {
                const uint32_t seed = _params.seed;
                Placed placed;
                placed.index = index;
                if (model >= 0) {
                    if (static_cast<size_t>(model) >= _params.weights.size()) {
                        return Format("place {} names model {}, and there are {}", index, model, _params.weights.size());
                    }
                    placed.model = static_cast<uint32_t>(model);
                } else if (const Optional<uint32_t> chosen = ChooseModel(_params.weights, seed, index)) {
                    placed.model = *chosen;
                } else {
                    return String("no model has a weight above 0");
                }

                const float factor = _params.minScale + (_params.maxScale - _params.minScale) * Unit(seed, index, ScatterStream::Scale);
                const float varied = _params.maxTurn * (2.0f * Unit(seed, index, ScatterStream::Turn) - 1.0f);
                // fmod is exact, so a turn of many times around is the same turn on every platform
                const float degrees = std::fmod(turn, kDegreesPerTurn) + std::fmod(varied, kDegreesPerTurn);
                const SinCos turned = MakeSinCos(degrees * kRadiansPerDegree);
                placed.instance = {position, turned.sine, turned.cosine, scale * factor};
                if (!IsFinite(position) || !std::isfinite(turn) || !std::isfinite(placed.instance.scale)) {
                    return Format("instance {} has a value that is not a finite number", index);
                }

                const double cellX = std::floor(static_cast<double>(position.x) / _params.groupSize);
                const double cellZ = std::floor(static_cast<double>(position.z) / _params.groupSize);
                if (std::abs(cellX) > kMaxCellIndex || std::abs(cellZ) > kMaxCellIndex) {
                    return Format("instance {} is too far from the node for a group size of {}", index, _params.groupSize);
                }
                placed.cellX = static_cast<int32_t>(cellX);
                placed.cellZ = static_cast<int32_t>(cellZ);
                placed.order = Hash(seed, index, ScatterStream::Order);
                _placed.push_back(placed);
                return std::nullopt;
            }

            void Reserve(size_t count) {
                _placed.reserve(count);
            }

            [[nodiscard]] ScatterField Finish() {
                eastl::sort(_placed.begin(), _placed.end(), [](const Placed& a, const Placed& b) {
                    if (a.model != b.model) {
                        return a.model < b.model;
                    }
                    if (a.cellZ != b.cellZ) {
                        return a.cellZ < b.cellZ;
                    }
                    if (a.cellX != b.cellX) {
                        return a.cellX < b.cellX;
                    }
                    return a.order != b.order ? a.order < b.order : a.index < b.index;
                });

                ScatterField field;
                field.instances.reserve(_placed.size());
                const Placed* head = nullptr;  // the first of the group being filled
                for (const Placed& placed : _placed) {
                    if (head == nullptr || head->model != placed.model || head->cellX != placed.cellX || head->cellZ != placed.cellZ) {
                        head = &placed;
                        const uint64_t cell = Mix(Mix(static_cast<uint32_t>(placed.cellX)) ^ static_cast<uint32_t>(placed.cellZ)) ^ placed.model;
                        field.groups.push_back({placed.model, static_cast<uint32_t>(field.instances.size()), 0, Unit(_params.seed, cell, ScatterStream::Phase)});
                    }
                    field.instances.push_back(placed.instance);
                    ++field.groups.back().count;
                }
                return field;
            }

        private:
            const ScatterParams& _params;
            Vector<Placed> _placed;
        };

        [[nodiscard]] std::expected<ScatterField, String> PlaceList(const ScatterParams& params) {
            if (params.places.size() > kMaxScatterInstances) {
                return std::unexpected(Format("{} places are more than the {} a field takes", params.places.size(), kMaxScatterInstances));
            }
            Gathering gathering(params);
            gathering.Reserve(params.places.size());
            for (uint32_t i = 0; i < params.places.size(); ++i) {
                const ScatterPlace& place = params.places[i];
                if (Optional<String> reason = gathering.Add(i, place.position, place.turn, place.scale, place.model)) {
                    return std::unexpected(std::move(*reason));
                }
            }
            return gathering.Finish();
        }

        [[nodiscard]] std::expected<ScatterField, String> PlaceArea(const ScatterParams& params, const ScatterDensityMap* map) {
            const Vec2 area = params.area;
            if (!(std::isfinite(area.x) && std::isfinite(area.y) && area.x > 0.0f && area.y > 0.0f)) {
                return std::unexpected(Format("the area {} x {} has no size, and there is no list of places", area.x, area.y));
            }
            if (!(std::isfinite(params.spacing) && params.spacing > 0.0f)) {
                return std::unexpected(Format("the spacing {} is not above 0", params.spacing));
            }
            // In double: a quotient of two finite floats is finite there, and the product is compared before anything is cast
            const double columns = std::ceil(static_cast<double>(area.x) / params.spacing);
            const double rows = std::ceil(static_cast<double>(area.y) / params.spacing);
            if (columns * rows > static_cast<double>(kMaxScatterInstances)) {
                return std::unexpected(Format("an area of {} x {} at a spacing of {} is more than the {} instances a field takes", area.x, area.y, params.spacing, kMaxScatterInstances));
            }
            if (map != nullptr && (map->width == 0 || map->height == 0 || map->rgba.size() < size_t{map->width} * map->height * kMapChannels)) {
                return std::unexpected(String("the density map has no pixels"));
            }

            const auto width = static_cast<uint32_t>(columns);
            const auto depth = static_cast<uint32_t>(rows);
            Gathering gathering(params);
            gathering.Reserve(size_t{width} * depth);
            for (uint32_t row = 0; row < depth; ++row) {
                for (uint32_t column = 0; column < width; ++column) {
                    const uint32_t index = row * width + column;
                    // The place of the candidate in the area, 0 to 1 along each side
                    const float u = (static_cast<float>(column) + Unit(params.seed, index, ScatterStream::JitterX)) / static_cast<float>(width);
                    const float v = (static_cast<float>(row) + Unit(params.seed, index, ScatterStream::JitterZ)) / static_cast<float>(depth);
                    if (map != nullptr) {
                        const uint32_t x = std::min(static_cast<uint32_t>(u * static_cast<float>(map->width)), map->width - 1);
                        const uint32_t y = std::min(static_cast<uint32_t>(v * static_cast<float>(map->height)), map->height - 1);
                        const float red = static_cast<float>(map->rgba[(size_t{y} * map->width + x) * kMapChannels]) / kMapChannelMax;
                        if (!(Unit(params.seed, index, ScatterStream::Keep) < red)) {
                            continue;
                        }
                    }
                    const Vec3 position{(u - 0.5f) * area.x, 0.0f, (v - 0.5f) * area.y};
                    if (Optional<String> reason = gathering.Add(index, position, 0.0f, 1.0f, -1)) {
                        return std::unexpected(std::move(*reason));
                    }
                }
            }
            return gathering.Finish();
        }

    }  // namespace

    Mat4 ScatterInstance::ToMatrix() const {
        const float c = cosine * scale;
        const float s = sine * scale;
        Mat4 matrix = Mat4::Identity();
        matrix(0, 0) = c;
        matrix(0, 2) = s;
        matrix(1, 1) = scale;
        matrix(2, 0) = -s;
        matrix(2, 2) = c;
        matrix(0, 3) = position.x;
        matrix(1, 3) = position.y;
        matrix(2, 3) = position.z;
        return matrix;
    }

    std::expected<ScatterField, String> PlaceScatter(const ScatterParams& params, const ScatterDensityMap* map) {
        if (Optional<String> reason = FindBadValue(params)) {
            return std::unexpected(std::move(*reason));
        }
        return params.places.empty() ? PlaceArea(params, map) : PlaceList(params);
    }

}  // namespace BECore
