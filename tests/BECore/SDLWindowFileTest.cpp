// The window config as a document (CoreSDL/SDLWindowFile): the shipped file opens as the mirror, an edit changes the values it names and the window's own reader reads the result.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/ShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLWindowConfig.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kOpen = R"({"path":"config/SDLWindowConfig.xml"})";
        constexpr StringView kSave = R"({"document":"config:SDLWindowConfig"})";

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

    /// A real panel model over the shipped window config copied into a temporary content root
    class SDLWindowFileTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("sdl_window_file");
            MakeEmptyDirectory(_base);
            _shipped = ReadShippedConfig("SDLWindowConfig.xml");
            WriteFile(_base / "config" / "SDLWindowConfig.xml", _shipped);
            MakeDirectory(_base / "assets");
            _fileSystem.AddContentRoot(_base);
            _fileSystem.Initialize();
            _manager.Initialize();
            _model = New<ConfigEditorPanelModel>();
            _model->Initialize();
            _model->UseConfigManager(&_manager);
            _model->Update();
            _sourceHandle = _documents.Add(_model->GetDocumentSource());
            _panelHandle = _panels.Add([this](Vector<EditorDocumentState>& out) { _model->AppendDocuments(out); });
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            _client = _service.OpenLocalClient("tool");
        }

        void TearDown() override {
            _sourceHandle.Reset();
            _panelHandle.Reset();
            _model.Reset();
            RemoveDirectory(_base);
        }

        ControlReply Call(StringView method, StringView params = {}) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
            _service.Drain();
            return reply;
        }

        String Get(StringView path) {
            const ControlReply reply = Call("doc_get", Format(R"({{"document":"config:SDLWindowConfig","path":"{}"}})", path));
            return reply.IsOk() ? RawOf(reply.Result(), "value") : reply.ErrorCode();
        }

        ControlReply Set(StringView path, StringView value) {
            return Call("doc_set", Format(R"({{"document":"config:SDLWindowConfig","path":"{}","value":{}}})", path, value));
        }

        Path File() const {
            return _base / "config" / "SDLWindowConfig.xml";
        }

        Path _base;
        String _shipped;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        IntrusivePtr<ConfigEditorPanelModel> _model;
        ContentDocuments _documents;
        ContentDocumentsHandle _sourceHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _panelHandle;
        ControlService _service;
        IntrusivePtr<ControlClient> _client;
    };

    TEST_F(SDLWindowFileTest, TheShippedFileOpensAsTheMirrorAndSavesUnchanged) {
        const ControlReply opened = Call("doc_open", kOpen);
        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();

        EXPECT_EQ(Get("window.width"), "1920") << "a number, not a text";
        EXPECT_EQ(Get("window.height"), "1080");
        ASSERT_TRUE(Call("doc_save", kSave).IsOk());
        EXPECT_EQ(ReadFile(File()), _shipped);
    }

    TEST_F(SDLWindowFileTest, ASetOfTheSizeTheTitleAndTheFlagsChangesTheirAttributesAndTheWindowReadsThem) {
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_TRUE(Set("window.width", "1280").IsOk());
        ASSERT_TRUE(Call("doc_save", kSave).IsOk());
        // The element is a field written whole, so its attributes are rewritten; what the window reads of it is the shipped values but the width
        const SDLWindowConfig shipped = ReadAsTheWindowDoes(_shipped);
        const SDLWindowConfig widened = ReadAsTheWindowDoes(ReadFile(File()));
        EXPECT_EQ(widened._width, 1280);
        EXPECT_EQ(widened._height, shipped._height);
        EXPECT_EQ(widened._windowFlags, shipped._windowFlags);
        EXPECT_EQ(widened._title, shipped._title);

        ASSERT_TRUE(Set("window.title", R"("Sparks")").IsOk());
        ASSERT_TRUE(Set("window.windowFlags", R"("SDL_WINDOW_RESIZABLE|SDL_WINDOW_VULKAN")").IsOk());
        ASSERT_TRUE(Call("doc_save", kSave).IsOk());

        const String saved = ReadFile(File());
        const SDLWindowConfig config = ReadAsTheWindowDoes(saved);
        EXPECT_EQ(config._width, 1280);
        EXPECT_EQ(config._height, 1080);
        EXPECT_EQ(config._title, "Sparks");
        EXPECT_EQ(config._windowFlags, "SDL_WINDOW_RESIZABLE|SDL_WINDOW_VULKAN");
        EXPECT_NE(saved.find("<root>"), String::npos) << "the document element stays";

        ASSERT_TRUE(Set("window.title", R"("")").IsOk());
        ASSERT_TRUE(Call("doc_save", kSave).IsOk());
        EXPECT_EQ(ReadAsTheWindowDoes(ReadFile(File()))._title, "") << "an empty title is the default: the window composes one";
    }

    TEST_F(SDLWindowFileTest, APutOfTheWindowReplacesItAndAKeyLeftOutIsTheDefault) {
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());

        const ControlReply put = Call("doc_put", R"({"document":"config:SDLWindowConfig","path":"window","value":{"width":640,"height":480}})");
        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        ASSERT_TRUE(Call("doc_save", kSave).IsOk());

        const SDLWindowConfig config = ReadAsTheWindowDoes(ReadFile(File()));
        EXPECT_EQ(config._width, 640);
        EXPECT_EQ(config._height, 480);
        EXPECT_EQ(config._windowFlags, "");
    }

}  // namespace BECore::Tests
