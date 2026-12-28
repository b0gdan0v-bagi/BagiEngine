// The adapters of the outside-write suite for the documents made of config files and the manifest of a project.

#include <BECore/ContentRootConfigTest.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/FieldHelpTest.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/OutsideWriteCases.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigDocumentAccess.h>
#include <Widgets/ConfigEditor/ConfigDocumentSource.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/SceneEditor/FieldHelpPanelModel.h>

namespace BECore::Tests {

    namespace {

        /// @p text with its one @p from replaced by @p to
        String Replaced(String text, StringView from, StringView to) {
            const size_t found = text.find(from.data(), 0, from.size());
            if (found == String::npos) {
                ADD_FAILURE() << "no '" << String(from).c_str() << "' in the text";
                return text;
            }
            text.replace(found, from.size(), to.data(), to.size());
            return text;
        }

        const PoolString kAudioConfig = "AudioConfig"_intern;
        constexpr StringView kAudioText = R"(<root voices="16">
  <master volume="1" muted="false" />
  <sfx volume="1" muted="false" />
  <music volume="1" muted="false" />
  <ui volume="1" muted="false" />
</root>
)";

        /// The person's way: the Config Editor's selected config, `config.save`, and the notice on the session
        class ReflectedConfigCase final : public OutsideWriteDocument {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                _file = folder / "config" / "AudioConfig.xml";
                WriteFile(_file, kAudioText);
                WriteFile(folder / "config" / "OtherConfig.xml", R"(<root value="1"/>)");
                _configs.files.AddContentRoot(folder);
                _configs.Start();
                _model = New<ConfigEditorPanelModel>();
                _model->Initialize();
                _model->UseConfigManager(&_configs.manager);
                _model->SelectConfig(kAudioConfig);
                ASSERT_NE(_model->GetDocument(), nullptr);
            }

            void Edit() override {
                const std::expected<void, ControlError> written = WriteConfigValue(Session(), "music.volume", PropertyValue(std::in_place_type<double>, 0.25));
                EXPECT_TRUE(written.has_value()) << written.error().message.c_str();
            }

            [[nodiscard]] bool Save() override {
                const size_t before = _toasts.GetCount();
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kConfigSave).ToStringView(), {}));
                return _toasts.GetCount() == before;
            }

            [[nodiscard]] bool IsUnsaved() override {
                return Session().HasUnsavedEdits();
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return Replaced(String(kAudioText), R"(<sfx volume="1")", R"(<sfx volume="0.375")");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(<music volume="0.25")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(<sfx volume="0.375")";
            }

            void Announce() override {
                _configs.Announce(_file);
            }

            [[nodiscard]] bool ToldOfDrop() override {
                return Session().ShowsChangedOnDiskNotice();
            }

            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                const std::expected<PropertyValue, ControlError> value = ReadConfigValue(Session(), "music.volume");
                EXPECT_TRUE(value.has_value()) << value.error().message.c_str();
                return value == PropertyValue(std::in_place_type<double>, 0.25);
            }

            // The Reload button asks first when edits wait, and the answer drops them
            void Discard() override {
                Run(EditorCommandIds::kConfigEditorReload);
                Run(EditorCommandIds::kConfigEditorReloadDiscard);
            }

            void SwitchAndBack() override {
                _model->SelectConfig("OtherConfig"_intern);
                _model->SelectConfig(kAudioConfig);
            }

            [[nodiscard]] bool Undo() override {
                return Session().Undo([](StringView) {}) == EditResult::Applied;
            }

            [[nodiscard]] bool Redo() override {
                return Session().Redo([](StringView) {}) == EditResult::Applied;
            }

        private:
            void Run(PoolString command) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), {}));
            }

            // The selected session stays for as long as the config is selected, a change of the file included
            [[nodiscard]] ConfigDocumentSession& Session() {
                return *_model->GetStore().GetSelected();
            }

            WatchedConfigs _configs;
            IntrusivePtr<ConfigEditorPanelModel> _model;
            ErrorToasts _toasts;
            Path _file;
        };

        constexpr StringView kShapedText = R"(<?xml version="1.0"?>
<TextConfig defaultFamily="Start" pageSize="1024">
  <families>
    <family name="Start">
      <face weight="400" path="start.ttf" />
    </family>
  </families>
  <preload>
    <range name="Basic" from="32" to="126" />
  </preload>
</TextConfig>
)";

        class ShapedConfigCase final : public ContentDocumentCase {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                _file = folder / "config" / "TextConfig.xml";
                WriteFile(_file, kShapedText);
                _files.AddContentRoot(folder);
                _files.Initialize();
                _source = MakeUnique<XmlShapeDocumentSource>(_files, _registry);
                Take(_source->Open("config/TextConfig.xml"));
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return Replaced(String(kShapedText), R"(name="Basic")", R"(name="ByOther")");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(path="editA.ttf")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(name="ByOther")";
            }

            // The document reads its file at every operation, so a client's read is how it learns
            void Announce() override {
                ContentAddress address;
                address.path = String(EditPath());
                static_cast<void>(_document->Get(address));
            }

        protected:
            [[nodiscard]] StringView EditPath() const override {
                return "families[0].faces[0].path";
            }

            [[nodiscard]] StringView EditValue() const override {
                return "editA.ttf";
            }

        private:
            FileSystem _files;
            XmlShapeRegistry _registry;
            UniquePtr<XmlShapeDocumentSource> _source;
            Path _file;
        };

        // The object of the `sim` part is what the Config Editor edits; the `view` part is somebody else's
        constexpr StringView kGemText = R"(<asset>
  <sim>
    <CfgRootGem id="1" label="start" />
  </sim>
  <view>
    <note text="start" />
  </view>
</asset>
)";
        constexpr StringView kGemPath = "assets/content/gems/ruby.asset.xml";

        class ContentRootCase final : public ContentDocumentCase {
        public:
            ContentRootCase() {
                ContentRoot root;
                root.name = "outside";
                root.mount = "assets";
                root.folder = "content";
                root.types.push_back(ContentRootFolderOf<RootConfigTestData::CfgRootGem>("gems"));
                _roots.Register(root);
            }

            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                _file = folder / kGemPath;
                MakeDirectory(folder / "config");
                WriteFile(_file, kGemText);
                _configs.files.AddContentRoot(folder);
                _configs.Start(&_roots);
                _store.Initialize();
                _store.UseConfigManager(&_configs.manager);
                Take(_source.Open(kGemPath));
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return Replaced(String(kGemText), R"(<note text="start")", R"(<note text="ByOther")");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(label="editA")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(text="ByOther")";
            }

            void Announce() override {
                _configs.Announce(_file);
            }

        protected:
            [[nodiscard]] StringView EditPath() const override {
                return "label";
            }

            [[nodiscard]] StringView EditValue() const override {
                return "editA";
            }

        private:
            WatchedConfigs _configs;
            ContentRootRegistry _roots;
            ConfigDocumentStore _store{ConfigTypeRegistries{ContentCookRegistry::GetInstance(), _roots, EditableConfigRegistry::GetInstance()}};
            ConfigDocumentSource _source{_store};
            Path _file;
        };

        // Versions that differ from this program's, so that the stamp has something to write
        constexpr StringView kManifest = R"(<?xml version="1.0"?>
<project name="Sample" startScene="Menu" engineVersion="0.0.1" contentVersion="1" />
)";

        class ProjectManifestCase final : public ContentDocumentCase {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                _project = folder / "project";
                const Path lower = folder / "engine";
                MakeDirectory(lower / "config");
                MakeDirectory(lower / "assets");
                WriteFile(File(), kManifest);
                _files.AddContentRoot(lower);
                ASSERT_TRUE(_files.SetProjectFolder(_project));
                _files.Initialize();
                _source = MakeUnique<XmlShapeDocumentSource>(_files, _registry);
                Take(_source->Open("project.xml"));
            }

            [[nodiscard]] Path File() const override {
                return _project / "project.xml";
            }

            [[nodiscard]] String OtherText() const override {
                return Replaced(String(kManifest), R"(startScene="Menu")", R"(startScene="ByOther")");
            }

            [[nodiscard]] bool HasStamp() const override {
                return true;
            }

            // What a save of any other file of the project does to the manifest
            void WriteStamp() override {
                const std::expected<void, String> stamped = StampProjectManifest(_project);
                EXPECT_TRUE(stamped.has_value()) << stamped.error().c_str();
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(description="editA")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite write) const override {
                return write == OutsideWrite::EngineStamp ? StringView(_stampMark) : StringView(R"(startScene="ByOther")");
            }

            void Announce() override {
                ContentAddress address;
                address.path = String(EditPath());
                static_cast<void>(_document->Get(address));
            }

        protected:
            [[nodiscard]] StringView EditPath() const override {
                return "description";
            }

            [[nodiscard]] StringView EditValue() const override {
                return "editA";
            }

        private:
            FileSystem _files;
            XmlShapeRegistry _registry;
            UniquePtr<XmlShapeDocumentSource> _source;
            Path _project;
            String _stampMark = Format("engineVersion=\"{}\"", kEngineVersion);
        };

        constexpr StringView kHelpFile = "AppFieldHelpConfig.xml";
        constexpr StringView kEditedField = "count";

        String HelpEntry(StringView field, StringView text) {
            return Format("<item component=\"{}\" field=\"{}\" text=\"{}\"/>", HelpProbeComponent::GetStaticTypeName(), field, text);
        }

        String HelpText(StringView titleText) {
            return Format("<root><entries>{}{}</entries></root>\n", HelpEntry(kEditedField, "start"), HelpEntry("title", titleText));
        }

        /// The person's way: the Field Help panel; the other writer changes the entry of another field
        class FieldHelpCase final : public OutsideWriteDocument {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                const Path game = folder / "game";
                _file = game / "config" / kHelpFile;
                MakeDirectory(folder / "engine" / "config");
                WriteFile(_file, HelpText("start title"));
                _configs.files.AddContentRoot(folder / "engine");
                _configs.files.AddContentRoot(game);
                _configs.Start();
                _model = New<FieldHelpPanelModel>();
                _model->SetFileSystem(_configs.files);
                _model->Initialize();
                _model->Update();
                const Vector<String>& classes = _model->GetView().classes;
                const auto* const probe = eastl::find(classes.begin(), classes.end(), String(HelpProbeComponent::GetStaticTypeName()));
                ASSERT_NE(probe, classes.end());
                _model->GetView().classIndex = static_cast<int32_t>(probe - classes.begin());
                _model->Update();
            }

            void Edit() override {
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kFieldHelpSelect).ToStringView(), kEditedField));
                _model->GetView().description = "editA";
                _model->Update();
            }

            [[nodiscard]] bool Save() override {
                const size_t before = _toasts.GetCount();
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kFieldHelpSave).ToStringView(), {}));
                return _toasts.GetCount() == before;
            }

            [[nodiscard]] bool IsUnsaved() override {
                return _model->GetView().dirty;
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return HelpText("ByOther");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(text="editA")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(text="ByOther")";
            }

            void Announce() override {
                _configs.Announce(_file);
                _model->Update();
            }

            // The panel never drops an edit: it merges, or refuses the save
            [[nodiscard]] bool ToldOfDrop() override {
                return false;
            }

            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                return _model->GetView().description == "editA";
            }

            void Discard() override {
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kFieldHelpRevert).ToStringView(), {}));
                _model->Update();
            }

            void SwitchAndBack() override {
                for (const StringView field : {StringView("title"), kEditedField}) {
                    EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kFieldHelpSelect).ToStringView(), field));
                    _model->Update();
                }
            }

        private:
            WatchedConfigs _configs;
            IntrusivePtr<FieldHelpPanelModel> _model;
            ErrorToasts _toasts;
            Path _file;
        };

    }  // namespace

    UniquePtr<OutsideWriteDocument> MakeReflectedConfigCase() {
        return MakeUnique<ReflectedConfigCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeShapedConfigCase() {
        return MakeUnique<ShapedConfigCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeContentRootCase() {
        return MakeUnique<ContentRootCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeProjectManifestCase() {
        return MakeUnique<ProjectManifestCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeFieldHelpCase() {
        return MakeUnique<FieldHelpCase>();
    }

}  // namespace BECore::Tests
