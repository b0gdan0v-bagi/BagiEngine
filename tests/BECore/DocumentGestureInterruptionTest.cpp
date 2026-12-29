// A gesture on a document that something interrupts: the rect drag under a picture of Files, and a number drag or a typed value of the node file and material
// windows. The property is that of GestureInterruptionTest.cpp over the document: it holds the text the interruption alone would leave, with no step of the
// gesture and the unsaved mark unchanged, or one edit with one step that an undo takes back.

#include <BECore/AssetViewTestSupport.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/DockTabsTestSupport.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/SpriteDetailHarness.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore::Tests {

    namespace {

        CORE_ENUM(DocumentGesture, uint8_t, SpriteRect, NodeDrag, NodeTyped, ColorDrag, ColorTyped)
        CORE_ENUM(DocumentInterruption, uint8_t, FocusLost, Tab, Closed, ClientWrite, ClientUndo)
        /// Which of the two the property allows the cell gives
        CORE_ENUM(DocumentKept, uint8_t, Nothing, OneStep)

        struct DocumentCell {
            DocumentGesture gesture;
            DocumentInterruption interruption;
            DocumentKept kept;
        };

        constexpr DocumentCell kSpriteCells[] = {
            {DocumentGesture::SpriteRect, DocumentInterruption::FocusLost, DocumentKept::Nothing},  {DocumentGesture::SpriteRect, DocumentInterruption::Tab, DocumentKept::Nothing},
            {DocumentGesture::SpriteRect, DocumentInterruption::Closed, DocumentKept::Nothing},     {DocumentGesture::SpriteRect, DocumentInterruption::ClientWrite, DocumentKept::OneStep},
            {DocumentGesture::SpriteRect, DocumentInterruption::ClientUndo, DocumentKept::OneStep},
        };

        // The cells that no other case holds. The others:
        //   another tab of the dock node: NodeAssetInspectorTest and MaterialAssetInspectorTest.ANumberTypedAndLeftByAnotherTabOfTheDockNodeIsOneStep
        //   a node file window that hides under a held drag: NodeAssetInspectorTest.AWindowHiddenDuringAHeldDragWritesNothing
        //   a material drag over a closed or collapsed window, another writer: MaterialAssetInspectorTest.AWindowClosedMidGestureGivesTheDocumentBack,
        //     AWindowCollapsedMidGestureGivesTheDocumentBack, AWriteByAnotherWriterDuringAGestureWins
        // Left out, a bug of the node file window: a node that a client removes under a held drag or typed value gets that value written into the file's node
        constexpr DocumentCell kAssetCells[] = {
            {DocumentGesture::NodeDrag, DocumentInterruption::FocusLost, DocumentKept::OneStep},    {DocumentGesture::NodeDrag, DocumentInterruption::Closed, DocumentKept::Nothing},
            {DocumentGesture::NodeDrag, DocumentInterruption::ClientUndo, DocumentKept::OneStep},   {DocumentGesture::NodeTyped, DocumentInterruption::FocusLost, DocumentKept::OneStep},
            {DocumentGesture::NodeTyped, DocumentInterruption::Closed, DocumentKept::Nothing},      {DocumentGesture::NodeTyped, DocumentInterruption::ClientUndo, DocumentKept::OneStep},
            {DocumentGesture::ColorDrag, DocumentInterruption::FocusLost, DocumentKept::OneStep},   {DocumentGesture::ColorDrag, DocumentInterruption::ClientUndo, DocumentKept::Nothing},
            {DocumentGesture::ColorTyped, DocumentInterruption::FocusLost, DocumentKept::OneStep},  {DocumentGesture::ColorTyped, DocumentInterruption::Closed, DocumentKept::Nothing},
            {DocumentGesture::ColorTyped, DocumentInterruption::ClientUndo, DocumentKept::Nothing},
        };

        std::string CellName(const ::testing::TestParamInfo<DocumentCell>& info) {  //-NoStd: gtest takes the name of a case as a std::string
            const String name = "{}By{}"_format(EnumUtils<DocumentGesture>::ToString(info.param.gesture), EnumUtils<DocumentInterruption>::ToString(info.param.interruption));
            return std::string(name.c_str());  //-NoStd: gtest takes the name of a case as a std::string
        }

        /// The `doc_*` and undo methods over the documents a case names, with what the property reads of one of them
        class DocumentUnderGesture {
        public:
            void Register(ContentDocuments& documents, EditorDocuments& panels, PoolString id) {
                _documentsOfService = &documents;
                _id = id;
                RegisterDocumentControl(_control, documents, panels, [] { return true; });
                RegisterSceneUndoControl(_control, []() -> Scene* { return nullptr; }, _sceneHistory, {&documents, &panels, [] { return true; }});
            }

            ControlReply Call(StringView method, StringView params) {
                return CallControlText(_control, 1, method, params);
            }

            /// A client's call that must be answered, with no frame of the editor in between
            void ClientCall(StringView method, StringView params) {
                const ControlReply reply = Call(method, params);
                ASSERT_TRUE(reply.IsOk()) << String(method.data(), method.size()).c_str() << ": " << reply.ErrorMessage().c_str();
            }

            [[nodiscard]] String Text() {
                const ControlReply reply = Call("doc_snapshot", Format(R"({{"document":"{}"}})", _id.ToStringView()));
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return reply.IsOk() ? String(reply.Result().Raw()) : String();
            }

            /// Null, with a failure, when the document is gone
            [[nodiscard]] ContentDocument* Held() const {
                ContentDocument* const document = _documentsOfService->Find(_id.ToStringView());
                EXPECT_NE(document, nullptr) << _id.CStr();
                return document;
            }

            [[nodiscard]] size_t Position() const {
                ContentDocument* const document = Held();
                const CommandHistory* const history = document != nullptr ? document->PeekSteps() : nullptr;
                EXPECT_NE(history, nullptr) << _id.CStr();
                return history != nullptr ? history->GetPosition() : 0;
            }

            [[nodiscard]] bool IsDirty() const {
                const ContentDocument* const document = Held();
                return document != nullptr && document->GetInfo().dirty;
            }

            void ClientUndo() {
                const size_t before = Position();
                ASSERT_NO_FATAL_FAILURE(ClientCall("undo", Format(R"({{"document":"{}"}})", _id.ToStringView())));
                ASSERT_EQ(Position(), before - 1);
            }

            /// One undo, which must change the document
            void Undo() {
                const String held = Text();
                ASSERT_NO_FATAL_FAILURE(ClientUndo());
                ASSERT_NE(Text(), held) << "an empty step";
            }

            /// The property, after the gesture was finished: @p baseline and @p steps are what the interruption alone leaves, @p pristine the file's
            void ExpectNoHalf(DocumentKept kept, const String& pristine, const String& baseline, size_t steps) {
                if (kept == DocumentKept::OneStep) {
                    ASSERT_EQ(Position(), steps + 1);
                    EXPECT_NE(Text(), baseline);
                    EXPECT_TRUE(IsDirty());
                    ASSERT_NO_FATAL_FAILURE(Undo());
                }
                ASSERT_EQ(Position(), steps);
                EXPECT_EQ(Text(), baseline);
                EXPECT_EQ(IsDirty(), steps != 0);
                while (Position() > 0) {
                    ASSERT_NO_FATAL_FAILURE(Undo());
                }
                EXPECT_EQ(Text(), pristine);
                EXPECT_FALSE(IsDirty());
            }

        private:
            ControlService _control;
            SceneEditHistory _sceneHistory;
            ContentDocuments* _documentsOfService = nullptr;
            PoolString _id;
        };

        constexpr const char* kBehindFiles = "Behind the files";
        constexpr int kFadeFrames = 40;
        constexpr ImVec2 kRectFrom{20.0f, 30.0f};
        constexpr ImVec2 kRectTo{60.0f, 90.0f};
        /// What the hand goes on by after the interruption, while the button is still down
        constexpr ImVec2 kRectOn{80.0f, 100.0f};
        constexpr ImVec2 kEarlierFrom{10.0f, 10.0f};
        constexpr ImVec2 kEarlierTo{40.0f, 50.0f};

        class SpriteRectInterruptionTest : public SpriteDetailHarness, public ::testing::WithParamInterface<DocumentCell> {
        protected:
            void SetUp() override {
                ASSERT_NO_FATAL_FAILURE(SpriteDetailHarness::SetUp());
                if (GetParam().interruption == DocumentInterruption::Tab) {
                    _docked = true;
                    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
                    DockAsTabs(kFilesWindow, kBehindFiles, kFilesSize);
                    Settle();
                    ImGui::SetWindowFocus(kFilesWindow);
                    Settle();
                }
                _document.Register(CoreManager::GetContentDocuments(), CoreManager::GetEditorDocuments(), "library:sprites"_intern);
                ASSERT_NO_FATAL_FAILURE(Choose(kBoard));
                ASSERT_NO_FATAL_FAILURE(ClickItem("##row"));
            }

            void PlaceWindows() override {
                if (!_docked) {
                    SpriteDetailHarness::PlaceWindows();
                    return;
                }
                ImGui::Begin(kBehindFiles);
                ImGui::End();
            }

            /// The point @p pixels of the preview on screen
            [[nodiscard]] ImVec2 OnPreview(ImVec2 pixels) const {
                return ImVec2(_origin.x + pixels.x, _origin.y + pixels.y);
            }

            /// Presses on the preview at @p from and drags to @p to, the button left down
            void Begin(ImVec2 from, ImVec2 to) {
                const ImGuiItemRecord* const preview = Find("##tex_preview_drag");
                ASSERT_NE(preview, nullptr);
                const ImGuiID id = preview->id;
                _origin = ImVec2(preview->minX, preview->minY);
                MouseTo(OnPreview(from));
                MouseButton(true);
                MouseTo(OnPreview(to));
                ASSERT_EQ(ImGui::GetActiveID(), id) << "the drag did not take the preview";
            }

            void Finish(ImVec2 to) {
                MouseTo(OnPreview(to));
                MouseButton(false);
                Settle();
            }

            void Interrupt(DocumentInterruption interruption) {
                switch (interruption) {
                    case DocumentInterruption::FocusLost:
                        ImGui::GetIO().AddFocusEvent(false);
                        Settle();
                        ImGui::GetIO().AddFocusEvent(true);
                        Settle();
                        break;
                    case DocumentInterruption::Tab:
                        ImGui::SetWindowFocus(kBehindFiles);
                        Settle();
                        ASSERT_NE(ImGui::FindWindowByName(kFilesWindow), nullptr);
                        ASSERT_FALSE(ImGui::FindWindowByName(kFilesWindow)->DockTabIsVisible);
                        break;
                    case DocumentInterruption::Closed:
                        EditorCommandEvent::Emit(EditorCommandIds::kViewAssetBrowser);
                        // The window fades out
                        for (int i = 0; i < kFadeFrames; ++i) {
                            Frame();
                        }
                        ASSERT_NE(ImGui::FindWindowByName(kFilesWindow), nullptr);
                        ASSERT_FALSE(ImGui::FindWindowByName(kFilesWindow)->WasActive);
                        break;
                    case DocumentInterruption::ClientWrite:
                        ASSERT_NO_FATAL_FAILURE(_document.ClientCall("doc_put", R"({"document":"library:sprites","path":"sprites[0].srcRect","value":{"x":1,"y":2,"w":3,"h":4}})"));
                        TakeBaseline();
                        Settle();
                        break;
                    case DocumentInterruption::ClientUndo:
                        ASSERT_NO_FATAL_FAILURE(_document.ClientUndo());
                        TakeBaseline();
                        Settle();
                        break;
                }
            }

            /// What a hidden or closed window shows again, where a drag that was left pressed would go on
            void ShowAgain(DocumentInterruption interruption) {
                if (interruption == DocumentInterruption::Tab) {
                    ImGui::SetWindowFocus(kFilesWindow);
                } else if (interruption == DocumentInterruption::Closed) {
                    EditorCommandEvent::Emit(EditorCommandIds::kViewAssetBrowser);
                }
                Settle();
            }

            void TakeBaseline() {
                _baseline = _document.Text();
                _steps = _document.Position();
            }

            DocumentUnderGesture _document;
            ImVec2 _origin{0.0f, 0.0f};
            String _baseline;
            size_t _steps = 0;
            bool _docked = false;
        };

        TEST_P(SpriteRectInterruptionTest, LeavesNoHalfOfTheGesture) {
            const DocumentCell cell = GetParam();
            const String pristine = _document.Text();
            _baseline = pristine;
            if (cell.interruption == DocumentInterruption::ClientUndo) {
                ASSERT_NO_FATAL_FAILURE(Begin(kEarlierFrom, kEarlierTo));
                Finish(kEarlierTo);
                ASSERT_EQ(_document.Position(), 1u);
            }

            ASSERT_NO_FATAL_FAILURE(Begin(kRectFrom, kRectTo));
            ASSERT_NO_FATAL_FAILURE(Interrupt(cell.interruption));
            Finish(kRectOn);
            ShowAgain(cell.interruption);

            _document.ExpectNoHalf(cell.kept, pristine, _baseline, _steps);
        }

        INSTANTIATE_TEST_SUITE_P(Cells, SpriteRectInterruptionTest, ::testing::ValuesIn(kSpriteCells), CellName);

        constexpr const char* kNodeFile = R"(<node name="Box" contentVersion="{}">
  <components>
    <component type="TransformComponent" x="1" y="2" />
  </components>
  <children>
    <node name="Lid">
      <components>
        <component type="TransformComponent" x="10" y="20" />
      </components>
    </node>
  </children>
</node>
)";

        constexpr const char* kMaterial = R"(<Material>
  <parameters>
    <item name="tint" x="0.5" y="0.5" z="0.5" w="1"/>
  </parameters>
</Material>
)";

        constexpr const char* kNodeFilePath = "config/nodes/Box.xml";
        constexpr const char* kMaterialPath = "assets/materials/water.material.xml";
        constexpr float kDragPixels = 60.0f;
        constexpr float kDragOnPixels = 20.0f;
        /// Longer than ImGui's double click time, so the next press does not open a field for typing
        constexpr int kFramesBetweenClicks = 30;
        /// Off the asset window, where a click leaves a field
        constexpr ImVec2 kAside{1100.0f, 450.0f};

        class AssetGestureInterruptionTest : public AssetViewTest, public ::testing::WithParamInterface<DocumentCell> {
        protected:
            void PopulateContent() override {
                MakeDirectory(_dir / "assets" / "materials");
                WriteFile(_dir / kNodeFilePath, Format(kNodeFile, kContentVersion));
                WriteFile(_dir / kMaterialPath, kMaterial);
            }

            void SetUp() override {
                ASSERT_NO_FATAL_FAILURE(AssetViewTest::SetUp());
                ImGui::GetIO().ConfigMacOSXBehaviors = false;  // ImGuiMod_Ctrl of a key event stays Ctrl on every platform
                _manager.Initialize();
                _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, [this] { return &_manager; }, []() -> Scene* { return nullptr; });
                _nodesHandle = _documents.Add(*_nodes);
                _materials = MakeUnique<MaterialDocumentSource>(_fileSystem, _shaders, CoreManager::GetResourceManager());
                _materialsHandle = _documents.Add(*_materials);
                _widget->GetHost().SetDocuments(_documents);
                _document.Register(_documents, _panels, IsOfMaterial() ? PoolString("material:assets/materials/water.material.xml"_intern) : PoolString("nodeFile:nodes/Box"_intern));
            }

            void TearDown() override {
                // The windows refer to the documents
                AssetViewTest::TearDown();
                _materialsHandle.Reset();
                _materials.reset();
                _nodesHandle.Reset();
                _nodes.reset();
                CoreManager::GetResourceManager().ClearCache();
            }

            [[nodiscard]] static bool IsOfMaterial() {
                return GetParam().gesture == DocumentGesture::ColorDrag || GetParam().gesture == DocumentGesture::ColorTyped;
            }

            [[nodiscard]] static bool IsTyped() {
                return GetParam().gesture == DocumentGesture::NodeTyped || GetParam().gesture == DocumentGesture::ColorTyped;
            }

            [[nodiscard]] static const char* AssetPath() {
                return IsOfMaterial() ? kMaterialPath : kNodeFilePath;
            }

            /// The first visible item of the asset's window and its children whose label holds @p part
            [[nodiscard]] const ImGuiItemRecord* Item(StringView part) const {
                const AssetInspectorWindow* const window = _widget->GetHost().Find(AssetPath());
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (window != nullptr && item.visible && StringView(item.window).starts_with(StringView(window->title)) && item.label.find(part.data(), 0, part.size()) != String::npos) {
                        return &item;
                    }
                }
                return nullptr;
            }

            void MouseTo(ImVec2 point) {
                ImGui::GetIO().AddMousePosEvent(point.x, point.y);
                Frame();
            }

            void MouseButton(bool down) {
                ImGui::GetIO().AddMouseButtonEvent(0, down);
                Frame();
            }

            void ClickAt(ImVec2 point) {
                MouseTo(point);
                MouseButton(true);
                MouseButton(false);
                Settle();
            }

            /// The field the gesture is made on: the red of the material's tint, or x of the transform of the node `Lid`
            void FindField(ImVec2& center) const {
                const ImGuiItemRecord* field = nullptr;
                if (IsOfMaterial()) {
                    const StringView title = Require(_widget->GetHost().Find(AssetPath())).title;
                    for (const ImGuiWindow* const window : ImGui::GetCurrentContext()->Windows) {
                        if (StringView(window->Name).starts_with(title) && StringView(window->Name).find("/##values") != StringView::npos) {
                            field = _index.FindById(ImHashStr("##X", 0, ImHashStr("##value", 0, ImHashStr("tint_value", 0, window->ID))));
                        }
                    }
                } else {
                    for (const ImGuiItemRecord& item : _index.Items()) {
                        if (item.visible && item.MatchesLabel("##0")) {
                            field = &item;
                            break;
                        }
                    }
                }
                ASSERT_NE(field, nullptr);
                center = ImVec2(field->CenterX(), field->CenterY());
            }

            /// Opens the window and shows the field
            void Prepare() {
                Open(AssetPath());
                if (!IsOfMaterial()) {
                    const ImGuiItemRecord* const lid = Item("Lid");
                    ASSERT_NE(lid, nullptr);
                    ClickAt(ImVec2(lid->CenterX(), lid->CenterY()));
                    const ImGuiItemRecord* const card = Item("TransformComponent");
                    ASSERT_NE(card, nullptr);
                    ClickAt(ImVec2(card->CenterX(), card->CenterY()));
                }
            }

            /// The press and the move of a drag, whose button stays down, or the digits of a value that is not committed
            void Begin(StringView typed) {
                for (int i = 0; i < kFramesBetweenClicks; ++i) {
                    Frame();
                }
                ASSERT_NO_FATAL_FAILURE(FindField(_pointerAt));
                MouseTo(_pointerAt);
                if (IsTyped()) {
                    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
                    MouseButton(true);
                    MouseButton(false);
                    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
                    Settle();
                    ASSERT_TRUE(ImGui::GetIO().WantTextInput);
                    for (const char character : typed) {
                        ImGui::GetIO().AddInputCharacter(static_cast<unsigned int>(character));
                        Frame();
                        Frame();
                    }
                } else {
                    MouseButton(true);
                    _pointerAt.x += kDragPixels;
                    MouseTo(_pointerAt);
                    Settle();
                    ASSERT_NE(ImGui::GetActiveID(), 0u);
                    ASSERT_TRUE(ImGui::GetCurrentContext()->ActiveIdHasBeenEditedBefore) << "the drag changed nothing";
                }
            }

            /// What a person does next: the hand goes on and lets the button go, or leaves the field
            void Finish() {
                if (IsTyped()) {
                    ClickAt(kAside);
                } else {
                    _pointerAt.x += kDragOnPixels;
                    MouseTo(_pointerAt);
                    MouseButton(false);
                }
                Settle();
            }

            void Interrupt(DocumentInterruption interruption) {
                switch (interruption) {
                    case DocumentInterruption::FocusLost:
                        ImGui::GetIO().AddFocusEvent(false);
                        Settle();
                        ImGui::GetIO().AddFocusEvent(true);
                        Settle();
                        break;
                    case DocumentInterruption::Closed:
                        Close(AssetPath());
                        ASSERT_EQ(_widget->GetHost().Find(AssetPath()), nullptr);
                        break;
                    case DocumentInterruption::ClientUndo:
                        ASSERT_NO_FATAL_FAILURE(_document.ClientUndo());
                        TakeBaseline();
                        Settle();
                        break;
                    case DocumentInterruption::Tab:
                    case DocumentInterruption::ClientWrite:
                        FAIL() << "no cell of the asset windows";
                }
            }

            void TakeBaseline() {
                _baseline = _document.Text();
                _steps = _document.Position();
            }

            /// The resource of a material is drawn by its users: it holds what the document holds, no value a gesture only showed
            void ExpectShownIsHeld() {
                if (!IsOfMaterial()) {
                    return;
                }
                const ResourceHandle<MaterialResource> material = CoreManager::GetResourceManager().Load<MaterialResource>(kMaterialPath);
                const auto* const document = static_cast<MaterialDocument*>(_documents.Find("material:assets/materials/water.material.xml"));
                ASSERT_NE(document, nullptr);
                ASSERT_FALSE(document->GetAsset().parameters.empty());
                ASSERT_FALSE(material->GetAsset().parameters.empty());
                EXPECT_EQ(material->GetAsset().parameters.front().x, document->GetAsset().parameters.front().x);
            }

            ConfigManager _manager{_fileSystem};
            ShaderLibrary _shaders;
            ContentDocuments _documents;
            EditorDocuments _panels;
            UniquePtr<NodeFileDocumentSource> _nodes;
            ContentDocumentsHandle _nodesHandle;
            UniquePtr<MaterialDocumentSource> _materials;
            ContentDocumentsHandle _materialsHandle;
            DocumentUnderGesture _document;
            ImVec2 _pointerAt{0.0f, 0.0f};
            String _baseline;
            size_t _steps = 0;
        };

        TEST_P(AssetGestureInterruptionTest, LeavesNoHalfOfTheGesture) {
            const DocumentCell cell = GetParam();
            ASSERT_NO_FATAL_FAILURE(Prepare());
            const String pristine = _document.Text();
            _baseline = pristine;
            if (cell.interruption == DocumentInterruption::ClientUndo) {
                ASSERT_NO_FATAL_FAILURE(Begin("0.75"));
                Finish();
                ASSERT_EQ(_document.Position(), 1u);
            }

            ASSERT_NO_FATAL_FAILURE(Begin("0.25"));
            ASSERT_NO_FATAL_FAILURE(Interrupt(cell.interruption));
            Finish();

            ASSERT_NO_FATAL_FAILURE(_document.ExpectNoHalf(cell.kept, pristine, _baseline, _steps));
            Settle();
            ExpectShownIsHeld();
        }

        INSTANTIATE_TEST_SUITE_P(Cells, AssetGestureInterruptionTest, ::testing::ValuesIn(kAssetCells), CellName);

    }  // namespace

}  // namespace BECore::Tests
