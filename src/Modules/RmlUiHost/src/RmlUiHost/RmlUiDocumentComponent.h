#pragma once

#include <BECore/Input/UIInput.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/UI/UICanvasSeam.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/EventListener.h>
#include <RmlUiHost/RmlUiFileInterface.h>
#include <RmlUiHost/RmlUiVarsDefinition.h>

namespace Rml {

    class Context;
    class ElementDocument;

}  // namespace Rml

namespace BECore {

    class IRenderer;

    /**
     * @brief A scene component that draws one RmlUi document (HTML-like markup and CSS-like styles in `.rml` / `.rcss`) and routes the mouse to it.
     *
     * One of the ways to author a screen (`src/Modules/BECore/UI/AuthoringDecision.md`): the document has a DOM and a layout engine of its own, so it is not
     * a UIElement tree, and the scene editor, the validator and the control API's tree do not see into it. What it shares with a UICanvasComponent is the seam:
     * the same space / scale mode / safe area fields resolve to a rect and a scale with UICanvasScaler; it is drawn in the scene's draw order; it registers with UIInput in
     * the same order and consumes a mouse event that lands on an element; a `data-action` attribute on an element (a `<button>`) emits `InputEvents::ActionEvent` on click;
     * and the variables of CoreManager::GetUIVars() are readable in the document as `{{vars.name}}`.
     *
     * **Units.** The context is the size of the resolved rect in output pixels and its density-independent pixel ratio is the canvas scale, so `1dp` is one UI unit (what a
     * px is in a UICanvasComponent screen) and text is rasterised at its final size. A document sized in `dp` and `%` follows the scaler like the other front-ends do.
     * `@media` queries see the context in pixels.
     *
     * **Input.** Everything under the pointer takes the event, including `body`: a wrapper that must let clicks through says `pointer-events: none`, the same decision
     * the HTML front-end makes with its "a group takes clicks only with a background" rule. A `click` is queued by the listener and the action is emitted after RmlUi has
     * finished with the event, because a handler may switch scenes and destroy this component.
     *
     * **Hot reload.** A document that comes from `source` notes the files it read (the `.rml`, its `.rcss`, templates) and every `UISettings::hotReloadInterval` seconds
     * of game time the draw calls ReloadIfChanged(). RmlUi's parser takes nearly any text for a document, so a typo in markup shows on screen (and in the log), it does not fail the load.
     * Not reloaded: images and fonts, and a document from SetMarkup().
     *
     * **Frames on demand.** RmlUi runs its animations and transitions by itself and says nothing about them, so a component that has a document keeps
     * the main loop at the full rate.
     */
    class RmlUiDocumentComponent : public IComponent, public IUIInputHandler {
        BE_CLASS(RmlUiDocumentComponent, ICON = file - code, CATEGORY = ui)
    public:
        RmlUiDocumentComponent() = default;
        ~RmlUiDocumentComponent() override;

        BE_REFLECT_FIELD CanvasSpace _space = CanvasSpace::Screen;
        BE_REFLECT_FIELD CanvasScaleMode _scaleMode = CanvasScaleMode::ScaleWithScreen;
        BE_REFLECT_FIELD float _referenceWidth = 1280.0f;
        BE_REFLECT_FIELD float _referenceHeight = 720.0f;
        BE_REFLECT_FIELD float _match = 0.5f;
        BE_REFLECT_FIELD float _minScale = 0.25f;
        BE_REFLECT_FIELD float _maxScale = 8.0f;
        BE_REFLECT_FIELD bool _useSafeArea = false;
        BE_REFLECT_FIELD bool _extendToOutput =
            false;  ///< SceneView only, as on UICanvasComponent: the context covers the whole output (minus the safe area), so the document also lays out the bars around the view
        BE_REFLECT_FIELD bool _modal = false;
        BE_REFLECT_FIELD bool _visible = true;
        BE_REFLECT_FIELD bool _inputEnabled = true;

        /// The document to load, a virtual path such as `assets/ui/menu.rml`. Empty: the document comes from SetMarkup()
        BE_REFLECT_FIELD PoolString _source;

        void Initialize() override;
        void OnAttached() override;
        void OnDraw() override;

        bool OnMouseButtonDown(const SDL_MouseButtonEvent& event) override;
        bool OnMouseButtonUp(const SDL_MouseButtonEvent& event) override;
        bool OnMouseMotion(const SDL_MouseMotionEvent& event) override;
        bool OnMouseWheel(const SDL_MouseWheelEvent& event) override;
        void OnPointerLeave(uint32_t which) override;
        /// A modal document keeps a Back from the screens under it
        [[nodiscard]] bool BlocksBack() const override {
            return _modal && TakesInput();
        }

        /// Replaces the document with this markup (tests, generated screens). @return false when RmlUi refused it; the old document stays then, as after a failed Reload()
        BE_CPP_ONLY("tools and tests: a document of generated markup") bool SetMarkup(const String& markup);

        /// Loads the document of `source` again now, replacing the one on screen (the data model and the component's fields stay; the state of the old document's elements, such as hover, does not).
        /// The old document stays when the new one cannot be loaded. @return true when a new document is in place; false also for a component without a `source`
        BE_CPP_ONLY("tools and tests: loads the document again") bool Reload();

        /// Reload() when a file the document was made of changed since it was read. @return true when a new document replaced the old one
        BE_CPP_ONLY("engine: its own hot reload") bool ReloadIfChanged();

        /// Lays the document out for an output of this size and runs the data-model update, as the next draw would, without drawing. For a test that reads the boxes
        BE_CPP_ONLY("tools and tests: the boxes without a draw") void UpdateLayout(float outputWidth, float outputHeight);

        BE_CPP_ONLY("a call carries no Rml::Context") [[nodiscard]] Rml::Context* GetContext() const {
            return _context;
        }
        BE_CPP_ONLY("a call carries no Rml::ElementDocument") [[nodiscard]] Rml::ElementDocument* GetDocument() const {
            return _document;
        }

        /// Where the top-left corner of the context is in output pixels, and its size in pixels, as of the last layout
        BE_CPP_ONLY("tools and tests: the boxes of the last layout") [[nodiscard]] float GetOriginX() const {
            return _originX;
        }
        BE_CPP_ONLY("tools and tests: the boxes of the last layout") [[nodiscard]] float GetOriginY() const {
            return _originY;
        }
        BE_CPP_ONLY("tools and tests: the boxes of the last layout") [[nodiscard]] int GetContextWidth() const {
            return _width;
        }
        BE_CPP_ONLY("tools and tests: the boxes of the last layout") [[nodiscard]] int GetContextHeight() const {
            return _height;
        }

        BE_CPP_ONLY("engine: the input order") [[nodiscard]] int GetInputOrder() const {
            return _input.GetOrder();
        }

    protected:
        /// A document that goes to sleep takes its pointer back and forgets the buttons it took
        void OnEnabledChanged() override;

    private:
        /// Queues the `data-action` of the clicked element
        class ActionListener final : public Rml::EventListener {
        public:
            void ProcessEvent(Rml::Event& event) override;
            Vector<PoolString> pending;
        };

        [[nodiscard]] bool TakesInput() const;
        /// Takes the pointer out of the context and forgets the buttons the document took, so nothing stays hovered or pressed
        void DropPointer();
        bool CreateContext();
        void DestroyContext();
        void AttachDocument(Rml::ElementDocument* document);

        /// Loads `source` and notes the files it read in `_watched`, also when the load fails (a file that is mended later is then noticed)
        [[nodiscard]] Rml::ElementDocument* LoadSource();

        /// ReloadIfChanged() at the pace of `UISettings::hotReloadInterval`
        void PollFiles();
        void SyncVars();
        void FlushActions();

        /// Moves the pointer of the context to an output position. @return true when the pointer is over something that takes the event
        bool MovePointer(float outputX, float outputY);

        Rml::Context* _context = nullptr;
        Rml::ElementDocument* _document = nullptr;
        FrameToken _frameToken;  // held while there is a document
        Rml::String _contextName;
        Rml::DataModelHandle _varsModel;
        RmlUiVarsDefinition _vars;
        uint64_t _varsVersion = 0;
        ActionListener _listener;
        bool _holdsRuntime = false;
        bool _extendWarned = false;  // the ignored `extendToOutput` of a Screen or World document was reported

        Vector<RmlUiFileStamp> _watched;
        double _lastPollTime = -std::numeric_limits<double>::infinity();

        float _originX = 0.0f;
        float _originY = 0.0f;
        float _scale = 1.0f;
        int _width = 0;
        int _height = 0;

        UICanvasInput _input;
    };

}  // namespace BECore
