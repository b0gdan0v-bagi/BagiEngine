#include "GltfImport.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Model/GltfAccessor.h>
#include <BECore/Model/GltfAnimations.h>
#include <BECore/Model/GltfCollision.h>
#include <BECore/Model/GltfJson.h>
#include <BECore/Model/GltfLods.h>
#include <BECore/Model/GltfMeshes.h>
#include <BECore/Model/GltfSkeleton.h>

namespace BECore {

    namespace {

        // The numbers glTF names the wrap modes of a sampler with, those of OpenGL
        constexpr uint32_t kGltfClampToEdge = 33071;
        constexpr uint32_t kGltfMirroredRepeat = 33648;
        constexpr uint32_t kGltfRepeat = 10497;

        Optional<ModelImageFormat> FormatOf(Span<const uint8_t> bytes) {
            constexpr uint8_t kPng[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
            constexpr uint8_t kJpeg[] = {0xFF, 0xD8, 0xFF};
            if (bytes.size() >= sizeof(kPng) && std::memcmp(bytes.data(), kPng, sizeof(kPng)) == 0) {
                return ModelImageFormat::Png;
            }
            if (bytes.size() >= sizeof(kJpeg) && std::memcmp(bytes.data(), kJpeg, sizeof(kJpeg)) == 0) {
                return ModelImageFormat::Jpeg;
            }
            return std::nullopt;
        }

        /// The materials, and the images they reach through the textures of the file
        class MaterialImporter {
        public:
            MaterialImporter(const GltfBuffers& buffers, ModelData& model, size_t binarySize) : _buffers(buffers), _model(model), _imageBytesLeft(binarySize) {}

            std::expected<void, String> Import(JsonView document) {
                auto textures = GltfJson::ReadObjects(document, "textures");
                auto images = GltfJson::ReadObjects(document, "images");
                auto samplers = GltfJson::ReadObjects(document, "samplers");
                auto materials = GltfJson::ReadObjects(document, "materials");
                for (const auto* list : {&textures, &images, &samplers, &materials}) {
                    if (!*list) {
                        return std::unexpected(list->error());
                    }
                }
                _textures = std::move(*textures);
                _images = std::move(*images);
                _samplers = std::move(*samplers);

                _model.materials.reserve(materials->size());
                for (size_t i = 0; i < materials->size(); ++i) {
                    if (const auto imported = ImportMaterial((*materials)[i]); !imported) {
                        return std::unexpected(Format("material {}: {}", i, imported.error()));
                    }
                }
                return {};
            }

        private:
            std::expected<void, String> ImportMaterial(JsonView source) {
                ModelMaterial material;
                const auto pbr = GltfJson::FindObject(source, "pbrMetallicRoughness");
                if (!pbr) {
                    return std::unexpected(pbr.error());
                }
                if (*pbr) {
                    if (auto read = ReadBaseColorFactor(**pbr, material.baseColorFactor); !read) {
                        return read;
                    }
                    if (auto read = ReadUnitFactor(**pbr, "metallicFactor", material.metallicFactor); !read) {
                        return read;
                    }
                    if (auto read = ReadUnitFactor(**pbr, "roughnessFactor", material.roughnessFactor); !read) {
                        return read;
                    }
                    if (auto read = ReadImage(**pbr, "baseColorTexture", material.baseColorImage, material.wraps.baseColor); !read) {
                        return read;
                    }
                    if (auto read = ReadImage(**pbr, "metallicRoughnessTexture", material.metallicRoughnessImage, material.wraps.metallicRoughness); !read) {
                        return read;
                    }
                }
                if (auto read = ReadScaledImage(source, "normalTexture", "scale", material.normalImage, material.wraps.normal, material.normalScale); !read) {
                    return read;
                }
                if (auto read = ReadScaledImage(source, "occlusionTexture", "strength", material.occlusionImage, material.wraps.occlusion, material.occlusionStrength); !read) {
                    return read;
                }
                material.occlusionStrength = std::clamp(material.occlusionStrength, 0.0f, 1.0f);
                if (auto read = ReadImage(source, "emissiveTexture", material.emissiveImage, material.wraps.emissive); !read) {
                    return read;
                }

                if (const Optional<JsonView> mode = source.Find("alphaMode")) {
                    if (mode->TextEquals("MASK")) {
                        material.alphaMode = ModelAlphaMode::Mask;
                    } else if (mode->TextEquals("BLEND")) {
                        material.alphaMode = ModelAlphaMode::Blend;
                    } else if (!mode->TextEquals("OPAQUE")) {
                        return std::unexpected(String("alphaMode is not OPAQUE, MASK or BLEND"));
                    }
                }
                const auto cutoff = GltfJson::ReadFloat(source, "alphaCutoff", material.alphaCutoff);
                if (!cutoff) {
                    return std::unexpected(cutoff.error());
                }
                material.alphaCutoff = *cutoff;
                const auto doubleSided = GltfJson::ReadBool(source, "doubleSided", false);
                if (!doubleSided) {
                    return std::unexpected(doubleSided.error());
                }
                material.doubleSided = *doubleSided;
                if (auto read = ReadEmissiveFactor(source, material.emissiveFactor); !read) {
                    return read;
                }
                if (auto read = ReadEmissiveStrength(source, material.emissiveFactor); !read) {
                    return read;
                }

                _model.materials.push_back(material);
                return {};
            }

            static std::expected<void, String> ReadBaseColorFactor(JsonView pbr, Vec4& factor) {
                Array<float, 4> values{factor.x, factor.y, factor.z, factor.w};
                if (const auto read = GltfJson::FindFloats(pbr, "baseColorFactor", values); !read) {
                    return std::unexpected(read.error());
                }
                for (float& value : values) {
                    value = std::clamp(value, 0.0f, 1.0f);
                }
                factor = {values[0], values[1], values[2], values[3]};
                return {};
            }

            /// A factor of one number, kept in the 0 to 1 that glTF allows; @p factor stays when the member is absent
            static std::expected<void, String> ReadUnitFactor(JsonView object, StringView key, float& factor) {
                const auto read = GltfJson::ReadFloat(object, key, factor);
                if (!read) {
                    return std::unexpected(read.error());
                }
                factor = std::clamp(*read, 0.0f, 1.0f);
                return {};
            }

            static std::expected<void, String> ReadEmissiveFactor(JsonView material, Vec3& factor) {
                Array<float, 3> values{factor.x, factor.y, factor.z};
                if (const auto read = GltfJson::FindFloats(material, "emissiveFactor", values); !read) {
                    return std::unexpected(read.error());
                }
                for (float& value : values) {
                    value = std::clamp(value, 0.0f, 1.0f);
                }
                factor = {values[0], values[1], values[2]};
                return {};
            }

            /// The image of the texture reference @p key of @p object into @p image and the wrap modes of its sampler into @p wrap; both stay when
            /// the reference is absent
            std::expected<void, String> ReadImage(JsonView object, StringView key, Optional<uint32_t>& image, TextureWrapping& wrap) {
                const auto info = GltfJson::FindObject(object, key);
                if (!info) {
                    return std::unexpected(info.error());
                }
                if (!*info) {
                    return {};
                }
                const auto found = ImageOfTexture(**info, wrap);
                if (!found) {
                    return std::unexpected(found.error());
                }
                image = *found;
                return {};
            }

            /// ReadImage() and, when the reference is there, its number @p scaleKey (a normal map's `scale`, an occlusion map's `strength`) into @p scale
            std::expected<void, String> ReadScaledImage(JsonView object, StringView key, StringView scaleKey, Optional<uint32_t>& image, TextureWrapping& wrap, float& scale) {
                if (auto read = ReadImage(object, key, image, wrap); !read) {
                    return read;
                }
                const auto info = GltfJson::FindObject(object, key);
                if (!info || !*info) {
                    return {};
                }
                const auto read = GltfJson::ReadFloat(**info, scaleKey, scale);
                if (!read) {
                    return std::unexpected(read.error());
                }
                scale = *read;
                return {};
            }

            /// KHR_materials_emissive_strength multiplies @p factor, which is already kept in the 0 to 1 of glTF
            static std::expected<void, String> ReadEmissiveStrength(JsonView material, Vec3& factor) {
                const auto extensions = GltfJson::FindObject(material, "extensions");
                if (!extensions) {
                    return std::unexpected(extensions.error());
                }
                if (!*extensions) {
                    return {};
                }
                const auto extension = GltfJson::FindObject(**extensions, "KHR_materials_emissive_strength");
                if (!extension) {
                    return std::unexpected(extension.error());
                }
                if (!*extension) {
                    return {};
                }
                const auto strength = GltfJson::ReadFloat(**extension, "emissiveStrength", 1.0f);
                if (!strength) {
                    return std::unexpected(strength.error());
                }
                factor = factor * std::clamp(*strength, 0.0f, kMaxEmissiveStrength);
                return {};
            }

            /// The image of the model that the texture reference @p info shows; none, with a warning, when the engine cannot read it
            std::expected<Optional<uint32_t>, String> ImageOfTexture(JsonView info, TextureWrapping& wrap) {
                const auto texture = GltfJson::FindIndex(info, "index", _textures.size());
                const auto texCoord = GltfJson::FindUint(info, "texCoord");
                for (const auto* member : {&texture, &texCoord}) {
                    if (!*member) {
                        return std::unexpected(member->error());
                    }
                }
                if (!*texture) {
                    return std::unexpected(String("a texture reference without an index"));
                }
                if (texCoord->value_or(0) != 0) {
                    _model.AddWarning("only the first texture coordinates are read");
                }
                // Per texture and not per image: two textures may show one image with two samplers
                if (auto read = ReadWrapping(_textures[**texture], wrap); !read) {
                    return std::unexpected(read.error());
                }
                const auto source = GltfJson::FindIndex(_textures[**texture], "source", _images.size());
                if (!source) {
                    return std::unexpected(source.error());
                }
                if (!*source) {
                    _model.AddWarning("a texture without a PNG or JPEG image is not shown");
                    return Optional<uint32_t>{};
                }
                return ImportImage(**source);
            }

            /// The wrap modes of the sampler of @p texture; glTF repeats both axes where there is no sampler or it says nothing
            std::expected<void, String> ReadWrapping(JsonView texture, TextureWrapping& wrap) const {
                const auto index = GltfJson::FindIndex(texture, "sampler", _samplers.size());
                if (!index) {
                    return std::unexpected(index.error());
                }
                wrap = {TextureWrap::Repeat, TextureWrap::Repeat};
                if (!*index) {
                    return {};
                }
                const JsonView sampler = _samplers[**index];
                if (auto read = ReadWrap(sampler, "wrapS", wrap.u); !read) {
                    return read;
                }
                return ReadWrap(sampler, "wrapT", wrap.v);
            }

            /// The mode @p key of @p sampler into @p wrap, which stays when the member is absent
            static std::expected<void, String> ReadWrap(JsonView sampler, StringView key, TextureWrap& wrap) {
                const auto mode = GltfJson::FindUint(sampler, key);
                if (!mode) {
                    return std::unexpected(mode.error());
                }
                if (!*mode) {
                    return {};
                }
                switch (**mode) {
                    case kGltfClampToEdge:
                        wrap = TextureWrap::Clamp;
                        break;
                    case kGltfMirroredRepeat:
                        wrap = TextureWrap::Mirror;
                        break;
                    case kGltfRepeat:
                        wrap = TextureWrap::Repeat;
                        break;
                    default:
                        return std::unexpected(Format("{} is {}, which is no wrap mode of glTF", key, **mode));
                }
                return {};
            }

            std::expected<Optional<uint32_t>, String> ImportImage(uint32_t index) {
                const JsonView image = _images[index];
                if (image.Find("uri")) {
                    _model.AddWarning("an image given by uri is not read: embed the images in the .glb");
                    return Optional<uint32_t>{};
                }
                const auto view = GltfJson::FindUint(image, "bufferView");
                if (!view) {
                    return std::unexpected(view.error());
                }
                if (!*view) {
                    return std::unexpected(Format("image {} has neither a bufferView nor a uri", index));
                }
                // Images and textures may repeat one view: its bytes are kept once
                if (const auto known = _imageOfView.find(**view); known != _imageOfView.end()) {
                    return Optional<uint32_t>{known->second};
                }
                const auto bytes = _buffers.View(**view);
                if (!bytes) {
                    return std::unexpected(bytes.error());
                }
                const Optional<ModelImageFormat> format = FormatOf(*bytes);
                if (!format) {
                    _model.AddWarning("a texture without a PNG or JPEG image is not shown");
                    return Optional<uint32_t>{};
                }
                // Views that overlap would let a small file ask for any amount of memory
                if (bytes->size() > _imageBytesLeft) {
                    return std::unexpected(String("the images add up to more than the binary chunk (only overlapping views can)"));
                }
                _imageBytesLeft -= bytes->size();

                const uint32_t result = static_cast<uint32_t>(_model.images.size());
                ModelImage& target = _model.images.emplace_back();
                target.format = *format;
                target.bytes.assign(bytes->begin(), bytes->end());
                _imageOfView.emplace(**view, result);
                return Optional<uint32_t>{result};
            }

            const GltfBuffers& _buffers;
            ModelData& _model;
            Vector<JsonView> _textures;
            Vector<JsonView> _images;
            Vector<JsonView> _samplers;
            HashMap<uint32_t, uint32_t> _imageOfView;
            size_t _imageBytesLeft;
        };

    }  // namespace

    std::expected<ModelData, String> ImportGlb(Span<const uint8_t> bytes) {
        JsonTape tape;
        const auto chunks = GltfJson::ParseDocument(bytes, tape);
        if (!chunks) {
            return std::unexpected(chunks.error());
        }
        const JsonView document(tape, 0);
        if (const auto checked = GltfJson::CheckRequiredExtensions(document, kGltfLodExtension); !checked) {
            return std::unexpected(checked.error());
        }
        const auto buffers = GltfBuffers::Create(document, chunks->binary);
        if (!buffers) {
            return std::unexpected(buffers.error());
        }

        ModelData model;
        MaterialImporter materials(*buffers, model, chunks->binary.size());
        if (const auto imported = materials.Import(document); !imported) {
            return std::unexpected(imported.error());
        }
        if (const auto imported = ImportGltfMeshes(document, *buffers, model); !imported) {
            return std::unexpected(imported.error());
        }
        const auto nodeOfFile = ImportGltfSkeleton(document, *buffers, model);
        if (!nodeOfFile) {
            return std::unexpected(nodeOfFile.error());
        }
        if (const auto imported = ImportGltfLods(document, *nodeOfFile, model); !imported) {
            return std::unexpected(imported.error());
        }
        if (const auto imported = ImportGltfAnimations(document, *buffers, *nodeOfFile, model); !imported) {
            return std::unexpected(imported.error());
        }
        if (const auto imported = ImportGltfCollision(model); !imported) {
            return std::unexpected(imported.error());
        }
        return model;
    }

}  // namespace BECore
