// The adapters of the outside-write suite for scenes, node files, screens, materials and the documents of an app.

#include <BECore/Config/ConfigNames.h>
#include <BECore/OutsideWriteCases.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/SceneEditorFileHarness.h>
#include <BECore/TestAppDocument.h>
#include <BECore/UI/UIFileDocument.h>
#include <Common/ScopedContentMount.h>
#include <Common/TestFiles.h>
#include <Widgets/AppDocuments/AppDocuments.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kOutsideNode = R"(<node name="Outside"/>)";
        constexpr StringView kElsewhereNode = R"(<node name="Elsewhere"/>)";

        /// The person's way: a node added in the Scene Editor and `scene.save`
        class SceneCase final : public OutsideWriteDocument, private SceneEditorFileHarness {
        public:
            /// @p sameScene: whether the other writer changes the edited scene too, else only the other one
            explicit SceneCase(bool sameScene) : _sameScene(sameScene) {}

            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Scene;
            }

            void Open(const Path& folder) override {
                _file = folder / "config" / "SceneConfig.xml";
                WriteFile(_file, TwoSceneText({}, {}));
                Start(folder / "config");
            }

            // The step the hierarchy's Add makes, which undo takes back
            void Edit() override {
                EXPECT_TRUE(CoreManager::GetSceneEditHistory().AddNode(GetScene("Main"_intern), "Mine"_intern));
                _editor->Update();
            }

            [[nodiscard]] bool Save() override {
                const size_t before = _toasts.Count(ToastLevel::Error);
                Run(EditorCommandIds::kSceneSave);
                return _toasts.Count(ToastLevel::Error) == before;
            }

            [[nodiscard]] bool IsUnsaved() override {
                return _editor->GetInspected().dirty;
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return TwoSceneText(_sameScene ? kOutsideNode : StringView(), kElsewhereNode);
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(name="Mine")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return _sameScene ? R"(name="Outside")" : R"(name="Elsewhere")";
            }

            // What the file watch does with a changed file, and the editor's next frame
            void Announce() override {
                static_cast<void>(CoreManager::GetConfigManager().ReloadConfig(ConfigNames::scene));
                _editor->Update();
            }

            // The widget never drops an edit: it keeps a scene with edits and refuses the save
            [[nodiscard]] bool ToldOfDrop() override {
                return false;
            }

            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                return Has("Main"_intern, "Mine");
            }

            void Discard() override {
                Run(EditorCommandIds::kSceneEditorReloadFromDisk);
            }

            void SwitchAndBack() override {
                for (const PoolString scene : {PoolString("Other"_intern), PoolString("Main"_intern)}) {
                    _scenes->SetActiveScene(scene);
                    _editor->Update();
                }
            }

            [[nodiscard]] bool Undo() override {
                const bool before = Has("Main"_intern, "Mine");
                Run(EditorCommandIds::kEditUndo);
                return before && !Has("Main"_intern, "Mine");
            }

            [[nodiscard]] bool Redo() override {
                const bool before = Has("Main"_intern, "Mine");
                Run(EditorCommandIds::kEditRedo);
                return !before && Has("Main"_intern, "Mine");
            }

        private:
            bool _sameScene;
            ToastRecorder _toasts;
            Path _file;
        };

        constexpr StringView kNodeText = R"(<node name="Box" contentVersion="{}">
  <components>
    <component type="TransformComponent" x="10" y="20" />
  </components>
  <children>
    <node name="Lid">
      <components>
        <component type="TransformComponent" x="1" />
      </components>
    </node>
  </children>
</node>
)";

        class NodeFileCase final : public ContentDocumentCase {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::NodeFile;
            }

            void Open(const Path& folder) override {
                _file = folder / "root" / "config" / "nodes" / "Box.xml";
                WriteFile(_file, Text("1"));
                _files.AddContentRoot(folder / "root");
                _files.Initialize();
                _node = MakeUnique<NodeFileDocument>(_files, "nodes/Box"_intern);
                _document = _node.get();
                ASSERT_TRUE(_node->Refresh().has_value());
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return Text("7");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(y="55")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(x="7")";
            }

            void Announce() override {
                static_cast<void>(_node->Refresh());
            }

        protected:
            // Written as an integer, read as the number the component holds
            [[nodiscard]] bool IsEdited(const PropertyValue& value) const override {
                const double* const number = std::get_if<double>(&value);
                return number != nullptr && *number == 55.0;
            }

            [[nodiscard]] StringView EditPath() const override {
                return "y";
            }

            [[nodiscard]] ContentAddress EditAddress() const override {
                ContentAddress address = ContentDocumentCase::EditAddress();
                address.component = String("TransformComponent");
                return address;
            }

            [[nodiscard]] PropertyValue EditedValue() const override {
                return PropertyValue(std::in_place_type<int64_t>, 55);
            }

        private:
            /// The file with the child at @p childX
            static String Text(StringView childX) {
                String text = Format(kNodeText.data(), kContentVersion);
                const size_t found = text.find("x=\"1\"");
                text.replace(found + 3, 1, childX.data(), childX.size());
                return text;
            }

            FileSystem _files;
            UniquePtr<NodeFileDocument> _node;
            Path _file;
        };

        String ScreenText(StringView sideX) {
            return Format(R"(<ui>
  <elements>
    <element type="UIElement" name="Hud" x="16" width="240" height="120">
      <components>
        <component type="UITextComponent" text="Score" />
      </components>
    </element>
    <element type="UIElement" name="Side" x="{}" width="10" height="10" />
  </elements>
</ui>
)",
                          sideX);
        }

        class ScreenCase final : public ContentDocumentCase {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::UIDocument;
            }

            void Open(const Path& folder) override {
                _file = folder / "root" / "assets" / "ui" / "hud.ui.xml";
                WriteFile(_file, ScreenText("12"));
                _files.AddContentRoot(folder / "root");
                // The loader of a screen reads through the program's FileSystem, where this root has to be content too
                _mount.emplace(folder / "root");
                _files.Initialize();
                _screen = MakeUnique<UIFileDocument>(_files, "assets/ui/hud.ui.xml"_intern);
                _document = _screen.get();
                ASSERT_TRUE(_screen->Refresh().has_value());
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return ScreenText("99");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(text="editA")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(x="99")";
            }

            void Announce() override {
                static_cast<void>(_screen->Refresh());
            }

        protected:
            [[nodiscard]] StringView EditPath() const override {
                return "elements[0].components[0].text";
            }

            [[nodiscard]] StringView EditValue() const override {
                return "editA";
            }

        private:
            FileSystem _files;
            Optional<ScopedContentMount> _mount;
            UniquePtr<UIFileDocument> _screen;
            Path _file;
        };

        constexpr const char* kShader = "OutsideWriteShader";

        String MaterialText(StringView ghost) {
            return Format(R"(<Material shader="{}" cull="None">
  <parameters>
    <item name="ghost" x="{}" />
  </parameters>
</Material>
)",
                          kShader, ghost);
        }

        class MaterialCase final : public ContentDocumentCase {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Material;
            }

            void Open(const Path& folder) override {
                _file = folder / "assets" / "water.material.xml";
                WriteFile(_file, MaterialText("7"));
                _files.AddContentRoot(folder);
                _files.Initialize();
                CompiledShader shader;
                shader.name = kShader;
                _shaders.Add(std::move(shader));
                _material = MakeUnique<MaterialDocument>(_files, _shaders, "assets/water.material.xml"_intern);
                _document = _material.get();
                ASSERT_TRUE(_material->Refresh().has_value());
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return MaterialText("11");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(cull="Back")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(x="11")";
            }

            void Announce() override {
                static_cast<void>(_material->Refresh());
            }

        protected:
            [[nodiscard]] StringView EditPath() const override {
                return "cull";
            }

            [[nodiscard]] StringView EditValue() const override {
                return "Back";
            }

        private:
            FileSystem _files;
            ShaderLibrary _shaders;
            UniquePtr<MaterialDocument> _material;
            Path _file;
        };

        /// A file of two values, of which the document edits one and writes both as it read them
        class TwoValueDocument final : public TestAppDocument {
        public:
            using TestAppDocument::TestAppDocument;

            static String Text(int mine, int other) {
                return Format("mine={}\nother={}\n", mine, other);
            }

            AppDocumentResult Open(StringView name) override {
                if (!IsFile(Path(StringView(file)))) {
                    return std::unexpected(String("The file cannot be read"));
                }
                const String text = ReadFile(Path(StringView(file)));
                const size_t start = text.find('=') + 1;
                files[String(name)] = StringUtils::ParseNumber<int>(StringView(text.data() + start, text.find('\n') - start)).value_or(0);
                return TestAppDocument::Open(name);
            }

            AppDocumentResult Save() override {
                WriteFile(Path(StringView(file)), Text(GetValue(), 1));
                return TestAppDocument::Save();
            }

            [[nodiscard]] Vector<String> GetDocumentFiles() const override {
                return {file};
            }

            String file;
        };

        class AppDocumentCase final : public OutsideWriteDocument {
        public:
            ~AppDocumentCase() override {
                AppDocuments::DestroyInstance();
            }

            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::AppDocument;
            }

            void Open(const Path& folder) override {
                _file = folder / "number.txt";
                WriteFile(_file, TwoValueDocument::Text(1, 1));
                IntrusivePtr<TwoValueDocument> added = New<TwoValueDocument>("number"_intern);
                _number = added.Get();
                _number->file = String(_file.View());
                _number->files[String("first")] = 1;
                _number->files[String("second")] = 2;
                ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(added)));
                ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(*_number, "first").has_value());
            }

            void Edit() override {
                _number->Set(5);
            }

            [[nodiscard]] bool Save() override {
                return AppDocuments::GetInstance().Save().has_value();
            }

            [[nodiscard]] bool IsUnsaved() override {
                return _number->IsDirty();
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return TwoValueDocument::Text(1, 9);
            }

            [[nodiscard]] StringView EditMark() const override {
                return "mine=5";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return "other=9";
            }

            // AppDocuments looks at the files when it saves, and nothing tells it earlier
            void Announce() override {}

            [[nodiscard]] bool ToldOfDrop() override {
                return false;
            }

            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                return _number->GetValue() == 5;
            }

            void Discard() override {
                static_cast<void>(AppDocuments::GetInstance().Reload());
            }

            // Opening another one over unsaved edits asks first; the person picks Save, which fails, and then cancels
            void SwitchAndBack() override {
                AppDocuments& documents = AppDocuments::GetInstance();
                EXPECT_TRUE(documents.RequestOpen(*_number, "second").has_value());
                EXPECT_TRUE(documents.HasQuestion());
                EXPECT_FALSE(documents.AnswerSave().has_value());
                documents.AnswerCancel();
            }

            [[nodiscard]] bool Undo() override {
                const size_t position = _number->GetHistory().GetPosition();
                return position > 0 && _number->JumpTo(position - 1) == EditResult::Applied;
            }

            [[nodiscard]] bool Redo() override {
                return _number->GetHistory().CanRedo() && _number->JumpTo(_number->GetHistory().GetPosition() + 1) == EditResult::Applied;
            }

        private:
            TwoValueDocument* _number = nullptr;  // AppDocuments keeps it
            Path _file;
        };

    }  // namespace

    UniquePtr<OutsideWriteDocument> MakeSceneCase() {
        return MakeUnique<SceneCase>(true);
    }

    UniquePtr<OutsideWriteDocument> MakeOtherSceneCase() {
        return MakeUnique<SceneCase>(false);
    }

    UniquePtr<OutsideWriteDocument> MakeNodeFileCase() {
        return MakeUnique<NodeFileCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeScreenCase() {
        return MakeUnique<ScreenCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeMaterialCase() {
        return MakeUnique<MaterialCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeAppDocumentCase() {
        return MakeUnique<AppDocumentCase>();
    }

}  // namespace BECore::Tests
