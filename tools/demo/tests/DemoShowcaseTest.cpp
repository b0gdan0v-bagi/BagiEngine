#include <BECore/File/File.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Renderer/Material/MaterialAsset.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Demo::Tests {

    namespace {

        /// The models of `make_showcase_models.py`; a file of that folder that is not here is checked too, a file here that is missing fails
        constexpr StringView kModelNames[] = {"showcase_island.glb", "showcase_pine.glb", "showcase_rock.glb", "showcase_hut.glb", "showcase_lantern.glb", "showcase_pedestal.glb"};
        constexpr StringView kModelPrefix = "showcase_";
        constexpr StringView kModelSuffix = ".glb";
        constexpr StringView kChromeMaterial = "ShowcaseChrome.material.xml";

        /// The scene is a diorama on a Mac's GPU in a window: the models stay small (the island and the pine are instanced by the scene)
        constexpr size_t kMaxTrianglesPerModel = 4000;
        constexpr size_t kMaxTrianglesOfAllModels = 12000;

        constexpr float kSizeTolerance = 0.02f;
        constexpr float kUnitLengthTolerance = 1e-3f;
        constexpr float kMostSunkRock = 0.15f;
        constexpr float kLargestRock = 1.0f;

        /// What the scene counts on of a model: the size of its box, and the height of the lowest point
        struct ModelSize {
            StringView file;
            Vec3 size;
            float bottom;
        };

        constexpr ModelSize kModelSizes[] = {
            {"showcase_island.glb", {14.0f, 2.05f, 14.0f}, -1.6f},                                                         // the top's middle is at y = 0, hills of 0.45 at most
            {"showcase_pine.glb", {2.0f, 3.0f, 2.0f}, 0.0f},       {"showcase_hut.glb", {3.6f, 3.1f, 3.0f}, 0.0f},         // the roof included
            {"showcase_lantern.glb", {0.34f, 2.37f, 0.34f}, 0.0f}, {"showcase_pedestal.glb", {1.24f, 0.9f, 1.24f}, 0.0f},  // the crystal stands on its top, 0.9 m up
        };

        Path AssetsFolder() {
            return Path(BagiContentRoots::kEngine) / "tools" / "demo" / "assets";
        }

        Vector<uint8_t> ReadModelBytes(StringView name) {
            return BECore::Tests::ReadFileBytes(AssetsFolder() / "models" / Path(name));
        }

        std::expected<ModelData, String> ImportModel(const Vector<uint8_t>& bytes) {
            return ImportGlb({bytes.data(), bytes.size()});
        }

        /// The models of the folder: every `showcase_*.glb` on disk, with the names above, so a new file is held to the same rules
        Vector<String> ModelFiles() {
            Vector<String> files;
            for (const StringView name : kModelNames) {
                files.emplace_back(name);
            }
            const Path folder = AssetsFolder() / "models";
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView name, FileKind kind) {
                const bool isModel = kind == FileKind::File && name.starts_with(kModelPrefix) && name.ends_with(kModelSuffix);
                if (isModel && std::find(files.begin(), files.end(), name) == files.end()) {
                    files.emplace_back(name);
                }
                return true;
            });
            EXPECT_TRUE(walked.has_value()) << folder.CStr();
            return files;
        }

        Aabb ModelBox(const ModelData& model) {
            Aabb box{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
            for (const ModelMesh& mesh : model.meshes) {
                box.Extend(mesh.bounds);
            }
            return box;
        }

        size_t TriangleCount(const ModelData& model) {
            size_t count = 0;
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    count += primitive.mesh.indices.size() / 3;
                }
            }
            return count;
        }

        size_t CountOf(const Vector<uint8_t>& bytes, StringView text) {
            const StringView all(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            size_t count = 0;
            for (size_t at = all.find(text); at != StringView::npos; at = all.find(text, at + text.size())) {
                ++count;
            }
            return count;
        }

        /// Whether a primitive of the model has a material that gives off light
        bool HasEmissivePrimitive(const ModelData& model) {
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    if (primitive.material && model.materials[*primitive.material].emissiveFactor.LengthSquared() > 0.0f) {
                        return true;
                    }
                }
            }
            return false;
        }

        bool HasMetalPrimitive(const ModelData& model, float least) {
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    if (primitive.material && model.materials[*primitive.material].metallicFactor >= least) {
                        return true;
                    }
                }
            }
            return false;
        }

        std::expected<ModelData, String> ImportNamed(StringView name) {
            return ImportModel(ReadModelBytes(name));
        }

    }  // namespace

    TEST(DemoShowcaseModelsTest, EveryModelImportsWithNoFinding) {
        for (const String& name : ModelFiles()) {
            const auto model = ImportNamed(name);
            ASSERT_TRUE(model.has_value()) << name.c_str() << ": " << model.error().c_str();
            EXPECT_TRUE(model->warnings.empty()) << name.c_str() << ": " << model->warnings.front().c_str();
            EXPECT_GT(TriangleCount(*model), 0u) << name.c_str();
        }
    }

    TEST(DemoShowcaseModelsTest, EveryPrimitiveCarriesItsOwnUnitNormalsFacingOutwards) {
        for (const String& name : ModelFiles()) {
            const Vector<uint8_t> bytes = ReadModelBytes(name);
            const auto model = ImportModel(bytes);
            ASSERT_TRUE(model.has_value()) << name.c_str();
            // An import makes flat normals for a primitive that has none, so the file itself is asked
            size_t primitives = 0;
            for (const ModelMesh& mesh : model->meshes) {
                primitives += mesh.primitives.size();
            }
            EXPECT_EQ(CountOf(bytes, "\"NORMAL\""), primitives) << name.c_str();
            for (const ModelMesh& mesh : model->meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    for (const Vertex3D& vertex : primitive.mesh.vertices) {
                        EXPECT_NEAR(vertex.normal.Length(), 1.0f, kUnitLengthTolerance) << name.c_str();
                    }
                    const Vector<uint32_t>& indices = primitive.mesh.indices;
                    const Vector<Vertex3D>& vertices = primitive.mesh.vertices;
                    size_t inward = 0;
                    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                        const Vertex3D& a = vertices[indices[i]];
                        const Vertex3D& b = vertices[indices[i + 1]];
                        const Vertex3D& c = vertices[indices[i + 2]];
                        const Vec3 geometric = Cross(b.position - a.position, c.position - a.position);
                        if (Dot(geometric, a.normal + b.normal + c.normal) <= 0.0f) {
                            ++inward;
                        }
                    }
                    EXPECT_EQ(inward, 0u) << name.c_str() << ": triangles whose winding disagrees with their normals";
                }
            }
        }
    }

    TEST(DemoShowcaseModelsTest, TheBoxesAreTheSizesTheSceneCountsOn) {
        for (const ModelSize& expected : kModelSizes) {
            const auto model = ImportNamed(expected.file);
            ASSERT_TRUE(model.has_value()) << String(expected.file).c_str();
            const Aabb box = ModelBox(*model);
            const Vec3 size = box.max - box.min;
            EXPECT_NEAR(size.x, expected.size.x, kSizeTolerance) << String(expected.file).c_str();
            EXPECT_NEAR(size.y, expected.size.y, kSizeTolerance) << String(expected.file).c_str();
            EXPECT_NEAR(size.z, expected.size.z, kSizeTolerance) << String(expected.file).c_str();
            EXPECT_NEAR(box.min.y, expected.bottom, kSizeTolerance) << String(expected.file).c_str();
        }
    }

    TEST(DemoShowcaseModelsTest, TheRockIsSmallAndSitsJustIntoTheGround) {
        const auto model = ImportNamed("showcase_rock.glb");
        ASSERT_TRUE(model.has_value());
        const Aabb box = ModelBox(*model);
        EXPECT_LE(box.min.y, 0.0f);
        EXPECT_GE(box.min.y, -kMostSunkRock);
        EXPECT_LT(box.max.x - box.min.x, kLargestRock);
        EXPECT_LT(box.max.z - box.min.z, kLargestRock);
    }

    TEST(DemoShowcaseModelsTest, TheTrianglesStayUnderTheBudget) {
        size_t total = 0;
        for (const String& name : ModelFiles()) {
            const auto model = ImportNamed(name);
            ASSERT_TRUE(model.has_value()) << name.c_str();
            const size_t count = TriangleCount(*model);
            EXPECT_LE(count, kMaxTrianglesPerModel) << name.c_str();
            total += count;
        }
        EXPECT_LE(total, kMaxTrianglesOfAllModels);
    }

    TEST(DemoShowcaseModelsTest, TheHutAndTheLanternGiveOffLightAndThePedestalHasAMetalRim) {
        const auto hut = ImportNamed("showcase_hut.glb");
        const auto lantern = ImportNamed("showcase_lantern.glb");
        const auto pedestal = ImportNamed("showcase_pedestal.glb");
        ASSERT_TRUE(hut.has_value() && lantern.has_value() && pedestal.has_value());
        EXPECT_TRUE(HasEmissivePrimitive(*hut));
        EXPECT_TRUE(HasEmissivePrimitive(*lantern));
        EXPECT_FALSE(HasEmissivePrimitive(*pedestal));
        EXPECT_TRUE(HasMetalPrimitive(*pedestal, 0.5f));
    }

    TEST(DemoShowcaseModelsTest, TheChromeMaterialReadsAsAMetalOfTheLitSurface) {
        const String text = BECore::Tests::ReadFile(AssetsFolder() / "materials" / Path(kChromeMaterial));
        const auto material = ReadMaterialAsset(text);
        ASSERT_TRUE(material.has_value()) << (material ? "" : material.error().front().c_str());
        EXPECT_TRUE(material->shader.Empty());
        float metallic = -1.0f;
        float roughness = -1.0f;
        for (const MaterialParameter& parameter : material->parameters) {
            if (parameter.name.ToStringView() == "metallicFactor") {
                metallic = parameter.x;
            } else if (parameter.name.ToStringView() == "roughnessFactor") {
                roughness = parameter.x;
            }
        }
        EXPECT_FLOAT_EQ(metallic, 1.0f);
        EXPECT_GE(roughness, 0.0f);
        EXPECT_LE(roughness, 0.3f);
    }

}  // namespace BECore::Demo::Tests
