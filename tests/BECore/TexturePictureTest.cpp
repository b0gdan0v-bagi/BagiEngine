// The picture of a texture in a square (AssetInspector/TexturePicture), drawn in an ImGui context with no backend.

#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Widgets/AssetInspector/TexturePicture.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{640.0f, 480.0f};
        constexpr ImVec2 kMin{10.0f, 20.0f};
        constexpr float kSide = 100.0f;
        constexpr float kCheckerCell = 8.0f;
        constexpr uint32_t kWidth = 200;
        constexpr uint32_t kHeight = 100;
        constexpr int kQuadVertices = 4;

        class TexturePictureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                ImGui::NewFrame();
            }

            void TearDown() override {
                ImGui::EndFrame();
                ImGui::DestroyContext();
            }

            /// Draws @p srcRect and expects the image, the last quad of the list, to cover @p min to @p max with @p uvMin to @p uvMax
            void ExpectPicture(const Rect& srcRect, ImVec2 min, ImVec2 max, ImVec2 uvMin, ImVec2 uvMax) {
                ImDrawList& drawList = *ImGui::GetForegroundDrawList();
                DrawTextureInSquare(drawList, *_texture, srcRect, kMin, kSide, kCheckerCell);
                ASSERT_GE(drawList.VtxBuffer.Size, kQuadVertices);
                const ImDrawVert& topLeft = drawList.VtxBuffer[drawList.VtxBuffer.Size - kQuadVertices];
                const ImDrawVert& bottomRight = drawList.VtxBuffer[drawList.VtxBuffer.Size - kQuadVertices / 2];
                EXPECT_FLOAT_EQ(topLeft.pos.x, min.x);
                EXPECT_FLOAT_EQ(topLeft.pos.y, min.y);
                EXPECT_FLOAT_EQ(bottomRight.pos.x, max.x);
                EXPECT_FLOAT_EQ(bottomRight.pos.y, max.y);
                EXPECT_FLOAT_EQ(topLeft.uv.x, uvMin.x);
                EXPECT_FLOAT_EQ(topLeft.uv.y, uvMin.y);
                EXPECT_FLOAT_EQ(bottomRight.uv.x, uvMax.x);
                EXPECT_FLOAT_EQ(bottomRight.uv.y, uvMax.y);
            }

            IntrusivePtr<RecordedTexture> _texture = New<RecordedTexture>(Vector<uint8_t>{}, kWidth, kHeight);
        };

        TEST_F(TexturePictureTest, AWideTextureFillsTheWidthAndIsCentredInTheHeight) {
            ExpectPicture({}, {10.0f, 45.0f}, {110.0f, 95.0f}, {0.0f, 0.0f}, {1.0f, 1.0f});
        }

        TEST_F(TexturePictureTest, ASourceRectIsFittedByItsOwnAspectAndDrawnWithItsUvs) {
            ExpectPicture({50.0f, 0.0f, 50.0f, 100.0f}, {35.0f, 20.0f}, {85.0f, 120.0f}, {0.25f, 0.0f}, {0.5f, 1.0f});
        }

    }  // namespace

}  // namespace BECore::Tests
