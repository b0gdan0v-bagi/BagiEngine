// `<exe> --make-model-lods=`: the arguments, the file it writes and what the check then says of it

#include <BECore/File/File.h>
#include <BECore/Model/ModelLodCommand.h>
#include <Common/GlbBuilder.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>
#include <initializer_list>

namespace BECore::Tests {

    namespace {

        std::expected<Optional<ModelLodRequest>, String> Parse(std::initializer_list<const char*> arguments) {
            Vector<String> list;
            for (const char* argument : arguments) {
                list.emplace_back(argument);
            }
            return ParseModelLodArguments(list);
        }

        String WriteModel(const TestTempFolder& folder, const Vector<uint8_t>& bytes) {
            return folder.Write("model.glb", String(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

    }  // namespace

    TEST(ModelLodCommandTest, TheFlagsAreReadIntoARequestAndOtherArgumentsAreLeft) {
        const auto none = Parse({"--control", "--check-model=a.glb"});
        ASSERT_TRUE(none.has_value());
        EXPECT_FALSE(none->has_value());

        const auto full = Parse({"--headless", "--make-model-lods=a=1.glb", "--model-lods-out=b.glb", "--model-lods-levels=3", "--model-lods-ratios=0.5,0.25", "--model-lods-screens=0.3,0.1,0"});
        ASSERT_TRUE(full.has_value() && full->has_value());
        const ModelLodRequest& request = **full;
        EXPECT_EQ(request.input, "a=1.glb");
        EXPECT_EQ(request.output, "b.glb");
        EXPECT_EQ(request.settings.levels, 3u);
        EXPECT_EQ(request.settings.ratios, (Vector<float>{0.5f, 0.25f}));
        EXPECT_EQ(request.settings.screenSizes, (Vector<float>{0.3f, 0.1f, 0.0f}));
        EXPECT_FALSE(request.settings.replace);

        const auto replacing = Parse({"--make-model-lods=a.glb", "--model-lods-replace", "--model-lods-out=b.glb"});
        ASSERT_TRUE(replacing.has_value() && replacing->has_value());
        EXPECT_TRUE((*replacing)->settings.replace);
    }

    TEST(ModelLodCommandTest, ArgumentsThatCannotBeMeantAreRefused) {
        const char* const in = "--make-model-lods=a.glb";
        const char* const out = "--model-lods-out=b.glb";
        for (const auto& parsed : {Parse({in}), Parse({out}), Parse({"--make-model-lods", out}), Parse({in, "--model-lods-out="}), Parse({in, out, out}), Parse({in, out, "--model-lods-levels=two"}),
                                   Parse({in, out, "--model-lods-ratios=0.5,"}), Parse({in, out, "--model-lods-screens=a"}), Parse({in, out, "--model-lods-ratio=0.5"}),
                                   Parse({in, out, "--model-lods-replace=1"}), Parse({in, out, "--model-lods-replace", "--model-lods-replace"})}) {
            ASSERT_FALSE(parsed.has_value());
            EXPECT_FALSE(parsed.error().empty());
        }
    }

    TEST(ModelLodCommandTest, AFileWrittenOverItsSourceHasTheLevelsTheAnswerAndTheCheckSay) {
        const TestTempFolder folder("ModelLod");
        const String path = WriteModel(folder, MakeGridGlb());

        const auto made = MakeModelLodsFile({path, path, {}});
        ASSERT_TRUE(made.has_value()) << made.error().c_str();
        EXPECT_EQ(made->exitCode, 0) << made->json.c_str();
        EXPECT_EQ(made->json.find('\n'), String::npos);

        const auto checked = CheckModelFile(path);
        ASSERT_TRUE(checked.has_value()) << checked.error().c_str();
        for (const String* json : {&made->json, &checked->json}) {
            const JsonDoc doc(*json);
            EXPECT_EQ(Require(Require(doc.Root().Find("ok")).AsBool()), true) << json->c_str();
            const JsonView levels = Require(doc.Root().Find("levels"));
            ASSERT_EQ(levels.Size(), 3u) << json->c_str();
            Vector<JsonView> items;
            for (const JsonView item : levels.Items()) {
                items.push_back(item);
            }
            const auto number = [&items](size_t level, StringView key) { return Require(Require(items[level].Find(key)).AsDouble()); };
            EXPECT_EQ(number(0, "triangles"), 128);
            EXPECT_LT(number(1, "triangles"), number(0, "triangles"));
            EXPECT_LT(number(2, "triangles"), number(1, "triangles"));
            EXPECT_EQ(number(0, "screenSize"), 0.25);
            EXPECT_EQ(number(2, "screenSize"), 0.0);
        }
    }

    TEST(ModelLodCommandTest, ARefusalWritesNothingAndAFileThatCannotBeReadHasNoVerdict) {
        const TestTempFolder folder("ModelLod");
        const String path = WriteModel(folder, MakeGridGlb());
        const String output = folder.PathOf("out.glb");
        ModelLodSettings ascending;
        ascending.ratios = {0.2f, 0.5f};

        const auto refused = MakeModelLodsFile({path, output, ascending});
        ASSERT_TRUE(refused.has_value()) << refused.error().c_str();
        EXPECT_EQ(refused->exitCode, kModelLodExitRefused);
        const JsonDoc doc(refused->json);
        EXPECT_EQ(Require(Require(doc.Root().Find("ok")).AsBool()), false) << refused->json.c_str();
        EXPECT_TRUE(doc.Root().Find("error").has_value()) << refused->json.c_str();
        EXPECT_FALSE(BECore::ReadFileBytes(StringView(output)).has_value());

        EXPECT_FALSE(MakeModelLodsFile({folder.PathOf("missing.glb"), output, {}}).has_value());
        EXPECT_FALSE(BECore::ReadFileBytes(StringView(output)).has_value());
    }

}  // namespace BECore::Tests
