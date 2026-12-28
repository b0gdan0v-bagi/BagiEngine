#include <BECore/Renderer/Render3D/LitSplit.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>
#include <initializer_list>

namespace BECore::Tests {

    namespace {

        // Each instance, set and billboard is told apart by where it is along X; the camera looks from (0, 0, 5) at the origin
        constexpr float kReceiverX = 0.0f;
        constexpr float kRefuserX = 1.0f;
        constexpr float kFadingX = 2.0f;
        constexpr float kNearGlassX = -1.0f;
        constexpr float kFarGlassX = 3.0f;
        constexpr float kReceivingSetX = -2.0f;
        constexpr float kRefusingSetX = -3.0f;
        constexpr float kGlassSetX = -0.5f;
        constexpr Color kSeeThrough{255, 255, 255, 128};

        /// A tonemapped scene with something for every part of the lit pass: cubes that take the decal, one that refuses it, one that fades, two
        /// see-through ones with billboards before, between and behind them, and a set of each kind
        struct SplitFixture {
            SplitFixture(bool decals, bool reflections) : device(New<RecordingGpuDevice>()) {
                renderer.width = 640.0f;
                renderer.height = 480.0f;
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                picture = renderer.CreateTexture(pixel.data(), 1, 1);
                scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
                scene.post.tonemap = Tonemap::Aces;
                if (reflections) {
                    scene.screenReflections.strength = 1.0f;
                }
                if (decals) {
                    Decal decal;
                    decal.material.texture = picture;
                    scene.decals.push_back(decal);
                }
                AddCube(Vec3{kFadingX, 0.0f, 0.0f}).fade = 0.5f;
                AddCube(Vec3{kRefuserX, 0.0f, 0.0f}).receiveDecals = false;
                // The last of the opaque ones and bound as the see-through ones are, so that one batch reaches into them
                AddCube(Vec3{kReceiverX, 0.0f, 0.0f}).material.roughness = 0.1f;
                // See-through instances keep the order of the list: the farther one comes first
                AddCube(Vec3{kNearGlassX, 0.0f, 0.0f}, kSeeThrough);
                AddCube(Vec3{kFarGlassX, 0.0f, 1.0f}, kSeeThrough);
                billboards = {Billboard{.position = Vec3{1.0f, 0.0f, -2.0f}}, Billboard{.position = Vec3{2.0f, 0.0f, 0.5f}}, Billboard{.position = Vec3{3.0f, 0.0f, 3.0f}}};
                scene.billboardGroups.push_back(BillboardGroup{{billboards.data(), billboards.size()}});
                AddSet(0, kReceivingSetX, Material{}, true);
                AddSet(1, kRefusingSetX, Material{}, false);
                AddSet(2, kGlassSetX, Material{{}, kSeeThrough}, true);
            }

            MeshInstance& AddCube(const Vec3& place, Color tint = {255, 255, 255, 255}) {
                scene.instances.push_back(MeshInstance{cube.Get(), Material{{}, tint}, Mat4::Translation(place)});
                return scene.instances.back();
            }

            void AddSet(size_t index, float x, Material material, bool receivesDecals) {
                const InstanceData data = InstanceBatches::MakeData(MeshInstance{cube.Get(), material, Mat4::Translation(Vec3{x, 0.0f, 0.0f})});
                buffers[index] = device->CreateBuffer({BufferUsage::Vertex, sizeof(InstanceData), {}}, {reinterpret_cast<const std::byte*>(&data), sizeof(InstanceData)});
                const Vec3 half{0.5f, 0.5f, 0.5f};
                groups[index] = InstanceGroup{Aabb{Vec3{x, 0.0f, 0.0f} - half, Vec3{x, 0.0f, 0.0f} + half}, 0, 1};
                InstanceSet set{cube.Get(), std::move(material), buffers[index].Get(), {&groups[index], 1}};
                set.receiveDecals = receivesDecals;
                scene.instanceSets.push_back(std::move(set));
            }

            void Render() {
                const std::expected<void, String> rendered = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            /// What one draw shows, an entry per instance; nothing for the passes that only make the reflected picture
            static void Name(const RecordedDraw& draw, Vector<String>& names) {
                const ShaderId shader = draw.pipeline->GetDesc().shader;
                if (shader == ShaderIds::screenReflectionDownsample || shader == ShaderIds::screenReflectionCopy) {
                    return;
                }
                if (shader == ShaderIds::decal3D) {
                    names.push_back(String("decals"));
                    return;
                }
                if (shader == ShaderIds::tonemapAces) {
                    names.push_back(String("tonemap"));
                    return;
                }
                for (uint32_t i = 0; i < draw.instanceCount; ++i) {
                    if (shader == ShaderIds::particle3D) {
                        names.push_back(Format("billboard {}", static_cast<int>(draw.InstanceAs<BillboardInstance>(i).placement.x)));
                        continue;
                    }
                    const float x = (draw.InstanceAs<InstanceData>(i).model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).x;
                    const char* const what = shader == ShaderIds::lit3DReflectInstanced ? "reflect" : (draw.instanceBuffer != nullptr ? "set" : "mesh");
                    names.push_back(Format("{} {}", what, x));
                }
            }

            /// What each pass with a colour target draws, a string a pass, in the order of the recording
            Vector<String> Passes() const {
                Vector<String> passes;
                Vector<String> names;
                size_t next = 0;
                bool colour = false;
                for (const GpuCommand& command : device->commands) {
                    if (command.kind == GpuCommandKind::BeginPass) {
                        colour = command.pass.colorAttachment;
                        names.clear();
                    } else if (command.kind == GpuCommandKind::DrawIndexed) {
                        const RecordedDraw& draw = device->draws[next++];
                        if (colour) {
                            Name(draw, names);
                        }
                    } else if (command.kind == GpuCommandKind::EndPass && !names.empty()) {
                        String joined = names.front();
                        for (size_t i = 1; i < names.size(); ++i) {
                            joined += ", ";
                            joined += names[i];
                        }
                        passes.push_back(std::move(joined));
                        names.clear();
                    }
                }
                return passes;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            IntrusivePtr<ITexture> picture;
            Array<IntrusivePtr<IGpuBuffer>, 3> buffers;
            Array<InstanceGroup, 3> groups{};
            Array<Billboard, 3> billboards{};
            Scene3D scene;
            Renderer3D renderer3D;
        };

    }  // namespace

    TEST(Renderer3DPassSplitTest, EveryInstanceOfABatchAndEverySetFallsIntoTheOnePhaseThatIsItsOwn) {
        constexpr uint32_t kTranslucentBegin = 4;
        const auto batch = [](uint32_t first, uint32_t count, bool refusesDecals) {
            InstanceBatch draw;
            draw.firstInstance = first;
            draw.instanceCount = count;
            draw.refusesDecals = refusesDecals;
            return draw;
        };
        // Opaque alone, reaching into the see-through ones, see-through alone, refusing the decals, and empty at the border
        const Array<InstanceBatch, 5> batches{batch(0, 2, false), batch(2, 4, false), batch(6, 2, false), batch(0, 4, true), batch(kTranslucentBegin, 0, false)};
        InstanceSet receiver;
        InstanceSet refuser;
        refuser.receiveDecals = false;
        InstanceSet glass;
        glass.material.tint = kSeeThrough;
        const std::initializer_list<LitPhase> phases{LitPhase::UnderDecals, LitPhase::Main, LitPhase::SeeThrough};

        for (const bool decalled : {false, true}) {
            for (const bool later : {false, true}) {
                SCOPED_TRACE(testing::Message() << "decalled " << decalled << ", see-through later " << later);
                const LitSplit split{.decalled = decalled, .seeThroughLater = later, .translucentBegin = kTranslucentBegin};
                const auto phaseOf = [&](bool seeThrough, bool takesDecals) {
                    if (seeThrough) {
                        return later ? LitPhase::SeeThrough : LitPhase::Main;
                    }
                    return decalled && takesDecals ? LitPhase::UnderDecals : LitPhase::Main;
                };
                for (const InstanceBatch& draw : batches) {
                    const uint32_t end = draw.firstInstance + draw.instanceCount;
                    uint32_t drawn = 0;
                    for (const LitPhase phase : phases) {
                        const InstanceRange range = split.RangeOf(phase, draw);
                        for (uint32_t i = range.first; i < range.end; ++i) {
                            ++drawn;
                            EXPECT_TRUE(i >= draw.firstInstance && i < end) << "instance " << i << " of the batch from " << draw.firstInstance;
                            EXPECT_EQ(phase, phaseOf(i >= kTranslucentBegin, !draw.refusesDecals)) << "instance " << i << " of the batch from " << draw.firstInstance;
                        }
                    }
                    EXPECT_EQ(drawn, draw.instanceCount) << "the batch from " << draw.firstInstance;
                }
                for (const LitPhase phase : phases) {
                    SCOPED_TRACE(testing::Message() << "phase " << static_cast<int>(phase));
                    EXPECT_EQ(split.Takes(phase, receiver), phase == phaseOf(false, true));
                    EXPECT_EQ(split.Takes(phase, refuser), phase == phaseOf(false, false));
                    EXPECT_EQ(split.Takes(phase, glass), phase == phaseOf(true, false));
                }
            }
        }
    }

    TEST(Renderer3DPassSplitTest, EveryInstanceAndGroupIsDrawnOnceWithAndWithoutDecalsAndReflections) {
        struct Case {
            bool decals;
            bool reflections;
            Vector<String> passes;
        };
        // Among the see-through instances: a billboard is drawn before the first of them that is nearer than it
        const String glass = String("billboard 1, mesh -1, billboard 2, mesh 3, billboard 3");
        const Array<Case, 4> cases{
            Case{false, false, {Format("set -2, set -3, set -0.5, mesh 2, mesh 1, mesh 0, {}", glass), String("tonemap")}},
            Case{true, false, {String("set -2, mesh 2, mesh 0"), String("decals"), Format("set -3, set -0.5, mesh 1, {}", glass), String("tonemap")}},
            Case{false, true, {String("set -2, set -3, mesh 2, mesh 1, mesh 0"), String("reflect 1, reflect 0"), Format("set -0.5, {}", glass), String("tonemap")}},
            Case{true, true, {String("set -2, mesh 2, mesh 0"), String("decals"), String("set -3, mesh 1"), String("reflect 0"), Format("set -0.5, {}", glass), String("tonemap")}},
        };
        for (const Case& expected : cases) {
            SCOPED_TRACE(testing::Message() << "decals " << expected.decals << ", reflections " << expected.reflections);
            SplitFixture f(expected.decals, expected.reflections);
            f.Render();
            EXPECT_EQ(f.Passes(), expected.passes);
        }
    }

}  // namespace BECore::Tests
