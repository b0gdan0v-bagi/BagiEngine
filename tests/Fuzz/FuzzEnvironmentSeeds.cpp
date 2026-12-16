#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/HalfFloat.h>
#include <Fuzz/FuzzSeeds.h>

namespace BECore::Fuzz {

    namespace {

        constexpr const char* kEnvironmentFolder = "environment_file";
        constexpr const char* kRadianceFolder = "radiance_image";
        constexpr StringView kSourceKey = "env cook fuzz seed";

        /// A valid sky of @p width x @p height with @p levels levels, every texel its own value (a shuffled level shows in a mutation's verdict)
        EnvironmentData MakeEnvironment(uint32_t width, uint32_t height, uint32_t levels) {
            EnvironmentData data;
            data.width = width;
            data.height = height;
            data.levelCount = levels;
            for (size_t i = 0; i < data.irradiance.size(); ++i) {
                data.irradiance[i] = {0.25f * static_cast<float>(i), -0.5f * static_cast<float>(i), 1.0f + static_cast<float>(i)};
            }
            const uint64_t halves = HdrImageTexelCount(width, height, levels) * kHdrImageComponents;
            for (uint64_t i = 0; i < halves; ++i) {
                data.texels.push_back(FloatToHalf(0.0625f * static_cast<float>(i % 97) + 0.03125f));
            }
            return data;
        }

        FuzzBytes EnvironmentBytes(const EnvironmentData& data, StringView key) {
            const Vector<uint8_t> bytes = WriteEnvironmentFile(data, key);
            return FuzzBytes(bytes.begin(), bytes.end());
        }

        FuzzBytes RadianceHeader(uint32_t width, uint32_t height) {
            return TextBytes(Format("#?RADIANCE\n# fuzz seed\nFORMAT=32-bit_rle_rgbe\n\n-Y {} +X {}\n", height, width));
        }

        /// The RGBE bytes of a pixel, distinct per x and y
        Array<uint8_t, 4> Pixel(uint32_t x, uint32_t y) {
            return {static_cast<uint8_t>(10 + x), static_cast<uint8_t>(20 + y), static_cast<uint8_t>(30 + x + y), static_cast<uint8_t>(128 + (x % 3))};
        }

        FuzzBytes FlatRadiance(uint32_t width, uint32_t height) {
            FuzzBytes file = RadianceHeader(width, height);
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    const Array<uint8_t, 4> pixel = Pixel(x, y);
                    file.insert(file.end(), pixel.begin(), pixel.end());
                }
            }
            return file;
        }

        /// Run-length rows (a width of 8 to 127): the red channel is one run, the other three are one literal each
        FuzzBytes RunLengthRadiance(uint32_t width, uint32_t height) {
            constexpr uint8_t kRunFlag = 128;
            FuzzBytes file = RadianceHeader(width, height);
            for (uint32_t y = 0; y < height; ++y) {
                file.insert(file.end(), {2, 2, static_cast<uint8_t>(width >> 8), static_cast<uint8_t>(width & 0xFF)});
                file.push_back(static_cast<uint8_t>(kRunFlag + width));
                file.push_back(static_cast<uint8_t>(40 + y));
                for (size_t channel = 1; channel < 4; ++channel) {
                    file.push_back(static_cast<uint8_t>(width));
                    for (uint32_t x = 0; x < width; ++x) {
                        file.push_back(Pixel(x, y)[channel]);
                    }
                }
            }
            return file;
        }

    }  // namespace

    void AddEnvironmentSeeds(Vector<FuzzSeedFile>& seeds) {
        seeds.push_back({kEnvironmentFolder, "sky-16x8-4-levels.env", EnvironmentBytes(MakeEnvironment(16, 8, 4), kSourceKey)});
        seeds.push_back({kEnvironmentFolder, "sky-2x1-one-level.env", EnvironmentBytes(MakeEnvironment(2, 1, 1), "")});

        seeds.push_back({kRadianceFolder, "flat-5x3.hdr", FlatRadiance(5, 3)});
        seeds.push_back({kRadianceFolder, "run-length-16x4.hdr", RunLengthRadiance(16, 4)});
    }

}  // namespace BECore::Fuzz
