// What `content_validate` says about the file of the active scene, what a save of it would lose and the layout of its canvases.

#include <BECore/ContentValidateFixture.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>

namespace BECore::Tests {

    namespace {

        class ContentValidateSceneTest : public ContentValidateFixture {
        protected:
            void SetUp() override {
                ContentValidateFixture::SetUp();
                _text.families.push_back(FontFamily{"Known"_intern, {FontFace{400, "assets/ok.ttf"_intern}}});
            }

            /// The bytes of SceneConfig and the text of the document the program holds
            Pair<String, String> SceneConfigNow() const {
                XmlNode root = _configs.GetConfig(ConfigNames::scene);
                return {ReadFile(Root() / "config/SceneConfig.xml"), XmlFieldDiff::CompactText(root.GetPugiNode())};
            }
        };

        constexpr StringView kCanvas = R"(
<node name="Hud"><components>
  <component type="UICanvasComponent" scaleMode="ConstantPixelSize"><elements>
    <element type="UIElement" name="Tiny" x="10" y="10" width="8" height="8"><components><component type="UIInputClicker" action="ContentValidateTiny"/></components></element>
    <element type="UIElement" name="Orphan" region="nowhere" width="80" height="80"/>
  </elements></component>
</components></node>
)";

        constexpr StringView kMeasuredCanvases = R"(
<node name="Hud"><components>
  <component type="UICanvasComponent" referenceWidth="1280" referenceHeight="720"><elements>
    <element type="UIElement" name="Fits" anchor="Center" width="220" height="68"><components><component type="UIInputClicker" action="ContentValidateFits"/></components></element>
    <element type="UIElement" name="Tiny" x="10" y="10" width="20" height="20"><components><component type="UIInputClicker" action="ContentValidateTiny"/></components></element>
  </elements></component>
</components></node>
)";

        constexpr StringView kStateCanvas = R"(
<node name="Hud"><components>
  <component type="UICanvasComponent" referenceWidth="1280" referenceHeight="720"><elements>
    <element type="UIElement" name="Hint" anchor="Center" width="220" height="68"><components><component type="UIInputClicker" action="ContentValidateHint"/></components></element>
  </elements><variants><variant when="state:shrunk"><overrides><set element="Hint" width="12" height="12"/></overrides></variant></variants></component>
</components></node>
)";

        constexpr StringView kSceneViewCanvas = R"(
<node name="Board"><components>
  <component type="UICanvasComponent" space="SceneView" referenceWidth="10" referenceHeight="10"><elements>
    <element type="UIElement" name="Far" x="1200" y="10" width="200" height="60"/>
  </elements></component>
</components></node>
)";

        constexpr StringView kUnknownFamilies = R"(
<node name="Label"><components><component type="TextComponent" fontFamily="Nope"/></components></node>
<node name="Hud"><components>
  <component type="UICanvasComponent"><elements>
    <element type="UIElement" name="Title" width="200" height="60"><components><component type="UITextComponent" fontFamily="Nope"/></components></element>
    <element type="UIElement" name="Input" width="200" height="60"><components><component type="UITextFieldComponent" fontFamily="Nope"/></components></element>
  </elements></component>
</components></node>
)";

    }  // namespace

    TEST_F(ContentValidateSceneTest, AReferenceOfTheFileThatCannotBeUsedIsDroppedFromTheSceneAndKeptByASave) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Gone"/><node name="Hero"/>)"));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), Vector<String>{"Error Dropped ||"});
        const String message = MessageOf(answer, "Error Dropped ||");
        EXPECT_NE(message.find("nodes/Gone"), String::npos) << message.c_str();
        EXPECT_NE(message.find("a save keeps the line"), String::npos) << message.c_str();
    }

    TEST_F(ContentValidateSceneTest, ASaveThatCannotKeepAReferenceIsAnErrorAndItsUnchangedCopyIsNotCompared) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Holder"><children><node ref="nodes/Gone"/></children></node>)"));
        _active->GetRootNode().RemoveChild(FindNodeBelow(_active->GetRootNode(), "Holder"));

        const ContentValidateAnswer answer = Validate();

        ASSERT_EQ(BriefsOf(answer), (Vector<String>{"Error Dropped Holder||", "Error SaveNote ||"}));
        const String message = MessageOf(answer, "Error SaveNote ||");
        EXPECT_NE(message.find("nodes/Gone"), String::npos) << message.c_str();
        EXPECT_NE(message.find("not saved"), String::npos) << message.c_str();
    }

    TEST_F(ContentValidateSceneTest, ASceneThatWasBuiltWithoutWhatALimitCutsIsAnErrorOfTheSave) {
        // Each file nests the next one, past what a load follows
        for (size_t i = 0; i <= kMaxNodeNestingDepth; ++i) {
            Write(Format("config/nodes/Deep{}.xml", i).c_str(), Format(R"(<node name="Deep" contentVersion="{}"><children><node ref="nodes/Deep{}"/></children></node>)", kContentVersion, i + 1));
        }
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Deep0"/>)"));

        const ContentValidateAnswer answer = Validate();

        const bool reported = eastl::any_of(answer.findings.begin(), answer.findings.end(), [](const ContentFinding& finding) {
            return finding.kind == ContentFindingKind::SaveNote && finding.severity == ContentSeverity::Error && finding.message.find("not saved") != String::npos;
        });
        EXPECT_TRUE(reported);
    }

    TEST_F(ContentValidateSceneTest, APatchOfAReferenceThatFindsNoTargetIsAWarningAtItsNode) {
        WriteNodeFile("Hero", R"(<component type="TransformComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Hero"><patch-remove at-path="components[type=RectComponent]"/></node>)"));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(answer.errors, 0u);
        const String message = MessageOf(answer, "Warning Read Hero||");
        EXPECT_NE(message.find("nodes/Hero"), String::npos) << message.c_str();
        EXPECT_NE(message.find("components[type=RectComponent]"), String::npos) << message.c_str();
    }

    TEST_F(ContentValidateSceneTest, ANestedReferenceThatCannotBeUsedOrApplyIsReportedAtTheNodeOfTheFileThatHoldsIt) {
        WriteNodeFile("Part", R"(<component type="TransformComponent"/>)");
        Write("config/nodes/Hero.xml",
              Format(R"(<node name="Hero" contentVersion="{}"><children><node ref="nodes/Gone"/><node ref="nodes/Part"><patch-remove at-path="children[Nothing]"/></node></children></node>)",
                     kContentVersion));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Hero"/><node name="Plain"><children><node ref="nodes/Lost"/></children></node>)"));

        const ContentValidateAnswer answer = Validate();

        const String dropped = MessageOf(answer, "Error Dropped Hero||");
        EXPECT_NE(dropped.find("nodes/Hero"), String::npos) << dropped.c_str();
        EXPECT_NE(dropped.find("nodes/Gone"), String::npos) << dropped.c_str();
        const String stale = MessageOf(answer, "Warning Read Hero||");
        EXPECT_NE(stale.find("nodes/Part"), String::npos) << stale.c_str();
        EXPECT_NE(stale.find("children[Nothing]"), String::npos) << stale.c_str();
        const String below = MessageOf(answer, "Error Dropped Plain||");
        EXPECT_NE(below.find("nodes/Lost"), String::npos) << below.c_str();
    }

    TEST_F(ContentValidateSceneTest, WhatTheReaderRefusesOrDoesNotKnowStandsAtTheNodeOfTheFile) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
<node name="Hero"/>
<node name="Hero"><components>
  <component type="ContentValidateNoSuchComponent"/>
  <component type="TransformComponent" contentValidateNoSuchKey="1"/>
</components><children><node type="ContentValidateNoSuchNode" name="Under"/></children></node>
)",
                                      R"(contentValidateSceneKey="1")"));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Warning Read ||", "Error Read Hero[1]||", "Error Read Hero[1]||", "Warning Read Hero[1]||"}));
        EXPECT_NE(MessageOf(answer, "Error Read Hero[1]||").find("components[0].type: Unknown factory type: 'ContentValidateNoSuchComponent'"), String::npos);
        EXPECT_NE(String(Call().Result().Raw()).find("children[0].type: Unknown factory type: 'ContentValidateNoSuchNode'"), String::npos);
        EXPECT_NE(MessageOf(answer, "Warning Read Hero[1]||").find("contentValidateNoSuchKey"), String::npos);
        EXPECT_NE(MessageOf(answer, "Warning Read ||").find("contentValidateSceneKey"), String::npos);

        const auto& components = At(_active->GetRootNode().GetChildren(), 1)->GetComponents();
        ASSERT_EQ(components.size(), 2u);
        EXPECT_EQ(components.front()->GetTypeMeta(), IComponent::GetStaticTypeMeta()) << "the message of the finding says what a load makes";
    }

    TEST_F(ContentValidateSceneTest, AnAuthoredNodeUnderAGeneratedOneIsAnError) {
        ASSERT_NO_FATAL_FAILURE(Start(""));
        const IntrusivePtr<SceneNode> made = _active->CreateNode("Made"_intern);
        const IntrusivePtr<SceneNode> kept = _active->CreateNode("Kept"_intern, made.Get());
        kept->SetGenerated(false);

        const ContentValidateAnswer answer = Validate();

        ASSERT_EQ(BriefsOf(answer), Vector<String>{"Error SaveNote Made/Kept||"});
        EXPECT_EQ(answer.findings.front().id, kept->GetRuntimeId());
        EXPECT_FALSE(answer.ok);
    }

    TEST_F(ContentValidateSceneTest, AnInstanceThatASaveWritesInlineIsAWarning) {
        WriteNodeFile("Box", R"(<component type="TransformComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Box"/>)"));
        SceneNode& box = Require(FindNodeBelow(_active->GetRootNode(), "Box"));
        const IntrusivePtr<SceneNode> added = box.AddChild("Added"_intern);
        // Two new children of one name: no reference can say them
        box.AddChild("Added"_intern)->SetGenerated(false);
        const IntrusivePtr<SceneNode> nested = added->AddChild("Nested"_intern);
        added->SetGenerated(false);
        nested->SetGenerated(false);
        // Nor this instance, whose components are not in the order of its file
        WriteNodeFile("Pair", R"(<component type="TransformComponent"/><component type="RectComponent"/>)");
        nested->AddComponent(New<RectComponent>());
        nested->AddComponent(New<TransformComponent>());
        nested->SetSourceRef("nodes/Pair"_intern);

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Warning SaveNote Box||", "Warning SaveNote Box/Added/Nested||"}));
        EXPECT_TRUE(answer.ok);
        EXPECT_EQ(answer.warnings, 2u);
    }

    TEST_F(ContentValidateSceneTest, TheLayoutOfAnAuthoredCanvasIsValidated) {
        ASSERT_NO_FATAL_FAILURE(Start(kCanvas));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Layout Hud|UICanvasComponent|Tiny", "Warning Layout Hud|UICanvasComponent|Orphan"}));
        EXPECT_NE(MessageOf(answer, "Error Layout Hud|UICanvasComponent|Tiny").find("TouchTargetTooSmall at x 10"), String::npos);
        EXPECT_NE(MessageOf(answer, "Warning Layout Hud|UICanvasComponent|Orphan").find("'nowhere'"), String::npos);
    }

    TEST_F(ContentValidateSceneTest, AFindingThatNeedsANamedStateNamesIt) {
        ASSERT_NO_FATAL_FAILURE(Start(kStateCanvas));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), Vector<String>{"Error Layout Hud|UICanvasComponent|Hint"});
        const String message = MessageOf(answer, "Error Layout Hud|UICanvasComponent|Hint");
        EXPECT_NE(message.find("with the state 'shrunk' on"), String::npos) << message.c_str();
    }

    TEST_F(ContentValidateSceneTest, TheLayoutIsMeasuredAtTheReferenceSizeWhateverTheCanvasWasLaidOutFor) {
        ASSERT_NO_FATAL_FAILURE(Start(kMeasuredCanvases));
        UICanvasComponent& canvas = *Require(FindNodeBelow(_active->GetRootNode(), "Hud")).GetComponent<UICanvasComponent>();
        const Vector<String> expected{"Error Layout Hud|UICanvasComponent|Tiny"};

        const ContentValidateAnswer unlaid = Validate();

        EXPECT_EQ(BriefsOf(unlaid), expected);
        EXPECT_FALSE(canvas.GetLayout().HasLayout());
        EXPECT_EQ(canvas.GetWindowVersion(), 0u);
        EXPECT_TRUE(canvas.GetRoot().FindByName("Tiny"_intern)->rect.IsEmpty());
        const String message = MessageOf(unlaid, "Error Layout Hud|UICanvasComponent|Tiny");
        EXPECT_NE(message.find("the shorter side is 20 window units, under minTouchSize"), String::npos) << message.c_str();
        EXPECT_NE(message.find("target of 1280 x 720 at density 1"), String::npos) << message.c_str();

        // A window so small that the fitting button would be too small there
        CoreManager::GetUIEnvironment().SetPixelDensityOverride(3.0f);
        canvas.UpdateLayout(320.0f, 180.0f);
        const UILayoutContext live = canvas.GetLayout().GetContext();
        const uint64_t version = canvas.GetWindowVersion();
        const Rect fits = canvas.GetRoot().FindByName("Fits"_intern)->rect;

        const ContentValidateAnswer small = Validate();
        CoreManager::GetUIEnvironment().SetPixelDensityOverride({});

        EXPECT_EQ(BriefsOf(small), expected);
        EXPECT_EQ(MessageOf(small, "Error Layout Hud|UICanvasComponent|Tiny"), message);
        EXPECT_TRUE(canvas.GetLayout().GetContext() == live);
        EXPECT_EQ(canvas.GetWindowVersion(), version);
        EXPECT_EQ(canvas.GetRoot().FindByName("Fits"_intern)->rect, fits);
    }

    TEST_F(ContentValidateSceneTest, ACanvasThatOnlyTheCheckLaidOutNotesItsWindowAtItsFirstLayout) {
        ASSERT_NO_FATAL_FAILURE(Start(kMeasuredCanvases));
        UICanvasComponent& canvas = *Require(FindNodeBelow(_active->GetRootNode(), "Hud")).GetComponent<UICanvasComponent>();
        static_cast<void>(Validate());

        canvas.UpdateLayout(1280.0f, 720.0f);  // the size of the target

        EXPECT_EQ(canvas.GetWindowVersion(), 1u);
        EXPECT_EQ(canvas.GetWindowView().outputWidth, 1280.0f);
    }

    TEST_F(ContentValidateSceneTest, ASceneViewCanvasIsMeasuredAtTheDefaultViewWhateverViewIsActive) {
        ASSERT_NO_FATAL_FAILURE(StartScenes(Format(
            R"(<scene type="Scene" name="Main" viewWidth="1000" viewHeight="600"><viewVariants><view name="Wide" when="orientation:landscape" width="2000" height="600"/></viewVariants><nodes>{}</nodes></scene>)",
            kSceneViewCanvas)));
        _active->SetViewOverride(0);
        _active->Draw();
        ASSERT_EQ(_active->GetViewWidth(), 2000.0f);

        const ContentValidateAnswer answer = Validate();

        // The element lies inside the active view and outside the default one
        ASSERT_EQ(BriefsOf(answer), Vector<String>{"Error Layout Board|UICanvasComponent|Far"});
        EXPECT_NE(answer.findings.front().message.find("target of 1000 x 600"), String::npos) << answer.findings.front().message.c_str();
    }

    TEST_F(ContentValidateSceneTest, AnUnknownFontFamilyIsAReferenceErrorInEveryTextThatNamesOne) {
        ASSERT_NO_FATAL_FAILURE(Start(kUnknownFamilies));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Reference Label|TextComponent|fontFamily", "Error Reference Hud|UICanvasComponent|elements[0].components[0].fontFamily",
                                                    "Error Reference Hud|UICanvasComponent|elements[1].components[0].fontFamily"}));
        EXPECT_EQ(MessageOf(answer, "Error Reference Label|TextComponent|fontFamily"), "the font family 'Nope' is not in the families of TextConfig.xml");
    }

    TEST_F(ContentValidateSceneTest, AnAbsolutePathOfThisMachineIsAReferenceErrorWhereverTheFileIs) {
        const String texture = String((Root() / "assets/ok.png").View());
        const String sound = String((Root() / "assets/ok.wav").View());
        ASSERT_NO_FATAL_FAILURE(Start(Format(R"(
<node name="Sprite"><components><component type="SpriteRendererComponent" texturePath="{}"/></components></node>
<node name="Voice"><components><component type="AudioSourceComponent" clip="{}"/></components></node>
<node name="Inside"><components><component type="SpriteRendererComponent" texturePath="assets/ok.png"/></components></node>
<node name="Windows"><components><component type="SpriteRendererComponent" texturePath="C:\art\x.png"/></components></node>
)",
                                             texture, sound)));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Reference Sprite|SpriteRendererComponent|texturePath", "Error Reference Voice|AudioSourceComponent|clip",
                                                    "Error Reference Windows|SpriteRendererComponent|texturePath"}));
        const String message = MessageOf(answer, "Error Reference Sprite|SpriteRendererComponent|texturePath");
        EXPECT_TRUE(StringView(message).starts_with("the Texture file '")) << message.c_str();
        EXPECT_TRUE(StringView(message).ends_with("' is outside the content: it is a path of this machine; bring the file in with asset_import and name its path under assets/")) << message.c_str();
        EXPECT_NE(MessageOf(answer, "Error Reference Windows|SpriteRendererComponent|texturePath").find("is outside the content"), String::npos) << "a drive path needs no disk";
    }

    TEST_F(ContentValidateSceneTest, AScreenFileOutsideTheContentIsNotRead) {
        constexpr StringView kFaulty = R"(<screen><elements>
  <element type="UIElement" name="Logo"><components><component type="UIImageComponent" sprite="nowhere"/></components></element>
</elements></screen>)";
        const Path outside = _folder / "outside.ui.xml";
        WriteFile(outside, kFaulty);
        Write("assets/ui/faulty.ui.xml", kFaulty);
        ASSERT_NO_FATAL_FAILURE(Start(Format(R"(
<node name="Inside"><components><component type="UICanvasComponent" source="assets/ui/faulty.ui.xml"/></components></node>
<node name="Outside"><components><component type="UICanvasComponent" source="{}"/></components></node>
)",
                                             outside.View())));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Reference Inside|UICanvasComponent|source", "Error Reference Outside|UICanvasComponent|source"}))
            << "the control: the fault of the screen of the content is found; of the outside one only its path is";
    }

    TEST_F(ContentValidateSceneTest, AKnownOrAnEmptyFontFamilyIsClean) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
<node name="Known"><components><component type="TextComponent" fontFamily="Known"/></components></node>
<node name="Empty"><components><component type="TextComponent"/></components></node>
)"));

        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{});
    }

    TEST_F(ContentValidateSceneTest, AnEmptyFamilyIsCleanWhereTheTableHasNoFamiliesAndANamedOneIsNot) {
        _text.families.clear();
        ASSERT_NO_FATAL_FAILURE(Start(R"(
<node name="Empty"><components><component type="TextComponent"/></components></node>
<node name="Named"><components><component type="TextComponent" fontFamily="Known"/></components></node>
)"));

        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{"Error Reference Named|TextComponent|fontFamily"});
    }

    TEST_F(ContentValidateSceneTest, AFontPathBesideAnUnknownFamilyIsStillReported) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node name="Label"><components><component type="TextComponent" fontPath="assets/ok.ttf" fontFamily="Nope"/></components></node>)"));

        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{"Error Reference Label|TextComponent|fontFamily"});
    }

    TEST_F(ContentValidateSceneTest, ABindingsDocumentThatIsNoConfigIsAReferenceError) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
<node name="Missing"><components><component type="BindingsComponent" document="NoSuchBindings"/></components></node>
<node name="Present"><components><component type="BindingsComponent" document="TextureLibrary"/></components></node>
<node name="Unset"><components><component type="BindingsComponent"/></components></node>
)"));

        const ContentValidateAnswer answer = Validate();

        EXPECT_EQ(BriefsOf(answer), Vector<String>{"Error Reference Missing|BindingsComponent|document"});
        EXPECT_EQ(MessageOf(answer, "Error Reference Missing|BindingsComponent|document"), "the config 'NoSuchBindings' does not exist");
    }

    TEST_F(ContentValidateSceneTest, WithoutTextSettingsTheFamiliesAreOneUncheckedWarning) {
        ASSERT_NO_FATAL_FAILURE(Start(kUnknownFamilies));
        RegisterContentValidateControl(_service, {[this] { return _active; }, [this] { return _provided; }, [this] { return &_library; }});

        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{"Warning Unchecked ||"});
    }

    TEST_F(ContentValidateSceneTest, ASceneConfigOfAnotherContentVersionIsNotRead) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Gone"/>)"));
        const XmlNode root = _configs.GetConfig(ConfigNames::scene);
        ASSERT_TRUE(root.GetPugiNode().attribute(kContentVersionAttribute.data()).set_value(kContentVersion + 1));

        EXPECT_EQ(BriefsOf(Validate()), Vector<String>{"Error Read ||"});
    }

    TEST_F(ContentValidateSceneTest, NothingIsWritten) {
        WriteNodeFile("Box", R"(<component type="TransformComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Start(R"(<!-- kept --><node ref="nodes/Box"/><node ref="nodes/Gone"/>)"));
        _active->CreateNode("New"_intern)->SetGenerated(false);
        const auto before = SceneConfigNow();

        EXPECT_FALSE(Validate().ok);

        EXPECT_EQ(SceneConfigNow(), before);
    }

}  // namespace BECore::Tests
