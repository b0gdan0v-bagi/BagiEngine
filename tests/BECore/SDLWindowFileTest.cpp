// The window config as a document (CoreSDL/SDLWindowFile): the shipped file opens as the mirror, an edit changes the values it names and the window's own reader reads the result.

#include <BECore/ConfigDocumentClient.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/Printers.h>
#include <Common/ShippedConfig.h>
#include <CoreSDL/SDLWindowConfig.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFile = "SDLWindowConfig.xml";
        constexpr StringView kDocument = "config:SDLWindowConfig";

        /// What `SDLMainWindow` does with the file: the `<window>` element read by `SDLWindowConfig::Deserialize`
        SDLWindowConfig ReadAsTheWindowDoes(StringView xml) {
            SDLWindowConfig config;
            XmlDeserializer reader;
            EXPECT_TRUE(reader.LoadFromString(xml));
            if (reader.BeginObject("window")) {
                config.Deserialize(reader);
                reader.EndObject();
            } else {
                ADD_FAILURE() << "no <window> element";
            }
            return config;
        }

    }  // namespace

    /// The shipped window config copied into the temporary content root
    class SDLWindowFileTest : public ConfigDocumentClientTest {
    protected:
        void SetUp() override {
            ConfigDocumentClientTest::SetUp();
            _shipped = ReadShippedConfig(kFile);
            WriteConfig(kFile, _shipped);
            Start();
            ASSERT_NO_FATAL_FAILURE(Open(kFile));
        }

        String _shipped;
    };

    TEST_F(SDLWindowFileTest, TheShippedFileOpensAsTheMirrorAndSavesUnchanged) {
        EXPECT_EQ(Get(kDocument, "window.width"), "1920") << "a number, not a text";
        EXPECT_EQ(Get(kDocument, "window.height"), "1080");
        ASSERT_TRUE(Save(kDocument).IsOk());
        EXPECT_EQ(ReadFile(File(kFile)), _shipped);
    }

    TEST_F(SDLWindowFileTest, ASetOfTheSizeTheTitleAndTheFlagsChangesTheirAttributesAndTheWindowReadsThem) {
        ASSERT_TRUE(Set(kDocument, "window.width", "1280").IsOk());
        ASSERT_TRUE(Save(kDocument).IsOk());
        // The element is a field written whole, so its attributes are rewritten; what the window reads of it is the shipped values but the width
        const SDLWindowConfig shipped = ReadAsTheWindowDoes(_shipped);
        const SDLWindowConfig widened = ReadAsTheWindowDoes(ReadFile(File(kFile)));
        EXPECT_EQ(widened._width, 1280);
        EXPECT_EQ(widened._height, shipped._height);
        EXPECT_EQ(widened._windowFlags, shipped._windowFlags);
        EXPECT_EQ(widened._title, shipped._title);

        ASSERT_TRUE(Set(kDocument, "window.title", R"("Sparks")").IsOk());
        ASSERT_TRUE(Set(kDocument, "window.windowFlags", R"("SDL_WINDOW_RESIZABLE|SDL_WINDOW_VULKAN")").IsOk());
        ASSERT_TRUE(Save(kDocument).IsOk());

        const String saved = ReadFile(File(kFile));
        const SDLWindowConfig config = ReadAsTheWindowDoes(saved);
        EXPECT_EQ(config._width, 1280);
        EXPECT_EQ(config._height, 1080);
        EXPECT_EQ(config._title, "Sparks");
        EXPECT_EQ(config._windowFlags, "SDL_WINDOW_RESIZABLE|SDL_WINDOW_VULKAN");
        EXPECT_NE(saved.find("<root>"), String::npos) << "the document element stays";

        ASSERT_TRUE(Set(kDocument, "window.title", R"("")").IsOk());
        ASSERT_TRUE(Save(kDocument).IsOk());
        EXPECT_EQ(ReadAsTheWindowDoes(ReadFile(File(kFile)))._title, "") << "an empty title is the default: the window composes one";
    }

    TEST_F(SDLWindowFileTest, APutOfTheWindowReplacesItAndAKeyLeftOutIsTheDefault) {
        const ControlReply put = Call("doc_put", R"({"document":"config:SDLWindowConfig","path":"window","value":{"width":640,"height":480}})");
        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        ASSERT_TRUE(Save(kDocument).IsOk());

        const SDLWindowConfig config = ReadAsTheWindowDoes(ReadFile(File(kFile)));
        EXPECT_EQ(config._width, 640);
        EXPECT_EQ(config._height, 480);
        EXPECT_EQ(config._windowFlags, "");
    }

}  // namespace BECore::Tests
