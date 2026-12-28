// The adapters of the outside-write suite for the files of the panels that keep their own copy: sprite library, string table, themes, particle presets.

#include <BECore/Config/ConfigNames.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/OutsideWriteCases.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIThemes.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ParticleEditor/ParticleEditorModel.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/StringTable/StringTablePanelModel.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>
#include <Widgets/ThemeEditor/ThemeEditorPanelModel.h>

namespace BECore::Tests {

    namespace {

        /// The warning toasts, by which a panel says that it dropped edits
        class WarningToasts : public SubscriptionHolder {
        public:
            WarningToasts() {
                Subscribe<EditorToastEvent, &WarningToasts::OnToast>(this);
            }

            [[nodiscard]] bool Any() const {
                return _count > 0;
            }

        private:
            void OnToast(const EditorToastEvent& event) {
                _count += event.level == ToastLevel::Warning ? 1 : 0;
            }

            size_t _count = 0;
        };

        /// @p text with its one @p from replaced by @p to
        String WithReplaced(String text, StringView from, StringView to) {
            const size_t found = text.find(from.data(), 0, from.size());
            if (found == String::npos) {
                ADD_FAILURE() << "no '" << String(from).c_str() << "' in the text";
                return text;
            }
            text.replace(found, from.size(), to.data(), to.size());
            return text;
        }

        constexpr StringView kLibraryText = R"(<?xml version="1.0"?>
<root>
  <sprites>
    <sprite name="queen" texturePath="assets/queen.png"/>
  </sprites>
</root>
)";

        /// The person's way: a sprite added in the Sprite Library and `texture.save`
        class SpriteLibraryCase final : public OutsideWriteDocument {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Library;
            }

            void Open(const Path& folder) override {
                _file = folder / "config" / "TextureLibrary.xml";
                WriteFile(_file, kLibraryText);
                _config = MakeUnique<ScopedShippedConfig>(folder / "config");
                _library.Initialize();
                _library.FollowConfig();
                _model = New<SpriteLibraryPanelModel>();
                _model->UseLibrary(&_library, [](TextureLibrary& library) { return library.Save(); });
                _model->Initialize();
                _model->Update();
            }

            void Edit() override {
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kSpriteLibraryAdd).ToStringView(), {}));
                _model->Update();
            }

            [[nodiscard]] bool Save() override {
                const size_t before = _errors.GetCount();
                EditorCommandEvent::Emit(EditorCommandIds::kTextureSave);
                _model->Update();
                return _errors.GetCount() == before;
            }

            [[nodiscard]] bool IsUnsaved() override {
                return _model->IsDirty();
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return WithReplaced(String(kLibraryText), "assets/queen.png", "assets/outside.png");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(name="new_sprite")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return "assets/outside.png";
            }

            void Announce() override {
                static_cast<void>(CoreManager::GetConfigManager().ReloadConfig(ConfigNames::textureLibrary));
                _model->Update();
            }

            [[nodiscard]] bool ToldOfDrop() override {
                return _warnings.Any();
            }

            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                return _library.GetSprite("new_sprite"_intern) != nullptr;
            }

            void Discard() override {
                Run(EditorCommandIds::kSpriteLibraryReloadLibrary);
            }

            void SwitchAndBack() override {
                for (const StringView sprite : {StringView("queen"), StringView("new_sprite")}) {
                    EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kSpriteLibrarySelect).ToStringView(), sprite));
                    _model->Update();
                }
            }

        private:
            void Run(PoolString command) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), {}));
                _model->Update();
            }

            UniquePtr<ScopedShippedConfig> _config;
            TextureLibrary _library;
            IntrusivePtr<SpriteLibraryPanelModel> _model;
            ErrorToasts _errors;
            WarningToasts _warnings;
            Path _file;
        };

        constexpr StringView kStringsText = R"(<UIStrings default="en">
  <language id="en">
    <string key="menu.start" text="Start" />
    <string key="menu.quit" text="Quit" />
  </language>
</UIStrings>
)";

        /// The person's way: a cell typed in the String Table and `stringTable.save`
        class StringTableCase final : public OutsideWriteDocument {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                _file = folder / "config" / "UIStrings.xml";
                WriteFile(_file, kStringsText);
                MakeDirectory(folder / "assets");
                _configs.files.AddContentRoot(folder);
                _configs.Start();
                _model = New<StringTablePanelModel>();
                _model->SetServices(_configs.manager, _configs.files, _table);
                _model->Initialize();
                _model->Update();
            }

            void Edit() override {
                _model->SetText(Require(_model->GetDocument().FindRow("menu.start")), 0, "editA");
                _model->Update();
            }

            [[nodiscard]] bool Save() override {
                const size_t before = _errors.GetCount();
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kStringTableSave).ToStringView(), {}));
                _model->Update();
                return _errors.GetCount() == before;
            }

            [[nodiscard]] bool IsUnsaved() override {
                return _model->GetView().dirty;
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return WithReplaced(String(kStringsText), R"(text="Quit")", R"(text="ByOther")");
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

            // The panel's view says that it read the file again and dropped what was typed
            [[nodiscard]] bool ToldOfDrop() override {
                return _model->GetView().changedOnDisk;
            }

            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                // A Revert of a file that cannot be read leaves the panel no table at all
                const Optional<size_t> row = _model->GetDocument().FindRow("menu.start");
                return row && _model->GetDocument().GetText(*row, 0) == StringView("editA");
            }

            void Discard() override {
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kStringTableRevert).ToStringView(), {}));
                _model->Update();
            }

        private:
            WatchedConfigs _configs;
            UIStrings _table;
            IntrusivePtr<StringTablePanelModel> _model;
            ErrorToasts _errors;
            Path _file;
        };

        constexpr StringView kThemeText = R"(<UIThemes default="night">
  <theme id="night">
    <color name="plate" value="#242834" />
  </theme>
  <theme id="day">
    <color name="plate" value="#e8e8e0" />
  </theme>
</UIThemes>
)";

        /// The person's way: a colour set in the Theme Editor and `themeEditor.save`
        class ThemeCase final : public OutsideWriteDocument {
        public:
            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                _file = folder / "config" / "UIThemes.xml";
                WriteFile(_file, kThemeText);
                _configs.files.AddContentRoot(folder);
                _configs.Start();
                _table.LoadFromXml(_configs.manager.GetConfig("UIThemes"_intern));
                _model = New<ThemeEditorPanelModel>();
                _model->SetServices(_configs.manager, _configs.files, _table);
                _model->Initialize();
                _model->Update();
            }

            void Edit() override {
                EXPECT_TRUE(_model->SetColor("plate", Color{255, 0, 0, 255}));
                _model->Update();
            }

            [[nodiscard]] bool Save() override {
                const size_t before = _errors.GetCount();
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kThemeEditorSave).ToStringView(), {}));
                _model->Update();
                return _errors.GetCount() == before;
            }

            [[nodiscard]] bool IsUnsaved() override {
                return _model->GetView().dirty;
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return WithReplaced(String(kThemeText), "#e8e8e0", "#303030");
            }

            [[nodiscard]] StringView EditMark() const override {
                return "#ff0000";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return "#303030";
            }

            void Announce() override {
                _configs.Announce(_file);
                _model->Update();
            }

            // The panel's view says that it read the file again and dropped what was set
            [[nodiscard]] bool ToldOfDrop() override {
                return _model->GetView().changedOnDisk;
            }

            // The running table, which the panel changes as the person sets a colour
            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                const Color color = Require(_table.Find("plate"));
                return color.r == 255 && color.g == 0;
            }

            void Discard() override {
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kThemeEditorRevert).ToStringView(), {}));
                _model->Update();
            }

            void SwitchAndBack() override {
                for (const int32_t index : {1, 0}) {
                    _model->GetView().themeIndex = index;
                    _model->Update();
                }
            }

        private:
            WatchedConfigs _configs;
            UIThemes _table;
            IntrusivePtr<ThemeEditorPanelModel> _model;
            ErrorToasts _errors;
            Path _file;
        };

        constexpr StringView kEmitterScene = R"(<SceneManager><scenes>
  <scene name="Main" type="Scene"><nodes>
    <node name="Fx"><components>
      <component type="ParticleEmitterComponent" playOnStart="false"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr StringView kPresetsText = R"(<root><presets>
  <preset name="Beta"><effect rate="10" maxParticles="16" seed="4"/></preset>
</presets></root>
)";

        /**
         * The person's way: the selected emitter's effect saved under a new name in the Particle Editor. The panel keeps no unsaved preset: its Save is
         * that one act, so edit A is the preset the person asked for and no save has written, and a clean document has no Save to run
         */
        class ParticlePresetsCase final : public OutsideWriteDocument {
        public:
            ~ParticlePresetsCase() override {
                if (!_manager) {
                    return;
                }
                _model.Reset();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
            }

            [[nodiscard]] EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Config;
            }

            void Open(const Path& folder) override {
                _file = folder / "game" / "config" / "AppParticlePresets.xml";
                MakeDirectory(folder / "engine" / "config");
                WriteFile(_file, kPresetsText);
                _configs.files.AddContentRoot(folder / "engine");
                _configs.files.AddContentRoot(folder / "game");
                _configs.Start();
                _manager = LoadTestScenes(kEmitterScene);
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetSceneEditHistory().Bind(scene);
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
                _model = New<ParticleEditorModel>();
                _model->SetFileSystem(_configs.files);
                _model->Initialize();
                _model->OnOpenChanged(true);
                SceneNode* const node = FindNodeBelow(scene.GetRootNode(), "Fx");
                ASSERT_NE(node, nullptr);
                SceneNode* const nodes[] = {node};
                SceneSelectionChangedEvent::Emit(&scene, Span<SceneNode* const>(nodes));
                _model->Update();
                ASSERT_NE(_model->GetEmitter(), nullptr);
            }

            void Edit() override {
                View().presetName = "mine";
                _waiting = true;
            }

            [[nodiscard]] bool Save() override {
                if (!_waiting) {
                    return true;
                }
                EXPECT_TRUE(_model->RunCommand(PoolString(EditorCommandIds::kParticlesSavePreset).ToStringView(), {}));
                // The status line is where the panel answers, a refusal included
                _waiting = !View().presetStatus.find("Saved preset") == 0;
                return !_waiting;
            }

            [[nodiscard]] bool IsUnsaved() override {
                return _waiting;
            }

            [[nodiscard]] Path File() const override {
                return _file;
            }

            [[nodiscard]] String OtherText() const override {
                return WithReplaced(String(kPresetsText), R"(rate="10")", R"(rate="55")");
            }

            [[nodiscard]] StringView EditMark() const override {
                return R"(name="mine")";
            }

            [[nodiscard]] StringView OtherMark(OutsideWrite /*write*/) const override {
                return R"(rate="55")";
            }

            void Announce() override {
                _configs.Announce(_file);
                _model->Update();
            }

            [[nodiscard]] bool ToldOfDrop() override {
                return false;
            }

            // What the person asked to save is the typed name, which stays in the form
            [[nodiscard]] Optional<bool> LiveHasEdit() override {
                return View().presetName == "mine";
            }

        private:
            [[nodiscard]] ParticleEditorView& View() {
                return *static_cast<ParticleEditorView*>(_model->GetObject().Address());
            }

            WatchedConfigs _configs;
            IntrusivePtr<SceneManager> _manager;
            IntrusivePtr<ParticleEditorModel> _model;
            bool _waiting = false;
            Path _file;
        };

    }  // namespace

    UniquePtr<OutsideWriteDocument> MakeSpriteLibraryCase() {
        return MakeUnique<SpriteLibraryCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeStringTableCase() {
        return MakeUnique<StringTableCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeThemeCase() {
        return MakeUnique<ThemeCase>();
    }

    UniquePtr<OutsideWriteDocument> MakeParticlePresetsCase() {
        return MakeUnique<ParticlePresetsCase>();
    }

}  // namespace BECore::Tests
