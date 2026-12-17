#pragma once

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /**
     * @brief A client of the `doc_*` methods over a real Config Editor model on a content root in a temporary folder
     *
     * A test writes the configs it needs with `WriteConfig`, then calls `Start()`; the fixture of a suite derives from this and only names the suite.
     * `ConfigDocumentControlTest` keeps its own, larger one.
     */
    class ConfigDocumentClientTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("cfg_doc_client");
            MakeEmptyDirectory(_base);
            MakeDirectory(_base / "assets");
        }

        void TearDown() override {
            _sourceHandle.Reset();
            _panelHandle.Reset();
            _model.Reset();
            RemoveDirectory(_base);
        }

        void WriteConfig(StringView fileName, StringView text) {
            WriteFile(_base / "config" / fileName, text);
        }

        void Start() {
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
            RegisterContentValidateControl(_service,
                                           {[] { return nullptr; }, [this] { return &_manager; }, [] { return nullptr; }, [] { return std::nullopt; }, &_documents, &_panels, [] { return true; }});
            RegisterSceneUndoControl(_service, [] { return nullptr; }, _history, {&_documents, &_panels, [] { return true; }});
            _client = _service.OpenLocalClient("tool");
        }

        ControlReply Call(StringView method, StringView params = {}) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
            _service.Drain();
            return reply;
        }

        /// `doc_open` of `config/<fileName>`, the reply failing the test when it is a refusal
        void Open(StringView fileName) {
            const ControlReply opened = Call("doc_open", Format(R"({{"path":"config/{}"}})", fileName));
            ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();
        }

        /// `value` of `doc_get` as it stands in the answer, or the code of the refusal
        String Get(StringView document, StringView path) {
            const ControlReply reply = Call("doc_get", Format(R"({{"document":"{}","path":"{}"}})", document, path));
            return reply.IsOk() ? RawOf(reply.Result(), "value") : reply.ErrorCode();
        }

        ControlReply Set(StringView document, StringView path, StringView value) {
            return Call("doc_set", Format(R"({{"document":"{}","path":"{}","value":{}}})", document, path, value));
        }

        ControlReply Save(StringView document) {
            return Call("doc_save", Format(R"({{"document":"{}"}})", document));
        }

        [[nodiscard]] Path File(StringView fileName) const {
            return _base / "config" / fileName;
        }

        Path _base;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        IntrusivePtr<ConfigEditorPanelModel> _model;
        ContentDocuments _documents;
        ContentDocumentsHandle _sourceHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _panelHandle;
        SceneEditHistory _history;
        ControlService _service;
        IntrusivePtr<ControlClient> _client;
    };

}  // namespace BECore::Tests
