#include <BECore/Model/GltfLayout.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-4f;

        /// The layout of the document with the members @p members
        std::expected<LayoutData, String> Read(StringView members) {
            String json(R"({"asset":{"version":"2.0"})");
            if (!members.empty()) {
                json += ",";
                json.append(members.data(), members.size());
            }
            json += "}";
            const Vector<uint8_t> file = MakeGlb(json, {});
            return ReadGlbLayout({file.data(), file.size()});
        }

        void ExpectRefused(StringView members, StringView why) {
            const auto layout = Read(members);
            ASSERT_FALSE(layout.has_value()) << String(members).c_str();
            EXPECT_TRUE(Contains(layout.error(), why)) << layout.error().c_str();
        }

        const LayoutNode* FindNode(const LayoutData& layout, StringView name) {
            for (const LayoutNode& node : layout.nodes) {
                if (node.name == name) {
                    return &node;
                }
            }
            return nullptr;
        }

        /// Whether a skip of the node @p node says @p why
        bool Skipped(const LayoutData& layout, StringView node, StringView why) {
            for (const LayoutSkip& skip : layout.skipped) {
                if (skip.node == node && Contains(skip.reason, why)) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    TEST(GltfLayoutTest, ReadsPiecesWithTheirTreeAndTransforms) {
        // The child stands before its parent in the file; the turn is not a unit quaternion
        const auto layout = Read(R"("meshes":[{"primitives":[]}],"nodes":[
            {"name":"Crate.001","mesh":0,"translation":[1,2,3],"rotation":[0,2,0,2],"scale":[2,2,0.5],"extras":{"model":"props/crate","other":7}},
            {"name":"Floor","children":[0,2]},
            {"name":"Barrel","mesh":0,"extras":5}
        ])");
        ASSERT_TRUE(layout.has_value()) << layout.error().c_str();
        ASSERT_EQ(layout->nodes.size(), 3u);
        EXPECT_TRUE(layout->skipped.empty());

        const LayoutNode& floor = At(layout->nodes, 0);
        EXPECT_EQ(floor.name, "Floor");
        EXPECT_FALSE(floor.parent.has_value());
        EXPECT_FALSE(floor.hasMesh);
        EXPECT_FALSE(floor.model.has_value());
        EXPECT_EQ(floor.transform.scale, Vec3(1.0f, 1.0f, 1.0f));

        const LayoutNode& crate = Require(FindNode(*layout, "Crate.001"));
        EXPECT_EQ(crate.parent, Optional<uint32_t>{0u});
        EXPECT_TRUE(crate.hasMesh);
        EXPECT_EQ(crate.model, Optional<String>{String("props/crate")});
        EXPECT_EQ(crate.transform.translation, Vec3(1.0f, 2.0f, 3.0f));
        EXPECT_EQ(crate.transform.scale, Vec3(2.0f, 2.0f, 0.5f));
        EXPECT_NEAR(crate.transform.rotation.y, std::numbers::sqrt2_v<float> / 2.0f, kTolerance);
        EXPECT_NEAR(crate.transform.rotation.w, std::numbers::sqrt2_v<float> / 2.0f, kTolerance);

        const LayoutNode& barrel = Require(FindNode(*layout, "Barrel"));
        EXPECT_EQ(barrel.parent, Optional<uint32_t>{0u});
        EXPECT_FALSE(barrel.model.has_value());
    }

    TEST(GltfLayoutTest, ReadsTheCameraAndTheThreeLights) {
        const auto layout = Read(R"("extensionsRequired":["KHR_lights_punctual"],
            "cameras":[{"type":"perspective","perspective":{"yfov":1.0471976,"znear":0.25,"zfar":500}},{"type":"perspective","perspective":{"yfov":0.5,"znear":1}}],
            "extensions":{"KHR_lights_punctual":{"lights":[
                {"type":"directional"},
                {"type":"point","color":[0.5,0.25,0],"intensity":40,"range":12},
                {"type":"spot","intensity":3,"spot":{"innerConeAngle":0.2,"outerConeAngle":0.6}},
                {"type":"spot"}
            ]}},
            "nodes":[
                {"name":"Eye","camera":0},{"name":"Far","camera":1},
                {"name":"Sun","extensions":{"KHR_lights_punctual":{"light":0}}},
                {"name":"Lamp","extensions":{"KHR_lights_punctual":{"light":1}}},
                {"name":"Torch","extensions":{"KHR_lights_punctual":{"light":2}}},
                {"name":"Plain","extensions":{"KHR_lights_punctual":{"light":3}}}
            ])");
        ASSERT_TRUE(layout.has_value()) << layout.error().c_str();
        EXPECT_TRUE(layout->skipped.empty());

        const LayoutCamera eye = Require(FindNode(*layout, "Eye")).camera.value_or(LayoutCamera{});
        EXPECT_NEAR(eye.fovYDegrees, 60.0f, kTolerance);
        EXPECT_EQ(eye.nearPlane, 0.25f);
        EXPECT_EQ(eye.farPlane, Optional<float>{500.0f});
        EXPECT_FALSE(Require(FindNode(*layout, "Far")).camera.value_or(LayoutCamera{}).farPlane.has_value());

        const LayoutLight sun = Require(FindNode(*layout, "Sun")).light.value_or(LayoutLight{});
        EXPECT_EQ(sun.type, LayoutLightType::Directional);
        EXPECT_EQ(sun.color, Vec3(1.0f, 1.0f, 1.0f));
        EXPECT_EQ(sun.intensity, 1.0f);
        EXPECT_FALSE(sun.range.has_value());

        const LayoutLight lamp = Require(FindNode(*layout, "Lamp")).light.value_or(LayoutLight{});
        EXPECT_EQ(lamp.type, LayoutLightType::Point);
        EXPECT_EQ(lamp.color, Vec3(0.5f, 0.25f, 0.0f));
        EXPECT_EQ(lamp.intensity, 40.0f);
        EXPECT_EQ(lamp.range, Optional<float>{12.0f});

        const LayoutLight torch = Require(FindNode(*layout, "Torch")).light.value_or(LayoutLight{});
        EXPECT_EQ(torch.type, LayoutLightType::Spot);
        EXPECT_EQ(torch.innerConeAngle, 0.2f);
        EXPECT_EQ(torch.outerConeAngle, 0.6f);
        const LayoutLight plain = Require(FindNode(*layout, "Plain")).light.value_or(LayoutLight{});
        EXPECT_EQ(plain.innerConeAngle, 0.0f);
        EXPECT_NEAR(plain.outerConeAngle, std::numbers::pi_v<float> / 4.0f, kTolerance);
    }

    TEST(GltfLayoutTest, TakesTheNodesOfTheDefaultScene) {
        constexpr StringView kNodes = R"("nodes":[{"name":"A","children":[1]},{"name":"Below"},{"name":"B"}])";
        const auto names = [&](StringView scenes) {
            const auto layout = Read(Format("{}{}", scenes, kNodes));
            String result;
            if (layout) {
                for (const LayoutNode& node : layout->nodes) {
                    result += node.name;
                    result += " ";
                }
            }
            return result;
        };
        EXPECT_EQ(names(R"("scene":1,"scenes":[{"nodes":[0]},{"nodes":[2]}],)"), "B ");
        EXPECT_EQ(names(R"("scenes":[{"nodes":[0]},{"nodes":[2]}],)"), "A Below ");
        EXPECT_EQ(names(""), "A B Below ");
    }

    TEST(GltfLayoutTest, RefusesWhatItCannotPlace) {
        ExpectRefused(R"("extensionsRequired":["KHR_draco_mesh_compression"])", "KHR_draco_mesh_compression");
        ExpectRefused(R"("nodes":[{"name":"A","matrix":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}])", "matrix");
        ExpectRefused(R"("nodes":[{}])", "no name");
        ExpectRefused(R"("nodes":[{"name":""}])", "no name");
        ExpectRefused(Format(R"("nodes":[{{"name":"{}"}}])", String(5000, 'a')), "longer than");
        ExpectRefused(R"("nodes":[{"name":"a\nb"}])", "control character");
        ExpectRefused(R"("nodes":[{"name":"a\u0085b"}])", "control character");
        ExpectRefused(R"("nodes":[{"name":"A"},{"name":"A"}])", "two nodes are named 'A'");
        ExpectRefused(R"("nodes":[{"name":"A","children":[1]},{"name":"B","children":[0]}])", "cycle");
        ExpectRefused(R"("nodes":[{"name":"A","children":[2]},{"name":"B","children":[2]},{"name":"C"}])", "two parents");
        ExpectRefused(R"("scenes":[{"nodes":[1]}],"nodes":[{"name":"A","children":[1]},{"name":"B"}])", "has a parent");
        ExpectRefused(R"("scenes":[{"nodes":[3]}],"nodes":[{"name":"A"}])", "index into 1");
        ExpectRefused(R"("scene":1,"scenes":[{}])", "'scene'");
        ExpectRefused(R"("nodes":[{"name":"A","mesh":0}])", "'mesh'");
        ExpectRefused(R"("nodes":[{"name":"A","camera":0}])", "'camera'");
        ExpectRefused(R"("nodes":[{"name":"A","extensions":{"KHR_lights_punctual":{"light":0}}}])", "'light'");
        ExpectRefused(R"("nodes":[{"name":5}])", "'name' is not a string");
        ExpectRefused(R"("nodes":[{"name":"A","translation":[1,2]}])", "'translation'");
        ExpectRefused(R"("nodes":[{"name":"A","scale":[1,1,1e39]}])", "'scale'");
        ExpectRefused(R"("nodes":[{"name":"A","extras":{"model":3}}])", "'extras.model'");
        ExpectRefused(R"("cameras":[{"type":"perspective","perspective":{"yfov":"wide"}}])", "'yfov'");
        ExpectRefused(R"("extensions":{"KHR_lights_punctual":{"lights":[{"type":"point","intensity":1e39}]}})", "'intensity'");
        ExpectRefused(R"("animations":{})", "'animations'");
    }

    TEST(GltfLayoutTest, RefusesTooManyNodesAndTooDeepATree) {
        const auto chain = [](size_t count) {
            String nodes(R"("nodes":[)");
            for (size_t i = 0; i < count; ++i) {
                AppendFormat(nodes, R"({}{{"name":"n{}")", i == 0 ? "" : ",", i);
                if (i + 1 < count) {
                    AppendFormat(nodes, R"(,"children":[{}])", i + 1);
                }
                nodes += "}";
            }
            nodes += "]";
            return nodes;
        };
        const auto deepest = Read(chain(SceneNodePathLimits::kMaxSegments));
        EXPECT_TRUE(deepest.has_value()) << deepest.error().c_str();
        ExpectRefused(chain(SceneNodePathLimits::kMaxSegments + 1), "deeper than");

        String many(R"("nodes":[{})");
        for (size_t i = 0; i < kMaxLayoutNodes; ++i) {
            many += ",{}";
        }
        many += "]";
        ExpectRefused(many, "at most");
    }

    TEST(GltfLayoutTest, SkipsWhatItDoesNotReadAndSaysSo) {
        const auto layout = Read(R"("cameras":[
                {"type":"orthographic","orthographic":{"xmag":1,"ymag":1,"znear":0,"zfar":1}},
                {"type":"perspective","perspective":{"yfov":4,"znear":1}},
                {"type":"perspective","perspective":{"yfov":1,"znear":0}},
                {"type":"perspective","perspective":{"yfov":1,"znear":5,"zfar":2}}
            ],
            "extensions":{"KHR_lights_punctual":{"lights":[
                {"type":"area"},
                {"type":"point","intensity":-1},
                {"type":"point","range":0},
                {"type":"spot","spot":{"innerConeAngle":0.5,"outerConeAngle":0.4}}
            ]}},
            "skins":[{},{}],"animations":[{}],
            "nodes":[
                {"name":"Flat","camera":0},{"name":"Wide","camera":1},{"name":"Near","camera":2},{"name":"Inverted","camera":3},
                {"name":"Area","extensions":{"KHR_lights_punctual":{"light":0}}},
                {"name":"Dark","extensions":{"KHR_lights_punctual":{"light":1}}},
                {"name":"Short","extensions":{"KHR_lights_punctual":{"light":2}}},
                {"name":"Cone","extensions":{"KHR_lights_punctual":{"light":3}}}
            ])");
        ASSERT_TRUE(layout.has_value()) << layout.error().c_str();
        ASSERT_EQ(layout->nodes.size(), 8u);
        for (const LayoutNode& node : layout->nodes) {
            EXPECT_FALSE(node.camera.has_value() || node.light.has_value()) << node.name.c_str();
        }
        EXPECT_TRUE(Skipped(*layout, "Flat", "perspective"));
        EXPECT_TRUE(Skipped(*layout, "Wide", "'yfov'"));
        EXPECT_TRUE(Skipped(*layout, "Near", "'znear'"));
        EXPECT_TRUE(Skipped(*layout, "Inverted", "'zfar'"));
        EXPECT_TRUE(Skipped(*layout, "Area", "only directional"));
        EXPECT_TRUE(Skipped(*layout, "Dark", "below 0"));
        EXPECT_TRUE(Skipped(*layout, "Short", "'range'"));
        EXPECT_TRUE(Skipped(*layout, "Cone", "cone angles"));
        EXPECT_TRUE(Skipped(*layout, "", "skins"));
        EXPECT_TRUE(Skipped(*layout, "", "animations"));
        EXPECT_EQ(layout->skipped.size(), 10u);
    }

}  // namespace BECore::Tests
