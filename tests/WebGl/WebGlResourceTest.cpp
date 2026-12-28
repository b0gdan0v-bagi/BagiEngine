#include <Common/FrameCapture.h>
#include <CoreWebGl/WebGlTexture.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 32;
        constexpr uint32_t kTextureWidth = 8;
        constexpr uint32_t kTextureHeight = 4;
        const Color kRed{255, 0, 0, 255};

        PixelBuffer SolidImage(uint32_t width, uint32_t height, const Color& colour) {
            PixelBuffer image;
            image.width = width;
            image.height = height;
            for (uint32_t pixel = 0; pixel < width * height; ++pixel) {
                image.rgba.insert(image.rgba.end(), {colour.r, colour.g, colour.b, colour.a});
            }
            return image;
        }

    }  // namespace

    // A texture let go leaves the context at once, and the rest with their backend
    TEST(WebGlResourceTest, TheTexturesLetGoAndThoseOfADestroyedBackendLeaveTheContext) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            const PixelBuffer pixels = SolidImage(kTextureWidth, kTextureHeight, kRed);
            const IntrusivePtr<ITexture> texture = backend.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            IntrusivePtr<ITexture> dropped = backend.CreateTexture(pixels.rgba.data(), kTextureWidth, kTextureHeight);
            ASSERT_TRUE(texture && dropped);
            const GLuint textureName = static_cast<const WebGlTexture&>(*texture).GetGlTexture();
            const GLuint droppedName = static_cast<const WebGlTexture&>(*dropped).GetGlTexture();
            dropped = {};
            EXPECT_EQ(glIsTexture(droppedName), static_cast<GLboolean>(GL_FALSE));

            backend.Destroy();
            // The second start gets the context object of the first
            ASSERT_TRUE(backend.InitializeOffscreen(kSide, kSide));
            EXPECT_EQ(glIsTexture(textureName), static_cast<GLboolean>(GL_FALSE));
        });
    }

}  // namespace BECore::Tests
