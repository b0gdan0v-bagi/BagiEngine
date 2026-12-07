#include "GltfAnimations.h"

#include <BECore/Model/GltfImport.h>
#include <BECore/Model/GltfJson.h>

namespace BECore {

    namespace {

        /// In-tangent, value, out-tangent
        constexpr uint32_t kCubicValuesPerKey = 3;

        std::expected<ModelInterpolation, String> ReadInterpolation(JsonView sampler) {
            const Optional<JsonView> member = sampler.Find("interpolation");
            if (!member || member->TextEquals("LINEAR")) {
                return ModelInterpolation::Linear;
            }
            if (member->TextEquals("STEP")) {
                return ModelInterpolation::Step;
            }
            if (member->TextEquals("CUBICSPLINE")) {
                return ModelInterpolation::CubicSpline;
            }
            return std::unexpected(String("'interpolation' is not LINEAR, STEP or CUBICSPLINE"));
        }

        class AnimationImporter {
        public:
            AnimationImporter(const GltfBuffers& buffers, Span<const uint32_t> nodeOfFile, ModelData& model) : _buffers(buffers), _nodeOfFile(nodeOfFile), _model(model) {}

            std::expected<void, String> ImportClip(JsonView animation, size_t index) {
                const auto name = GltfJson::ReadName(animation);
                if (!name) {
                    return std::unexpected(name.error());
                }
                const auto samplers = GltfJson::ReadObjects(animation, "samplers");
                const auto channels = GltfJson::ReadObjects(animation, "channels");
                for (const auto* list : {&samplers, &channels}) {
                    if (!*list) {
                        return std::unexpected(list->error());
                    }
                }
                ModelClip clip;
                clip.name = name->Empty() ? PoolString::Intern(StringView("clip{}"_format(index))) : *name;
                for (const JsonView channel : *channels) {
                    if (const auto imported = ImportChannel(channel, *samplers, clip); !imported) {
                        return imported;
                    }
                }
                _model.clips.push_back(std::move(clip));
                return {};
            }

        private:
            std::expected<void, String> ImportChannel(JsonView source, const Vector<JsonView>& samplers, ModelClip& clip) {
                const auto target = GltfJson::FindObject(source, "target");
                if (!target) {
                    return std::unexpected(target.error());
                }
                if (!*target) {
                    return std::unexpected(String("a channel without a target"));
                }
                const auto node = GltfJson::FindIndex(**target, "node", _nodeOfFile.size());
                if (!node) {
                    return std::unexpected(node.error());
                }
                if (!*node) {
                    _model.AddWarning("an animation channel without a node is skipped");
                    return {};
                }

                ModelChannel channel;
                channel.node = _nodeOfFile[**node];
                const Optional<JsonView> path = (*target)->Find("path");
                if (path && path->TextEquals("weights")) {
                    _model.AddWarning("animations of morph target weights are skipped");
                    return {};
                }
                if (path && path->TextEquals("translation")) {
                    channel.path = ModelChannelPath::Translation;
                } else if (path && path->TextEquals("rotation")) {
                    channel.path = ModelChannelPath::Rotation;
                } else if (path && path->TextEquals("scale")) {
                    channel.path = ModelChannelPath::Scale;
                } else {
                    return std::unexpected(String("a channel's 'path' is not translation, rotation, scale or weights"));
                }
                if (_model.nodes[channel.node].matrix) {
                    return std::unexpected(Format("node {} is animated and has a matrix", **node));
                }

                const auto sampler = GltfJson::FindIndex(source, "sampler", samplers.size());
                if (!sampler) {
                    return std::unexpected(sampler.error());
                }
                if (!*sampler) {
                    return std::unexpected(String("a channel without a sampler"));
                }
                if (const auto read = ReadKeys(samplers[**sampler], channel); !read) {
                    return read;
                }
                clip.duration = std::max(clip.duration, channel.times.back());
                clip.channels.push_back(std::move(channel));
                return {};
            }

            std::expected<GltfAccessor, String> OpenMember(JsonView sampler, StringView key) const {
                const auto index = GltfJson::FindUint(sampler, key);
                if (!index) {
                    return std::unexpected(index.error());
                }
                if (!*index) {
                    return std::unexpected(Format("a sampler without an '{}'", key));
                }
                return _buffers.Open(**index);
            }

            std::expected<void, String> ReadKeys(JsonView sampler, ModelChannel& channel) {
                const auto interpolation = ReadInterpolation(sampler);
                if (!interpolation) {
                    return std::unexpected(interpolation.error());
                }
                channel.interpolation = *interpolation;
                const auto input = OpenMember(sampler, "input");
                if (!input) {
                    return std::unexpected(input.error());
                }
                if (input->elementType != GltfElementType::Scalar || input->componentType != GltfComponentType::Float32) {
                    return std::unexpected(String("key times are single floats"));
                }
                if (input->count > kMaxModelKeys - _keys) {
                    return std::unexpected(Format("the animations have more than {} keys", kMaxModelKeys));
                }
                _keys += input->count;

                const auto output = OpenMember(sampler, "output");
                if (!output) {
                    return std::unexpected(output.error());
                }
                const bool rotation = channel.path == ModelChannelPath::Rotation;
                if (output->elementType != (rotation ? GltfElementType::Vec4 : GltfElementType::Vec3)) {
                    return std::unexpected(Format("the values of a {} are {}", channel.path, output->elementType));
                }
                const bool fraction = rotation && output->normalized && output->componentType != GltfComponentType::Uint32;
                if (output->componentType != GltfComponentType::Float32 && !fraction) {
                    return std::unexpected(String("key values are floats, of a rotation also normalized integers"));
                }
                const bool cubic = channel.interpolation == ModelInterpolation::CubicSpline;
                const uint32_t perKey = cubic ? kCubicValuesPerKey : 1;
                if (output->count != uint64_t{input->count} * perKey) {
                    return std::unexpected(Format("{} values for {} keys of {}", output->count, input->count, channel.interpolation));
                }

                if (auto read = input->ReadFloats(channel.times); !read) {
                    return read;
                }
                for (size_t i = 0; i < channel.times.size(); ++i) {
                    if (i == 0 ? channel.times[i] < 0.0f : channel.times[i] <= channel.times[i - 1]) {
                        return std::unexpected(String("key times do not increase from 0"));
                    }
                }

                if (auto read = output->ReadFloats(_floats); !read) {
                    return read;
                }
                const uint32_t components = output->ComponentCount();
                channel.values.resize(output->count);
                for (size_t i = 0; i < channel.values.size(); ++i) {
                    const float* value = _floats.data() + i * components;
                    channel.values[i] = {value[0], value[1], value[2], rotation ? value[3] : 0.0f};
                }
                if (rotation) {
                    // The value of a cubic key is the middle one of its three
                    for (size_t i = cubic ? 1 : 0; i < channel.values.size(); i += perKey) {
                        const Quat unit = UnitRotation(channel.values[i]);
                        channel.values[i] = {unit.x, unit.y, unit.z, unit.w};
                    }
                }
                return {};
            }

            const GltfBuffers& _buffers;
            Span<const uint32_t> _nodeOfFile;
            ModelData& _model;
            Vector<float> _floats;
            uint32_t _keys = 0;
        };

    }  // namespace

    std::expected<void, String> ImportGltfAnimations(JsonView document, const GltfBuffers& buffers, Span<const uint32_t> nodeOfFile, ModelData& model) {
        const auto animations = GltfJson::ReadObjects(document, "animations");
        if (!animations) {
            return std::unexpected(animations.error());
        }
        AnimationImporter importer(buffers, nodeOfFile, model);
        model.clips.reserve(animations->size());
        for (size_t i = 0; i < animations->size(); ++i) {
            if (const auto imported = importer.ImportClip((*animations)[i], i); !imported) {
                return std::unexpected(Format("animation {}: {}", i, imported.error()));
            }
        }
        return {};
    }

}  // namespace BECore
