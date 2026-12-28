// Every number a control method declares takes each of `HostileFloats()`: the call is refused with nothing changed, or what it wrote is finite and reads back.

#include <BECore/AllControlMethods.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/HostileFloats.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestText.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        // Why a number is not sent
        constexpr StringView kServer = "needs an art generation server";
        constexpr StringView kFiles = "writes files of a project; the test of the method has its folder";
        constexpr StringView kWindow = "needs a window or a device";
        constexpr StringView kDocument = "needs an open document";
        constexpr StringView kLoop = "a job that only the frame loop answers";
        constexpr StringView kRepository = "needs the history repository of a project";

        constexpr StringView kNumberMark = "$";

        struct Row {
            StringView method;
            StringView param;
            StringView params;  ///< a request's params with `$` where the number goes; empty when `why` says why none is sent
            StringView why;
        };

        constexpr Row Sent(StringView method, StringView param, StringView params) {
            return {method, param, params, {}};
        }

        constexpr Row Not(StringView method, StringView param, StringView why) {
            return {method, param, {}, why};
        }

        constexpr Row kRows[] = {
            Not("artgen_accept", "seed", kServer),
            Not("artgen_enqueue", "count", kServer),
            Not("artgen_enqueue", "seed", kServer),
            Not("artgen_generate", "count", kServer),
            Not("artgen_generate", "seed", kServer),
            Not("artgen_generate", "maxCost", kServer),
            Not("artgen_inbox", "seed", kServer),
            Not("artgen_more", "count", kServer),
            Not("artgen_more", "seed", kServer),
            Not("artgen_pick", "seed", kServer),
            Sent("asset_list", "limit", R"({"limit":$})"),
            Not("asset_make", "size", kFiles),
            Not("asset_make", "pitch", kFiles),
            Not("asset_make", "seconds", kFiles),
            Sent("audio_set", "volume", R"({"bus":"master","volume":$})"),
            Sent("click_at", "x", R"({"x":$,"y":1})"),
            Sent("click_at", "y", R"({"x":1,"y":$})"),
            Sent("click_at", "which", R"({"x":1,"y":1,"which":$})"),
            Not("device_screenshot", "maxSize", kWindow),
            Not("doc_get", "index", kDocument),
            Not("doc_list_insert", "at", kDocument),
            Not("doc_list_insert", "index", kDocument),
            Not("doc_list_remove", "at", kDocument),
            Not("doc_list_remove", "index", kDocument),
            Not("doc_put", "index", kDocument),
            Not("doc_set", "index", kDocument),
            Not("doc_snapshot", "index", kDocument),
            Sent("drag_at", "x", R"({"x":$,"y":1,"toX":2,"toY":2})"),
            Sent("drag_at", "y", R"({"x":1,"y":$,"toX":2,"toY":2})"),
            Sent("drag_at", "toX", R"({"x":1,"y":1,"toX":$,"toY":2})"),
            Sent("drag_at", "toY", R"({"x":1,"y":1,"toX":2,"toY":$})"),
            Sent("drag_at", "which", R"({"x":1,"y":1,"toX":2,"toY":2,"which":$})"),
            Sent("frame_costs", "limit", R"({"limit":$})"),
            Sent("frame_stats", "frames", R"({"frames":$})"),
            Sent("history", "limit", R"({"limit":$})"),
            Sent("input_action", "value", R"({"name":"NumbersAxis","value":$})"),
            Not("input_play", "dt", kLoop),
            Not("job_status", "wait", kLoop),
            Sent("job_status", "since", R"({"id":"1","since":$})"),
            Sent("list_types", "limit", R"({"limit":$})"),
            Sent("log_since", "mark", R"({"mark":$})"),
            Sent("memory_stats", "frames", R"({"frames":$})"),
            Not("model_make_lods", "levels", kFiles),
            Sent("mouse_move", "dx", R"({"dx":$})"),
            Sent("mouse_move", "dy", R"({"dy":$})"),
            Sent("pool_strings", "frames", R"({"frames":$})"),
            Sent("pool_strings", "limit", R"({"limit":$})"),
            Not("imgui_find", "limit", kWindow),
            Not("project_history", "point", kRepository),
            Not("project_history", "limit", kRepository),
            Not("project_restore", "point", kRepository),
            Sent("redo", "steps", R"({"steps":$})"),
            Not("run_until", "maxFrames", kLoop),
            Not("run_until", "dt", kLoop),
            Sent("scene_add_node", "index", R"({"name":"New","index":$})"),
            Sent("scene_add_node", "layer", R"({"name":"New","layer":$})"),
            Sent("scene_click", "which", R"({"node":"A","which":$})"),
            Sent("scene_duplicate_node", "count", R"({"node":"A","count":$})"),
            Sent("scene_duplicate_node", "columns", R"({"node":"A","count":2,"step":{"x":1,"y":0},"columns":$,"rowStep":{"x":0,"y":1}})"),
            Sent("scene_find", "limit", R"({"component":"TransformComponent","limit":$})"),
            Sent("scene_get", "index", R"({"node":"A","component":"TransformComponent","index":$})"),
            Sent("scene_list_insert", "index", R"({"node":"Hud","component":"UICanvasComponent","index":$,"path":"elements","type":"UIElement"})"),
            Sent("scene_list_insert", "at", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","type":"UIElement","at":$})"),
            Sent("scene_list_remove", "index", R"({"node":"Hud","component":"UICanvasComponent","index":$,"path":"elements","at":0})"),
            Sent("scene_list_remove", "at", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","at":$})"),
            Sent("scene_move_component", "index", R"({"node":"A","component":"ClipProbe","index":$,"to":0})"),
            Sent("scene_move_component", "to", R"({"node":"A","component":"ClipProbe","to":$})"),
            Sent("scene_move_node", "index", R"({"node":"A","parent":null,"index":$})"),
            Sent("scene_pick", "x", R"({"x":$,"y":0.5,"view":"viewport"})"),
            Sent("scene_pick", "y", R"({"x":0.5,"y":$,"view":"viewport"})"),
            Sent("scene_remove_component", "index", R"({"node":"A","component":"ClipProbe","index":$})"),
            Sent("scene_set", "index", R"({"node":"A","component":"TransformComponent","index":$,"path":"x","value":2})"),
            Sent("scene_set_node", "layer", R"({"node":"A","layer":$})"),
            Sent("scene_snapshot", "depth", R"({"depth":$})"),
            Sent("scene_tree", "limit", R"({"limit":$})"),
            Not("screenshot", "maxSize", kWindow),
            Sent("script_log", "mark", R"({"mark":$})"),
            Sent("script_profile", "limit", R"({"limit":$})"),
            Sent("script_state", "index", R"({"node":"A","index":$})"),
            Sent("set_time_scale", "scale", R"({"scale":$})"),
            Not("set_window", "width", kWindow),
            Not("set_window", "height", kWindow),
            Not("set_window", "density", kWindow),
            Not("set_window", "userScale", kWindow),
            Not("step", "frames", kLoop),
            Not("step", "dt", kLoop),
            Not("terrain_edit", "minHeight", kFiles),
            Not("terrain_edit", "maxHeight", kFiles),
            Not("terrain_paint", "minHeight", kFiles),
            Not("terrain_paint", "maxHeight", kFiles),
            Not("terrain_paint", "resolution", kFiles),
            Sent("ui_click", "index", R"({"name":"Plate","index":$})"),
            Sent("ui_click", "at", R"({"name":"Plate","at":$})"),
            Sent("ui_type", "index", R"({"name":"Plate","index":$,"text":"a"})"),
            Sent("undo", "steps", R"({"steps":$})"),
            Not("viewport_screenshot", "maxSize", kWindow),
            Not("walk_to", "speed", kLoop),
            Not("walk_to", "reach", kLoop),
            Not("walk_to", "timeout", kLoop),
            Sent("wheel_at", "x", R"({"x":$,"y":1,"dy":1})"),
            Sent("wheel_at", "y", R"({"x":1,"y":$,"dy":1})"),
            Sent("wheel_at", "dx", R"({"x":1,"y":1,"dx":$})"),
            Sent("wheel_at", "dy", R"({"x":1,"y":1,"dy":$})"),
            Sent("wheel_at", "which", R"({"x":1,"y":1,"dy":1,"which":$})"),
            Sent("zone_allocs", "top", R"({"top":$})"),
        };

        constexpr StringView kNodes = R"(
<node name="A"><components><component type="TransformComponent" x="1"/><component type="ClipProbe"/><component type="VectorProbeComponent"/></components></node>
<node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIPanel" name="Plate" width="30"/></elements></component></components></node>)";

        /// @p number as a request spells it; JSON has no NaN, and an infinity is what `1e999` reads as
        String Spelled(double number) {
            if (std::isinf(number)) {
                return number > 0 ? "1e999" : "-1e999";
            }
            return Format("{}", number);
        }

        String Filled(StringView params, const String& number) {
            const size_t mark = params.find(kNumberMark);
            String text(params.substr(0, mark).data(), mark);
            text += number;
            const StringView rest = params.substr(mark + kNumberMark.size());
            text.append(rest.data(), rest.size());
            return text;
        }

        size_t CountOf(const String& text, StringView part) {
            size_t count = 0;
            for (size_t at = StringView(text).find(part); at != StringView::npos; at = StringView(text).find(part, at + 1)) {
                ++count;
            }
            return count;
        }

        /// The scene of the case with every method that works on it, made anew after a call that changed something
        class Session {
        public:
            Session() {
                XmlDeserializer deserializer;
                EXPECT_TRUE(deserializer.LoadFromString(SceneConfigText(kNodes).c_str()));
                _manager = LoadTestScenes(deserializer);
                EXPECT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                _scene = _manager->GetSceneByName("Main"_intern);
                const auto scene = [this] { return _scene; };
                const auto no = [] { return false; };
                const auto yes = [] { return true; };  // the authoring mode: a new node brings a new name
                RegisterControlBuiltins(_service);
                RegisterSceneControl(_service, scene, yes, &_history);
                RegisterSceneFindControl(_service, scene);
                RegisterSceneNodeControl(_service, scene, &_history);
                RegisterSceneSnapshotControl(_service, scene);
                RegisterSceneStructureControl(_service, scene, yes, _history);
                RegisterSceneComponentsControl(_service, scene, _history);
                RegisterSceneListsControl(_service, scene, _history, yes);
                RegisterScenePickControl(_service, scene, no);
                RegisterSceneClickControl(_service, scene);
                RegisterSceneUndoControl(_service, scene, _history, {&_documents, &_panels, [] { return true; }});
                RegisterFrameCostControl(_service, scene, CoreManager::GetRenderQuality(), CoreManager::GetFrameStats());
                RegisterAudioControl(_service, _audio);
                RegisterProfilerControl(_service);
                RegisterInputControl(_service);
                InputActions bindings;
                InputAxisRow axis;
                axis._axis = "NumbersAxis"_intern;
                axis._negativeKey = "Left";
                axis._positiveKey = "Right";
                bindings._axes.push_back(axis);
                _input.SetBindings(bindings);
                RegisterInputMapControl(_service, _input);
                RegisterScriptControl(_service);
                RegisterPlayControl(_service, CoreManager::GetPlaySession(), CoreManager::GetTime(), [] { return RunMode::Editor; });
                RegisterJobsControl(_service);
                RegisterUIControl(_service);
                _assets = New<AssetInspectorWidget>();
                RegisterAssetFilesControl(_service, *_assets);
            }

            ~Session() {
                UnregisterAssetFilesControl(_service);
                _input.ReleaseAll();
                EngineEnvironment::UseSceneManager({});
            }

            /// Empty when the request has no answer yet
            Optional<ControlReply> Call(StringView method, StringView params) {
                const bool mine = eastl::any_of(_methods.begin(), _methods.end(), [method](const ControlMethodListing& listing) { return StringView(listing.name) == method; });
                ControlService& service = mine ? _service : CoreManager::GetControlService();
                Optional<ControlReply> reply;
                service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply.emplace(StringView(text)); });
                service.Drain();
                return reply;
            }

            void ListMethods() {
                _methods = _service.GetMethods();
            }

            /// The whole authored tree with every field, which holds a `null` where a number is not finite
            String State() {
                const Optional<ControlReply> reply = Call("scene_snapshot", "{}");
                return reply && reply->IsOk() ? RawOf(reply->Result(), "snapshot") : String("no snapshot");
            }

            size_t Steps() const {
                return _history.GetSteps().GetStepCount();
            }

        private:
            ControlService _service;
            Vector<ControlMethodListing> _methods;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneEditHistory _history;
            ContentDocuments _documents;
            EditorDocuments _panels;
            AudioManager _audio;
            InputMap _input;
            IntrusivePtr<AssetInspectorWidget> _assets;
        };

        UniquePtr<Session> NewSession() {
            auto session = MakeUnique<Session>();
            session->ListMethods();
            return session;
        }

        class SceneControlNumbersTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void TearDown() override {
                CoreManager::GetTime().SetTimeScale(1.0);
            }
        };

        /// The call is answered; a refusal leaves the tree and the history as they were, a success leaves no number that is not finite.
        /// Returns true when the tree is no longer the one of a new session
        bool ExpectHeld(Session& session, StringView method, const String& params) {
            const String before = session.State();
            const size_t steps = session.Steps();
            const Optional<ControlReply> reply = session.Call(method, params);
            if (!reply) {
                ADD_FAILURE() << "no answer";
                return true;
            }
            const String after = session.State();
            EXPECT_EQ(CountOf(after, "null"), CountOf(before, "null")) << after.c_str();
            if (reply->IsOk()) {
                // A number that is not finite is written as `null`
                EXPECT_EQ(CountOf(RawOf(reply->View(), "result"), "null"), 0u) << reply->Text().data();
                if (method == "audio_set") {
                    const Optional<ControlReply> state = session.Call("audio_state", "{}");
                    EXPECT_TRUE(state && state->IsOk() && CountOf(RawOf(state->Result(), "levels"), "null") == 0) << params.c_str();
                }
            } else {
                EXPECT_FALSE(reply->ErrorCode().empty());
                EXPECT_EQ(after, before);
                EXPECT_EQ(session.Steps(), steps);
            }
            EXPECT_TRUE(std::isfinite(CoreManager::GetTime().GetTimeScale()));
            return after != before || session.Steps() != steps;
        }

    }  // namespace

    TEST_F(SceneControlNumbersTest, EveryDeclaredNumberHasOneRowAndEveryRowADeclaredNumber) {
        const Vector<RegisteredMethod> methods = RegisteredMethods();
        size_t declared = 0;
        for (const RegisteredMethod& method : methods) {
            for (const ControlParamInfo& param : method.params) {
                if (param.type != "number" && param.type != "integer") {
                    continue;
                }
                ++declared;
                const auto rows = eastl::count_if(std::begin(kRows), std::end(kRows), [&](const Row& row) { return row.method == method.name && row.param == param.name; });
                EXPECT_EQ(rows, 1) << "say what a hostile number does to " << method.name.c_str() << " " << param.name.c_str();
            }
        }
        EXPECT_GT(declared, 0u);
        EXPECT_EQ(declared, std::size(kRows)) << "a row for a param that no method declares";
    }

    TEST_F(SceneControlNumbersTest, ADeclaredNumberIsRefusedOrEndsFinite) {
        UniquePtr<Session> session = NewSession();
        size_t answered = 0;
        for (const Row& row : kRows) {
            if (!row.why.empty()) {
                continue;
            }
            for (const HostileNumber& number : HostileFloats()) {
                if (std::isnan(number.value)) {
                    continue;
                }
                const String params = Filled(row.params, Spelled(number.value));
                SCOPED_TRACE(::testing::Message() << String(row.method).c_str() << " " << params.c_str());
                ++answered;
                if (ExpectHeld(*session, row.method, params)) {
                    session.reset();
                    session = NewSession();
                }
            }
        }
        EXPECT_GT(answered, 0u);
    }

    namespace {

        /// A number inside an `object` or `any` param, which no declaration names
        struct Field {
            StringView component;
            StringView path;
            /// Whether a field of the type holds @p number exactly, so the text `scene_get` prints finds it again
            bool (*exact)(double number);
        };

        bool IsExactFloat(double number) {
            return std::fabs(number) <= std::numeric_limits<float>::max() && static_cast<double>(static_cast<float>(number)) == number;
        }

        const Field kFields[] = {
            {"ClipProbe", "speed", IsExactFloat},
            {"VectorProbeComponent", "wide.x", [](double) { return true; }},
            {"ClipProbe", "count", [](double number) { return number == std::floor(number) && std::fabs(number) <= std::numeric_limits<int32_t>::max(); }},
            {"UICanvasComponent", "elements[0].style.width.value", IsExactFloat},
        };

    }  // namespace

    TEST_F(SceneControlNumbersTest, ASetFieldIsRefusedOrReadsBackAndIsFoundAgain) {
        UniquePtr<Session> session = NewSession();
        size_t found = 0;
        for (const Field& field : kFields) {
            const StringView node = field.component == "UICanvasComponent" ? "Hud" : "A";
            for (const HostileNumber& number : HostileFloats()) {
                if (std::isnan(number.value)) {
                    continue;
                }
                const String target = Format(R"("node":"{}","component":"{}")", node, field.component);
                const String params = Format(R"({{{},"path":"{}","value":{}}})", target, field.path, Spelled(number.value));
                SCOPED_TRACE(params.c_str());
                const bool changed = ExpectHeld(*session, "scene_set", params);

                const Optional<ControlReply> read = session->Call("scene_get", Format(R"({{{},"path":"{}"}})", target, field.path));
                ASSERT_TRUE(read && read->IsOk());
                const String value = RawOf(read->Result(), "value");
                EXPECT_NE(value, "null");
                // Only a value exact in the field's type: `scene_find` compares a float field as a double (bugs-win1, w6-scene-control-2)
                if (changed && field.exact(number.value) && field.component != "UICanvasComponent") {
                    const Optional<ControlReply> search = session->Call("scene_find", Format(R"({{"component":"{}","field":"{}","value":{}}})", field.component, field.path, value));
                    ASSERT_TRUE(search && search->IsOk());
                    EXPECT_TRUE(Contains(RawOf(search->Result(), "nodes"), R"("A")")) << value.c_str();
                    ++found;
                }
                if (changed) {
                    session.reset();
                    session = NewSession();
                }
            }
        }
        EXPECT_GT(found, 0u);
    }

    TEST_F(SceneControlNumbersTest, ANumberInsideAComponentAnElementOrAStepIsRefusedOrEndsFinite) {
        const struct {
            StringView method;
            StringView params;
            bool step = false;
        } rows[] = {
            {"scene_add_node", R"({"name":"New","components":[{"type":"TransformComponent","x":$}]})"},
            {"scene_add_node", R"({"name":"New","components":[{"type":"VectorProbeComponent","wide":{"x":$,"y":0,"z":0}}]})"},
            {"scene_list_insert", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","value":{"type":"UIElement","width":$}})"},
            {"scene_duplicate_node", R"({"node":"A","step":{"x":$,"y":0},"count":1})", true},
            {"scene_duplicate_node", R"({"node":"A","step":{"x":1,"y":0},"count":1,"columns":1,"rowStep":{"x":0,"y":$}})", true},
        };
        UniquePtr<Session> session = NewSession();
        for (const auto& row : rows) {
            for (const HostileNumber& number : HostileFloats()) {
                // A step past a float, or two of the largest one, makes an infinite position (bugs-win1, w6-scene-control-3)
                if (std::isnan(number.value) || (row.step && std::isfinite(number.value) && std::fabs(number.value) > std::numeric_limits<float>::max())) {
                    continue;
                }
                const String params = Filled(row.params, Spelled(number.value));
                SCOPED_TRACE(::testing::Message() << String(row.method).c_str() << " " << params.c_str());
                if (ExpectHeld(*session, row.method, params)) {
                    session.reset();
                    session = NewSession();
                }
            }
        }
    }

}  // namespace BECore::Tests
