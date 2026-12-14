#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/Shader/ShaderToolRun.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <SDL3/SDL_platform_defines.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(ShaderToolVersionTest, ASlangcBelowTheMinimumIsRefusedAndTheRefusalSaysWhatToDo) {
        for (const StringView version : {StringView("2026.1-52-gc8ddf20bb"), StringView("2026.16.9"), StringView("v2025.24")}) {
            SCOPED_TRACE(String(version).c_str());
            const String problem = ShaderToolRun::FindSlangcVersionProblem("/sdk/bin/slangc", version);
            EXPECT_NE(problem.find(String(version)), String::npos) << problem.c_str();
            EXPECT_NE(problem.find("/sdk/bin/slangc"), String::npos) << problem.c_str();
            EXPECT_NE(problem.find("2026.17"), String::npos) << problem.c_str();
            EXPECT_NE(problem.find(String(ShaderToolRun::kMinSlangcVulkanSdk)), String::npos) << problem.c_str();
        }
        const String fromPath = ShaderToolRun::FindSlangcVersionProblem("slangc", "2026.1");
        EXPECT_NE(fromPath.find("on PATH"), String::npos) << fromPath.c_str();
    }

    TEST(ShaderToolVersionTest, TheMinimumAndNewerAndAnUnreadableVersionPass) {
        for (const StringView version :
             {StringView("2026.17"), StringView("2026.17-25-gc7954ebd1"), StringView("2026.18.3-2-g49110474e"), StringView("2027.1"), StringView("unknown"), StringView("")}) {
            const String problem = ShaderToolRun::FindSlangcVersionProblem("slangc", version);
            EXPECT_TRUE(problem.empty()) << problem.c_str();
        }
    }

    TEST(ShaderToolVersionTest, TheEnvironmentCheckAsksTheSlangcItIsGiven) {
#if defined(SDL_PLATFORM_WINDOWS)
        GTEST_SKIP() << "the stand-in slangc is a shell script";
#else
        const TestTempFolder folder("ShaderToolVersion");
        const String slangc = folder.Write("slangc", "#!/bin/sh\necho 2026.1-52-gc8ddf20bb\n");
        const StringView chmod[] = {"chmod", "+x", slangc};
        ASSERT_EQ(Require(RunTool(chmod)).exitCode, 0);

        ShaderCompileEnvironment environment;
        environment.tools.slangc = slangc;
        environment.forms = {ShaderForm::VulkanSpirv};
        environment.workFolder = folder.PathOf("work");

        const String problem = CheckShaderCompileEnvironment(environment);
        EXPECT_NE(problem.find("2026.1-52-gc8ddf20bb"), String::npos) << problem.c_str();
        EXPECT_NE(problem.find(slangc), String::npos) << problem.c_str();
#endif
    }

}  // namespace BECore::Tests
