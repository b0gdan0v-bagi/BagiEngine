#pragma once

// The ViewportWidget of the harness beside a SceneEditorWidget, over nodes that overlap: a press in the viewport reaches the selection and the selection comes back to the viewport, as in the editor.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/ViewportWidgetHarness.h>
#include <Common/ControlTestSupport.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>

namespace BECore::Tests {

    /// Bottom, Middle and Top share their middle at (400, 400) of the target, each smaller than the one under it; Aside is off on its own, Locked takes no drag and the canvas Hud, under them all, is
    /// empty
    inline constexpr const char* kOverlapScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Bottom"><components>
      <component type="TransformComponent" x="300" y="300"/><component type="RectComponent" width="200" height="200"/><component type="QuadRendererComponent"/>
    </components></node>
    <node name="Middle"><components>
      <component type="TransformComponent" x="320" y="320"/><component type="RectComponent" width="160" height="160"/><component type="QuadRendererComponent"/>
    </components></node>
    <node name="Top"><components>
      <component type="TransformComponent" x="340" y="340"/><component type="RectComponent" width="120" height="120"/><component type="QuadRendererComponent"/>
    </components></node>
    <node name="Aside"><components>
      <component type="TransformComponent" x="600" y="100"/><component type="RectComponent" width="80" height="80"/><component type="QuadRendererComponent"/>
    </components></node>
    <node name="Locked"><components>
      <component type="TransformComponent" x="100" y="100"/><component type="RectComponent" width="80" height="80"/><component type="QuadRendererComponent"/>
    </components></node>
    <node name="Hud" layer="-1"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    class ViewportEditorHarness : public ViewportWidgetHarness {
    protected:
        [[nodiscard]] const char* ScenesXml() const override {
            return kOverlapScenesXml;
        }

        void SetUp() override {
            CoreManager::GetSceneEditHistory().Clear();
            ViewportWidgetHarness::SetUp();
            Node("Locked")->SetEditorFlags(EditorFlags::Locked);
            _editor = New<SceneEditorWidget>();
            _editor->SetControlService(_service);
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_editor->Initialize(widgetConfig));
            Frames(3);
        }

        void TearDown() override {
            _editor.Reset();
            ViewportWidgetHarness::TearDown();
            CoreManager::GetSceneEditHistory().Clear();
        }

        void UpdateOtherWidgets() override {
            if (_editor) {
                ImGui::SetNextWindowPos(kEditorWindowPos, WindowPlacement());
                _editor->Update();
            }
        }

        SceneNode* Node(const char* name) const {
            return FindNodeBelow(_scenes->GetActiveScene()->GetRootNode(), name);
        }

        /// The place on the screen of a point of the target, while the camera has not moved
        ImVec2 At(float x, float y) const {
            return {_imageMin.x + x, _imageMin.y + y};
        }

        void Click(ImVec2 at) {
            MouseMoveTo(at);
            MouseButton(true);
            MouseButton(false);
            Frames(2);
        }

        /// The names of the selected nodes, the primary last, joined by a space
        String Selected() const {
            String names;
            for (const auto& node : _editor->ReadSelection().nodes) {
                if (!names.empty()) {
                    names += " ";
                }
                names += node.name;
            }
            return names;
        }

        Vec2 PositionOf(const char* name) const {
            return Node(name)->GetComponent<TransformComponent>()->GetPosition2D();
        }

        static constexpr ImVec2 kEditorWindowPos{820.0f, 0.0f};  // beside the viewport's window

        ControlService _service;
        IntrusivePtr<SceneEditorWidget> _editor;
    };

}  // namespace BECore::Tests
