#include <BECore/Utils/ScopeGuard.h>
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <basisu/encoder/basisu_enc.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // SDL_image and the basisu encoder each bring a copy of QOI; a program that links both has to keep both readers working
    TEST(QoiReaders, SdlImageAndBasisuReadTheSamePixelsInOneProgram) {
        // A header of 2x1 RGBA, one literal pixel chunk (0xff) each, the end marker
        const Array<uint8_t, 32> file = {'q', 'o', 'i', 'f', 0, 0, 0, 2, 0, 0, 0, 1, 4, 0, 0xff, 10, 20, 30, 255, 0xff, 200, 100, 50, 128, 0, 0, 0, 0, 0, 0, 0, 1};
        const Array<uint8_t, 8> pixels = {10, 20, 30, 255, 200, 100, 50, 128};

        // Straight from the library: ReadImageFile takes no QOI file
        SDL_IOStream* const stream = SDL_IOFromConstMem(file.data(), file.size());
        ASSERT_NE(stream, nullptr) << SDL_GetError();
        ScopeGuard streamGuard([stream] { SDL_CloseIO(stream); });
        SDL_Surface* const loaded = IMG_LoadQOI_IO(stream);
        ASSERT_NE(loaded, nullptr) << SDL_GetError();
        ScopeGuard loadedGuard([loaded] { SDL_DestroySurface(loaded); });
        ASSERT_EQ(loaded->format, SDL_PIXELFORMAT_RGBA32);
        ASSERT_EQ(loaded->w, 2);
        ASSERT_EQ(loaded->h, 1);
        const auto* read = static_cast<const uint8_t*>(loaded->pixels);
        EXPECT_EQ(Vector<uint8_t>(read, read + pixels.size()), Vector<uint8_t>(pixels.begin(), pixels.end()));

        basisu::image image;
        ASSERT_TRUE(basisu::load_qoi(file.data(), file.size(), image));
        ASSERT_EQ(image.get_width(), 2u);
        ASSERT_EQ(image.get_height(), 1u);
        const auto* decoded = reinterpret_cast<const uint8_t*>(image.get_ptr());
        EXPECT_EQ(Vector<uint8_t>(decoded, decoded + pixels.size()), Vector<uint8_t>(pixels.begin(), pixels.end()));
    }

}  // namespace BECore::Tests
