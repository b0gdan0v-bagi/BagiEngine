#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/Gpu2DMaterialCases.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(StockSpriteMaterialTest, EveryShippedMaterialLoadsWithNoFindingAndDrawsASprite) {
        EngineEnvironment::EnsureCoreServices();
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        LogRecorder log;
        for (const StringView name : StockSpriteMaterial::kNames) {
            const StockSpriteMaterial::Loaded material(name);
            ASSERT_TRUE(material.Get()) << String(name).c_str();
            EXPECT_EQ(material.Get()->GetState(), ResourceState::Loaded) << String(name).c_str();
            EXPECT_TRUE(material.Get()->PrepareForSprite()) << String(name).c_str();
            EXPECT_EQ(material.Get()->GetShader().ToStringView(), name);
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"material"}) + log.Count(LogLevel::Warning, {"Material"}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Sprite"}), 0u);
    }

}  // namespace BECore::Tests
