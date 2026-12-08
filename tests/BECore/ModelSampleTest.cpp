#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelPose.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-6f;

        /// The sample of tests/BECore/ModelData (make_sample_glb.py)
        std::expected<ModelData, String> ImportSample() {
            const Vector<uint8_t> bytes = ReadFileBytes(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
            return ImportGlb({bytes.data(), bytes.size()});
        }

        /// A matrix written row by row, as it is read
        void ExpectMatrix(const Mat4& actual, const Array<float, Mat4::kElementCount>& rows) {
            for (size_t row = 0; row < 4; ++row) {
                for (size_t column = 0; column < 4; ++column) {
                    EXPECT_NEAR(actual(row, column), rows[row * 4 + column], kTolerance) << "row " << row << ", column " << column;
                }
            }
        }

        size_t VerticesOf(const ModelMesh& mesh) {
            size_t count = 0;
            for (const ModelPrimitive& primitive : mesh.primitives) {
                count += primitive.mesh.vertices.size();
            }
            return count;
        }

    }  // namespace

    TEST(ModelSampleTest, TheSampleHoldsWhatItsScriptSays) {
        const ModelData model = Require(ImportSample());

        EXPECT_TRUE(model.warnings.empty()) << model.warnings.front().c_str();
        ASSERT_EQ(model.meshes.size(), 2u);
        EXPECT_EQ(VerticesOf(At(model.meshes, 0)), 80u);
        EXPECT_EQ(At(At(model.meshes, 0).primitives, 0).influences.size(), 80u);
        EXPECT_EQ(VerticesOf(At(model.meshes, 1)), 4u);
        EXPECT_TRUE(At(At(model.meshes, 1).primitives, 0).influences.empty());
        EXPECT_EQ(model.materials.size(), 2u);
        EXPECT_TRUE(At(model.materials, 0).baseColorImage.has_value());
        EXPECT_TRUE(At(model.materials, 0).normalImage.has_value());
        EXPECT_EQ(model.images.size(), 2u);
        EXPECT_EQ(model.nodes.size(), 5u);

        ASSERT_EQ(model.skins.size(), 1u);
        const ModelSkin& skin = At(model.skins, 0);
        ASSERT_EQ(skin.joints.size(), 2u);
        EXPECT_EQ(At(model.nodes, At(skin.joints, 0)).name, "root"_intern);
        EXPECT_EQ(At(model.nodes, At(skin.joints, 1)).name, "tip"_intern);

        ASSERT_EQ(model.clips.size(), 2u);
        EXPECT_EQ(At(model.clips, 0).name, "bend"_intern);
        EXPECT_FLOAT_EQ(At(model.clips, 0).duration, 1.0f);
        EXPECT_EQ(At(model.clips, 1).name, "sway"_intern);
        EXPECT_FLOAT_EQ(At(model.clips, 1).duration, 2.0f);
        EXPECT_EQ(At(At(model.clips, 1).channels, 0).interpolation, ModelInterpolation::Step);
        EXPECT_EQ(At(At(model.clips, 1).channels, 1).interpolation, ModelInterpolation::CubicSpline);
    }

    // The numbers a later stage's picture of the bent bar stands on
    TEST(ModelSampleTest, BendTurnsTheUpperHalfAboutTheSecondJoint) {
        const ModelData model = Require(ImportSample());
        const ModelSkin& skin = At(model.skins, 0);
        const ModelClip& bend = At(model.clips, 0);

        ModelPose pose;
        Vector<Mat4> world;
        Vector<Mat4> palette;
        const auto sample = [&](float time) {
            ResetToRest(model, pose);
            SampleClip(bend, time, pose);
            ComputeWorldMatrices(model, pose, world);
            ComputeSkinPalette(skin, world, palette);
        };
        constexpr Array<float, Mat4::kElementCount> kStill{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
        constexpr float kHalf = 0.70710678f;  // sine and cosine of 45 degrees

        sample(0.0f);
        ExpectMatrix(At(palette, 0), kStill);
        ExpectMatrix(At(palette, 1), kStill);

        sample(0.5f);
        ExpectMatrix(At(palette, 0), kStill);
        ExpectMatrix(At(palette, 1), {kHalf, -kHalf, 0.0f, kHalf, kHalf, kHalf, 0.0f, 1.0f - kHalf, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f});

        sample(1.0f);
        ExpectMatrix(At(palette, 0), kStill);
        ExpectMatrix(At(palette, 1), {0.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f});
    }

}  // namespace BECore::Tests
