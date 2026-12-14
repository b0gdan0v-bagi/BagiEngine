#include <BECore/Format/Format.h>
#include <BECore/Renderer/Shader/ShaderDiagnostics.h>
#include <BECore/Types/Types.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kDescriptor = "config/shaders/Tiny.shader";
        constexpr StringView kSource = "/game/config/shaders/Tiny.slang";

        /// A finding of the library: the descriptor, then the words of the compile around the tool's own output (`slangc` 2026.18)
        String CompileFinding(StringView output) {
            return Format("{}: VulkanSpirv Vertex stage of Tiny.slang: slangc exited with 255: {}", kDescriptor, output);
        }

        Vector<ShaderDiagnostic> Parse(StringView finding) {
            return ParseShaderDiagnostics(finding, kDescriptor);
        }

    }  // namespace

    TEST(ShaderDiagnosticsTest, AnErrorHasTheFileTheLineAndTheWordsUnderTheSource) {
        const String finding = CompileFinding(R"(error[E30015]: undefined identifier
 --> /game/config/shaders/Tiny.slang:3:15
  |
3 | float x = undefinedThing;
  |           ^^^^^^^^^^^^^^ undefined identifier 'undefinedThing'.
--')");

        EXPECT_EQ(Parse(finding), (Vector<ShaderDiagnostic>{{String(kSource), 3, 15, "undefined identifier 'undefinedThing'."}}));
    }

    TEST(ShaderDiagnosticsTest, TheLabelAddsToTheHeaderAndEveryErrorIsAnEntry) {
        const String finding = CompileFinding(R"(error[E20002]: syntax error
 --> /game/config/shaders/inc.slangh:2:19
  |
2 | return 1.0 +* ;
  |               ^ syntax error.
--'
error[E20001]: unexpected token
 --> /game/config/shaders/Tiny.slang:5:1
  |
5 | }
  | ^ unexpected '}', expected ';'
--')");

        const Vector<ShaderDiagnostic> diagnostics = Parse(finding);

        EXPECT_EQ(diagnostics, (Vector<ShaderDiagnostic>{{"/game/config/shaders/inc.slangh", 2, 19, "syntax error."}, {String(kSource), 5, 1, "unexpected token: unexpected '}', expected ';'"}}));
    }

    TEST(ShaderDiagnosticsTest, WarningsAndNotesAreLeftOutWithTheirPlaces) {
        const String finding = CompileFinding(R"(warning[E30081]: implicit conversion not recommended
 --> /game/config/shaders/Tiny.slang:3:13
  |
3 | int i = 1.5;
  |         ^^^ implicit conversion from 'float' to 'int' is not recommended
--'
error[E30201]: function 'f' already has a body
 --> /game/config/shaders/Tiny.slang:2:7
  |
2 | float f() { return 2; }
  |       ^ redeclared here
--'

note: see previous definition of 'f'
 --- /game/config/shaders/Tiny.slang:1:7
  |
1 | float f() { return 1; }
  |       -
--')");

        EXPECT_EQ(Parse(finding), (Vector<ShaderDiagnostic>{{String(kSource), 2, 7, "function 'f' already has a body: redeclared here"}}));
    }

    TEST(ShaderDiagnosticsTest, AnErrorWithNoPlaceIsTheDescriptors) {
        const String finding = CompileFinding(R"(error[E30015]: undefined identifier

note: did you mean 'none'?
--- :0:0
-'
error[E38000]: no function found matching entry point name 'nope'
 --> /game/config/shaders/Tiny.slang:3:1
  |
3 | struct FrameConstants { float4x4 projection; };
  | ^^^^^^ no function found matching entry point name 'nope'
--')");

        EXPECT_EQ(Parse(finding), (Vector<ShaderDiagnostic>{{String(kDescriptor), 0, 0, "undefined identifier"}, {String(kSource), 3, 1, "no function found matching entry point name 'nope'"}}));
    }

    TEST(ShaderDiagnosticsTest, AWindowsPathKeepsItsDrive) {
        const String finding = CompileFinding(R"(error[E30015]: undefined identifier
 --> C:\game\config\shaders\Tiny.slang:12:5
)");

        EXPECT_EQ(Parse(finding), (Vector<ShaderDiagnostic>{{R"(C:\game\config\shaders\Tiny.slang)", 12, 5, "undefined identifier"}}));
    }

    TEST(ShaderDiagnosticsTest, ADescriptorFindingKeepsItsLine) {
        EXPECT_EQ(Parse("config/shaders/Tiny.shader: parameters[0].x: Invalid number value 'abc' (line 3)"),
                  (Vector<ShaderDiagnostic>{{String(kDescriptor), 3, 0, "parameters[0].x: Invalid number value 'abc'"}}));
        EXPECT_EQ(Parse("config/shaders/Tiny.shader: the text is not XML"), (Vector<ShaderDiagnostic>{{String(kDescriptor), 0, 0, "the text is not XML"}}));
        EXPECT_EQ(Parse("config/shaders/Tiny.shader: the source 'Nothing.slang' is in no layer of config/shaders"),
                  (Vector<ShaderDiagnostic>{{String(kDescriptor), 0, 0, "the source 'Nothing.slang' is in no layer of config/shaders"}}));
    }

    TEST(ShaderDiagnosticsTest, AnyTextIsBoundedAndNeverEmptyHanded) {
        String flood;
        for (size_t i = 0; i < kMaxShaderDiagnostics * 2; ++i) {
            flood += "error: again\n --> a.slang:1:1\n";
        }
        EXPECT_EQ(Parse(flood).size(), kMaxShaderDiagnostics);

        String longLine("error: ");
        longLine.resize(longLine.size() + kMaxShaderDiagnosticChars * 3, 'x');
        EXPECT_EQ(At(Parse(longLine), 0).message.size(), kMaxShaderDiagnosticChars);

        // Cut in the middle of a place, numbers past 32 bits and nothing at all
        EXPECT_EQ(Parse("error: cut\n --> /game/a.slang:1"), (Vector<ShaderDiagnostic>{{String(kDescriptor), 0, 0, "cut"}}));
        EXPECT_EQ(Parse("error: big\n --> a.slang:99999999999:1\n  |\n  | ^ label"), (Vector<ShaderDiagnostic>{{String(kDescriptor), 0, 0, "big"}}));
        EXPECT_EQ(Parse("").size(), 1u);
        EXPECT_EQ(Parse(" (line ").size(), 1u);
        EXPECT_EQ(Parse("config/shaders/Tiny.shader: ").size(), 1u);
    }

}  // namespace BECore::Tests
