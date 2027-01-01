// The text of `script_guide` (LuauHost/ScriptGuide) over a small hand-made schema; the method over a ControlService is in ScriptControlTest.cpp

#include <BECore/Control/SchemaAnswers.h>
#include <BECore/Format/Format.h>
#include <Common/ScratchScopeFixture.h>
#include <LuauHost/ScriptGuide.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Desc = IntrusivePtr<TypeSchemaDesc>;

        /// Over the limit of one answer as lines of the index
        constexpr size_t kManyComponents = 4000;

        Desc Kind(StringView kind) {
            Desc desc = New<TypeSchemaDesc>();
            desc->kind = TextView(kind);
            return desc;
        }

        Desc Named(StringView kind, StringView object) {
            Desc desc = Kind(kind);
            desc->object = TextView(object);
            return desc;
        }

        Desc Holding(StringView kind, Desc element, Desc key = {}) {
            Desc desc = Kind(kind);
            desc->element = std::move(element);
            desc->key = std::move(key);
            return desc;
        }

        Desc EnumOf(std::initializer_list<StringView> names) {
            Desc desc = Kind("enum");
            ArenaVector<TextView> values;
            for (const StringView name : names) {
                values.push_back(TextView(name));
            }
            desc->values = std::move(values);
            return desc;
        }

        TypeSchemaField Field(StringView name, Desc type) {
            TypeSchemaField field;
            field.name = TextView(name);
            field.type = std::move(type);
            return field;
        }

        TypeSchemaMethod Method(StringView name, std::initializer_list<Pair<StringView, Desc>> params, Desc result, bool callable = true) {
            TypeSchemaMethod method;
            method.name = TextView(name);
            method.callable = callable;
            method.result = std::move(result);
            for (const auto& [paramName, type] : params) {
                TypeSchemaParam& param = method.params.emplace_back();
                param.name = TextView(paramName);
                param.type = type;
            }
            return method;
        }

        TypeSchemaEntry& Add(SchemaAnswer& schema, StringView name, StringView parent = {}) {
            TypeSchemaEntry& entry = schema.types.emplace_back();
            entry.name = TextView(name);
            if (!parent.empty()) {
                entry.parent = TextView(parent);
            }
            return entry;
        }

        void AddRoot(SchemaAnswer& schema, StringView name, StringView type = {}) {
            TypeSchemaRoot& root = schema.roots.emplace_back();
            root.name.assign(name.begin(), name.end());
            if (!type.empty()) {
                root.type = TextView(type);
            }
        }

        void AddEvent(SchemaAnswer& schema, StringView name) {
            schema.events.emplace_back().name = TextView(name);
        }

        void AddFactory(SchemaAnswer& schema, StringView base, std::initializer_list<StringView> derived) {
            TypeSchemaFactory& factory = schema.factories.emplace_back();
            factory.base = TextView(base);
            for (const StringView name : derived) {
                factory.derived.push_back(TextView(name));
            }
        }

        SchemaAnswer MakeSchema() {
            SchemaAnswer schema;
            AddRoot(schema, "empty");
            AddRoot(schema, "game", "Game");
            AddEvent(schema, "ActionEvent");
            AddEvent(schema, "TickEvent");
            AddFactory(schema, "IComponent", {"DoorComponent", "SlidingDoor", "TickerComponent"});
            AddFactory(schema, "IWidget", {"HudWidget"});

            TypeSchemaEntry& component = Add(schema, "IComponent");
            component.fields.push_back(Field("enabled", Kind("bool")));
            component.fields.back().attributes.hidden = true;

            TypeSchemaEntry& door = Add(schema, "DoorComponent", "IComponent");
            door.fields.push_back(Field("width", Kind("float")));
            door.fields.back().attributes.readonly = true;
            door.fields.back().attributes.tooltip = TextView("  The width,\n  in pixels ");
            door.fields.push_back(Field("mode", EnumOf({"Closed", "Open"})));
            door.fields.push_back(Field("tags", Holding("list", Holding("optional", Kind("string")))));
            door.fields.push_back(Field("links", Holding("map", Kind("int32"), Kind("string"))));
            door.fields.push_back(Field("target", Named("pointer", "Nowhere")));
            door.fields.push_back(Field("tint", Named("opaque", "Color")));
            door.fields.push_back(Field("Toggle", Kind("bool")));
            door.methods.push_back(Method("Move", {{"end", Named("opaque", "Vec3")}, {"self", Holding("optional", Kind("double"))}}, Kind("bool")));
            door.methods.push_back(Method("Push", {{"other", Named("object", "DoorComponent")}}, Kind("void")));
            door.methods.push_back(Method("Toggle", {}, Kind("void")));
            door.methods.push_back(Method("Secret", {}, Kind("void"), false));

            Add(schema, "SlidingDoor", "DoorComponent").fields.push_back(Field("speed", Kind("float")));
            Add(schema, "TickerComponent", "IComponent");
            TypeSchemaEntry& action = Add(schema, "ActionEvent");
            action.fields.push_back(Field("action", Kind("string")));
            action.fields.push_back(Field("value", Kind("string")));
            Add(schema, "TickEvent");
            Add(schema, "Game");
            Add(schema, "HudWidget");
            return schema;
        }

        using ScriptGuideTest = ScratchScopeFixture;

    }  // namespace

    TEST_F(ScriptGuideTest, TheIndexNamesTheRootsTheEventsAndTheComponentsWithTheFieldsAScriptSees) {
        const Array<PoolString, 2> actions = {"Jump"_intern, "Fire"_intern};

        const auto text = MakeScriptGuide(MakeSchema(), "", actions);

        ASSERT_TRUE(text.has_value());
        EXPECT_EQ(*text,
                  "## This app's API\n"
                  "\n"
                  "Call script_guide with `type` for the types of the fields and the methods of one of these, or of a type they name.\n"
                  "\n"
                  "### Roots of `bagi.root(name)`\n"
                  "\n"
                  "- empty: (no object while the scene is edited, so no type here; list_types with base IApp names the apps)\n"
                  "- game: Game\n"
                  "\n"
                  "### Global events of `self:on(name, handler)`, with the fields of `event`\n"
                  "\n"
                  "- ActionEvent: action, value\n"
                  "- TickEvent: (no fields)\n"
                  "\n"
                  "### `bagi.store`: values kept between launches\n"
                  "\n"
                  "---@class storelib\n"
                  "bagi.store = {}\n"
                  "\n"
                  "---The value kept under the name, else the default.\n"
                  "---@param name string\n"
                  "---@param default? any\n"
                  "---@return any\n"
                  "function bagi.store.get(name, default) end\n"
                  "\n"
                  "---Keeps the value between launches; nil removes it.\n"
                  "---@param name string\n"
                  "---@param value boolean|number|string|nil\n"
                  "function bagi.store.set(name, value) end\n"
                  "\n"
                  "---Removes every value.\n"
                  "function bagi.store.clear() end\n"
                  "\n"
                  "### The action map: `input` is what is held, and a press is the event `ActionEvent`\n"
                  "\n"
                  "---@class inputlib\n"
                  "input = {}\n"
                  "\n"
                  "---Whether the action is held.\n"
                  "---@param action string\n"
                  "---@return boolean\n"
                  "function input:down(action) end\n"
                  "\n"
                  "---The value of the axis, from -1 to 1. A mouse axis (`mouse` in InputActions) is instead the units the mouse moved in the last frame: do not multiply it by dt.\n"
                  "---@param axis string\n"
                  "---@return number\n"
                  "function input:axis(axis) end\n"
                  "\n"
                  "---Asks to hide and lock the cursor, for mouse look; a pause or a lost focus only suspends it. In the editor it takes a click on the Viewport.\n"
                  "function input:captureCursor() end\n"
                  "\n"
                  "---Gives the cursor back.\n"
                  "function input:releaseCursor() end\n"
                  "\n"
                  "Actions: Jump, Fire\n"
                  "Axes: (none)\n"
                  "\n"
                  "### `bagi.vars`: the UI variables, which a `{name}` in a text and the `bind` of a control read\n"
                  "\n"
                  "---@class varslib\n"
                  "bagi.vars = {}\n"
                  "\n"
                  "---The variable's text, else the default.\n"
                  "---@param name string\n"
                  "---@param default? any\n"
                  "---@return any\n"
                  "function bagi.vars.get(name, default) end\n"
                  "\n"
                  "---Writes the variable; nil removes it.\n"
                  "---@param name string\n"
                  "---@param value string|number|boolean|nil\n"
                  "function bagi.vars.set(name, value) end\n"
                  "\n"
                  "### `bagi.audio`, `bagi.theme`, `bagi.quality` and `bagi.takeBack`: the sound levels, the UI theme, the 3D quality and Back\n"
                  "\n"
                  "---@class audiolib\n"
                  "bagi.audio = {}\n"
                  "\n"
                  "---The slider position, 0 to 1, of the level \"master\", \"sfx\", \"music\" or \"ui\".\n"
                  "---@param bus string\n"
                  "---@return number\n"
                  "function bagi.audio.volume(bus) end\n"
                  "\n"
                  "---Sets the slider position of the level; a number past 0 to 1 is clamped.\n"
                  "---@param bus string\n"
                  "---@param level number\n"
                  "function bagi.audio.setVolume(bus, level) end\n"
                  "\n"
                  "---@param bus string\n"
                  "---@return boolean\n"
                  "function bagi.audio.muted(bus) end\n"
                  "\n"
                  "---@param bus string\n"
                  "---@param muted boolean\n"
                  "function bagi.audio.setMuted(bus, muted) end\n"
                  "\n"
                  "---@class themelib\n"
                  "bagi.theme = {}\n"
                  "\n"
                  "---The current UI theme; \"\" in an app with no themes.\n"
                  "---@return string\n"
                  "function bagi.theme.get() end\n"
                  "\n"
                  "---Switches the UI theme, one of config/UIThemes.xml.\n"
                  "---@param name string\n"
                  "function bagi.theme.set(name) end\n"
                  "\n"
                  "---@class qualitylib\n"
                  "bagi.quality = {}\n"
                  "\n"
                  "---The quality level of the 3D picture: \"low\", \"medium\" or \"high\".\n"
                  "---@return string\n"
                  "function bagi.quality.get() end\n"
                  "\n"
                  "---Sets how much of what a 3D scene asks for is drawn: \"low\", \"medium\" or \"high\".\n"
                  "---@param name string\n"
                  "function bagi.quality.set(name) end\n"
                  "\n"
                  "---In a handler of BackEvent: takes the Back, so that nothing else answers it and the app does not quit. False outside one and when another took it first.\n"
                  "---@return boolean\n"
                  "function bagi.takeBack() end\n"
                  "\n"
                  "### `bagi.turn`: turns in degrees\n"
                  "\n"
                  "---@class turnlib\n"
                  "bagi.turn = {}\n"
                  "\n"
                  "---A turn as a quaternion, from degrees: a number is a turn about Z (clockwise on a 2D screen), a vector the angles x, y, z. A `Quat` field takes the number or the vector itself.\n"
                  "---@param degrees number|vector\n"
                  "---@return Quat\n"
                  "function bagi.turn.of(degrees) end\n"
                  "\n"
                  "---The turn of the degrees about the axis; a zero axis gives no turn.\n"
                  "---@param axis vector\n"
                  "---@param degrees number\n"
                  "---@return Quat\n"
                  "function bagi.turn.about(axis, degrees) end\n"
                  "\n"
                  "---The turn b, then a.\n"
                  "---@param a Quat\n"
                  "---@param b Quat\n"
                  "---@return Quat\n"
                  "function bagi.turn.mul(a, b) end\n"
                  "\n"
                  "### `bagi.charts`: the named series and grids that a chart component draws\n"
                  "\n"
                  "---@class chartslib\n"
                  "bagi.charts = {}\n"
                  "\n"
                  "---Appends a point to the series of that name, which is made when there is none.\n"
                  "---@param name string\n"
                  "---@param x number\n"
                  "---@param y number\n"
                  "function bagi.charts.add(name, x, y) end\n"
                  "\n"
                  "---Keeps the newest n points of the series, now and from now on; the series is made when there is none.\n"
                  "---@param name string\n"
                  "---@param n integer\n"
                  "function bagi.charts.limit(name, n) end\n"
                  "\n"
                  "---Drops the points of the series and the values of the grid of that name; with no name, every series with its limit and every grid.\n"
                  "---@param name? string\n"
                  "function bagi.charts.clear(name) end\n"
                  "\n"
                  "---Makes the grid of values of that name, or resizes it: another size empties it. x0, x1, y0 and y1, all or none, say what part of the chart it covers.\n"
                  "---@param name string\n"
                  "---@param columns integer\n"
                  "---@param rows integer\n"
                  "---@param x0? number\n"
                  "---@param x1? number\n"
                  "---@param y0? number\n"
                  "---@param y1? number\n"
                  "function bagi.charts.grid(name, columns, rows, x0, x1, y0, y1) end\n"
                  "\n"
                  "---Sets one cell of a grid that was made. Column and row count from 1, row 1 at the bottom.\n"
                  "---@param name string\n"
                  "---@param column integer\n"
                  "---@param row integer\n"
                  "---@param value number\n"
                  "function bagi.charts.cell(name, column, row, value) end\n"
                  "\n"
                  "### `bagi.sheet`: the values of the calculation sheets\n"
                  "\n"
                  "---@class sheetlib\n"
                  "bagi.sheet = {}\n"
                  "\n"
                  "---The number of a row of a calculation sheet, in the row's unit. The name is <Sheet>.<name>.\n"
                  "---@param name string\n"
                  "---@return number\n"
                  "function bagi.sheet.get(name) end\n"
                  "\n"
                  "---The limits of the row: ok for all of them, and min and max with bound, margin, ok and factor where the row has them.\n"
                  "---@param name string\n"
                  "---@return {ok: boolean, min: table?, max: table?}\n"
                  "function bagi.sheet.check(name) end\n"
                  "\n"
                  "### Scene nodes (`ScriptSelf` is the `self` of a script)\n"
                  "\n"
                  "---A node of the scene, from `self:node`, `self:spawn`, `self:clone`, a `node` field or an event (`node` of ActionEvent, `other` of TouchEvent). Once it is removed, only `exists` "
                  "answers.\n"
                  "---@class ScriptNode\n"
                  "---@field name string # read-only\n"
                  "---@field layer integer\n"
                  "---@field visible boolean\n"
                  "local ScriptNode = {}\n"
                  "\n"
                  "---The component of that type of the node, nil when there is none; with `script`, the ScriptComponent of that file.\n"
                  "---@generic T\n"
                  "---@param type `T`\n"
                  "---@param script? string\n"
                  "---@return T|nil\n"
                  "function ScriptNode:component(type, script) end\n"
                  "\n"
                  "---The node at the path below this one, this one for \"\", nil when there is none.\n"
                  "---@param path string\n"
                  "---@return ScriptNode|nil\n"
                  "function ScriptNode:node(path) end\n"
                  "\n"
                  "---The node above this one, nil for the root.\n"
                  "---@return ScriptNode|nil\n"
                  "function ScriptNode:parent() end\n"
                  "\n"
                  "---The nodes right below this one, in their order.\n"
                  "---@return ScriptNode[]\n"
                  "function ScriptNode:children() end\n"
                  "\n"
                  "---Where a point of the node's box is in the scene, its top left corner by default; nil without a TransformComponent.\n"
                  "---@param point? vector\n"
                  "---@return vector|nil\n"
                  "function ScriptNode:worldPosition(point) end\n"
                  "\n"
                  "---False once the node is removed, never an error.\n"
                  "---@return boolean\n"
                  "function ScriptNode:exists() end\n"
                  "\n"
                  "---Removes the node and what is below it: gone for scripts at once.\n"
                  "function ScriptNode:remove() end\n"
                  "\n"
                  "---Its own node, or the one at the path from the scene's root (\"\" the root), nil when there is none.\n"
                  "---@param path? string\n"
                  "---@return ScriptNode|nil\n"
                  "function ScriptSelf:node(path) end\n"
                  "\n"
                  "---A new node of a node file such as \"nodes/Bullet\", the last child of the parent; it is never saved.\n"
                  "---@param file string\n"
                  "---@param parent string|ScriptNode\n"
                  "---@param name? string\n"
                  "---@return ScriptNode\n"
                  "function ScriptSelf:spawn(file, parent, name) end\n"
                  "\n"
                  "---The same of a copy of a node of the scene.\n"
                  "---@param source string|ScriptNode\n"
                  "---@param parent string|ScriptNode\n"
                  "---@param name? string\n"
                  "---@return ScriptNode\n"
                  "function ScriptSelf:clone(source, parent, name) end\n"
                  "\n"
                  "---Calls `handler(self, ...)` at each `emit` of the name by a script of the scene, its own included.\n"
                  "---@param name string\n"
                  "---@param handler fun(self: any, ...: any)\n"
                  "function ScriptSelf:listen(name, handler) end\n"
                  "\n"
                  "---Calls the listeners of the name with the values before it returns; a script that has not started yet hears nothing.\n"
                  "---@param name string\n"
                  "---@param ... any\n"
                  "function ScriptSelf:emit(name, ...) end\n"
                  "\n"
                  "---Calls a function of the first script of the node that has it, which starts first if it has not, and gives all its results.\n"
                  "---@param method string\n"
                  "---@param ... any\n"
                  "---@return any ...\n"
                  "function ScriptNode:call(method, ...) end\n"
                  "\n"
                  "---The same of the script of the node that runs that file.\n"
                  "---@param script string\n"
                  "---@param method string\n"
                  "---@param ... any\n"
                  "---@return any ...\n"
                  "function ScriptNode:callScript(script, method, ...) end\n"
                  "\n"
                  "---The first UI element of that name of the canvas of the node, nil when there is none.\n"
                  "---@param name string\n"
                  "---@return UIElement|nil\n"
                  "function ScriptNode:element(name) end\n"
                  "\n"
                  "---The same of the canvas of its own node.\n"
                  "---@param name string\n"
                  "---@return UIElement|nil\n"
                  "function ScriptSelf:element(name) end\n"
                  "\n"
                  "---The object of the scene's system of that type, nil while the scene has made none.\n"
                  "---@generic T\n"
                  "---@param name `T`\n"
                  "---@return T|nil\n"
                  "function ScriptSelf:sceneSystem(name) end\n"
                  "\n"
                  "### Components of `self:component(name)` and `self:find(path, name)`, with their fields\n"
                  "\n"
                  "- DoorComponent: width, mode, tags, links, target, tint, Toggle\n"
                  "- SlidingDoor: width, mode, tags, links, target, tint, Toggle, speed\n"
                  "- TickerComponent: (no fields)\n");
    }

    TEST_F(ScriptGuideTest, AGameWithCanvasesHasTheElementsAndTheirPathsBeforeTheComponents) {
        SchemaAnswer schema = MakeSchema();
        AddFactory(schema, "UIElement", {"UIElement", "UIPanel"});
        AddFactory(schema, "UIComponent", {"UITextComponent"});
        Add(schema, "UICanvasComponent", "IComponent");
        Add(schema, "UITextComponent").fields.push_back(Field("textColor", Kind("string")));

        const auto text = MakeScriptGuide(schema, "");

        ASSERT_TRUE(text.has_value());
        const size_t elements = text->find("### Elements of a canvas");
        ASSERT_NE(elements, String::npos) << text->c_str();
        EXPECT_LT(elements, text->find("### Components of `self:component(name)`")) << "a long index is cut at its end";
        EXPECT_NE(text->find("Element types: UIElement, UIPanel\n"), String::npos) << text->c_str();
        EXPECT_NE(text->find("- UITextComponent: textColor\n"), String::npos) << text->c_str();
        EXPECT_NE(text->find("`elements[0].color.r`"), String::npos) << text->c_str();
        EXPECT_NE(text->find("`self:element(\"Total\")`"), String::npos) << text->c_str();
    }

    TEST_F(ScriptGuideTest, EveryUiElementHasTheComponentCallOfAScript) {
        SchemaAnswer schema;
        Add(schema, "UIElement").fields.push_back(Field("opacity", Kind("float")));
        Add(schema, "UIPanel", "UIElement");

        const auto text = MakeScriptGuide(schema, "UIPanel");

        ASSERT_TRUE(text.has_value());
        EXPECT_EQ(*text, "---@class UIPanel : UIElement\n"
                         "\n"
                         "do\n"
                         "    ---@class UIElement\n"
                         "    ---@field opacity number\n"
                         "    local UIElement = {}\n"
                         "\n"
                         "    ---The component of that type of the element, nil when it has none.\n"
                         "    ---@generic T\n"
                         "    ---@param type `T`\n"
                         "    ---@return T|nil\n"
                         "    function UIElement:component(type) end\n"
                         "end\n");
    }

    TEST_F(ScriptGuideTest, ATypeIsItsAnnotationAndThenItsAncestorsAsTheStubsHaveThem) {
        const auto text = MakeScriptGuide(MakeSchema(), "DoorComponent");

        ASSERT_TRUE(text.has_value());
        EXPECT_EQ(*text, "do\n"
                         "    ---@class DoorComponent : IComponent\n"
                         "    ---@field width number # read-only; The width, in pixels\n"
                         "    ---@field mode \"Closed\"|\"Open\"\n"
                         "    ---@field tags (string|nil)[] # not a value: read by path with bagi.get\n"
                         "    ---@field links table<string, integer> # not a value: read by path with bagi.get\n"
                         "    ---@field target any # not a value: read by path with bagi.get\n"
                         "    ---@field tint Color\n"
                         "    ---@field Toggle boolean\n"
                         "    local DoorComponent = {}\n"
                         "\n"
                         "    ---@param end_ Vec3\n"
                         "    ---@param self_? number\n"
                         "    ---@return boolean\n"
                         "    function DoorComponent:Move(end_, self_) end\n"
                         "end\n"
                         "\n"
                         "---@class IComponent\n"
                         "---@field enabled boolean # hidden: cannot be written\n");
    }

    TEST_F(ScriptGuideTest, ADoubleMathValueIsNamedAndAMat4dIsNone) {
        SchemaAnswer schema;
        AddFactory(schema, "IComponent", {"StarComponent"});
        TypeSchemaEntry& star = Add(schema, "StarComponent");
        star.fields.push_back(Field("position", Named("opaque", "Vec3d")));
        star.fields.push_back(Field("transform", Named("opaque", "Mat4d")));
        star.methods.push_back(Method("Move", {{"by", Named("opaque", "Vec3d")}}, Named("opaque", "Vec3d")));
        star.methods.push_back(Method("Place", {{"at", Named("opaque", "Mat4d")}}, Kind("void")));

        const auto text = MakeScriptGuide(schema, "StarComponent");

        ASSERT_TRUE(text.has_value());
        EXPECT_NE(text->find("---@field position Vec3d\n"), String::npos) << text->c_str();
        EXPECT_NE(text->find("---@field transform any\n"), String::npos) << text->c_str();
        EXPECT_NE(text->find("---@param by Vec3d\n"), String::npos) << text->c_str();
        EXPECT_NE(text->find("function StarComponent:Move(by) end"), String::npos) << text->c_str();
        EXPECT_EQ(text->find("Place"), String::npos) << text->c_str();
    }

    TEST_F(ScriptGuideTest, AMethodOfStructsListsAndLinksHasAStubByTheRuleOfTheHost) {
        SchemaAnswer schema;
        TypeSchemaEntry& hit = Add(schema, "Hit");
        hit.fields.push_back(Field("node", Kind("node")));
        hit.fields.push_back(Field("distance", Kind("float")));
        Add(schema, "Branch").fields.push_back(Field("children", Holding("list", Named("object", "Branch"))));
        Add(schema, "Bag").fields.push_back(Field("counts", Holding("map", Kind("int32"), Kind("string"))));
        Add(schema, "Sack").fields.push_back(Field("bags", Holding("list", Named("object", "Bag"))));
        Add(schema, "DoorComponent");
        const Desc constNode = Kind("node");
        constNode->constPointee = true;

        TypeSchemaEntry& world = Add(schema, "World");
        world.methods.push_back(Method("Cast", {{"from", Named("opaque", "Vec3")}, {"skip", constNode}}, Holding("list", Named("object", "Hit"))));
        world.methods.push_back(Method("Open", {{"by", Named("uint64", "NodeId")}}, Named("component", "DoorComponent")));
        world.methods.push_back(Method("Grow", {{"from", Named("object", "Branch")}}, Kind("node")));
        world.methods.push_back(Method("Owner", {}, constNode));
        world.methods.push_back(Method("Pack", {{"sack", Named("object", "Sack")}}, Kind("void")));
        world.methods.push_back(Method("Lost", {{"what", Named("object", "Nowhere")}}, Kind("void")));

        const auto stubs = MakeScriptGuide(schema, "World");
        const auto fields = MakeScriptGuide(schema, "Hit");

        ASSERT_TRUE(stubs.has_value());
        EXPECT_EQ(*stubs, "do\n"
                          "    ---@class World\n"
                          "    local World = {}\n"
                          "\n"
                          "    ---@param from Vec3\n"
                          "    ---@param skip ScriptNode\n"
                          "    ---@return Hit[]\n"
                          "    function World:Cast(from, skip) end\n"
                          "\n"
                          "    ---@param by ScriptNode\n"
                          "    ---@return DoorComponent|nil\n"
                          "    function World:Open(by) end\n"
                          "\n"
                          "    ---@param from Branch\n"
                          "    ---@return ScriptNode|nil\n"
                          "    function World:Grow(from) end\n"
                          "end\n");
        ASSERT_TRUE(fields.has_value());
        EXPECT_EQ(*fields, "---@class Hit\n---@field node? ScriptNode|nil\n---@field distance? number\n");
    }

    TEST_F(ScriptGuideTest, AnUnknownTypeIsRefusedWithTheWayToTheList) {
        const auto text = MakeScriptGuide(MakeSchema(), "Nothing");

        ASSERT_FALSE(text.has_value());
        EXPECT_EQ(text.error().code, "unknown_type");
        EXPECT_EQ(text.error().message, "there is no type 'Nothing' in this app; call script_guide with no type for the list");
    }

    TEST_F(ScriptGuideTest, ALongTextIsCutAtTheEndOfALineAndSaysSo) {
        Vector<String> names;
        names.reserve(kManyComponents);
        for (size_t number = 0; number < kManyComponents; ++number) {
            names.push_back("Component{}"_format(number));
        }
        SchemaAnswer schema;
        TypeSchemaFactory& factory = schema.factories.emplace_back();
        factory.base = TextView("IComponent");
        for (const String& name : names) {
            factory.derived.push_back(TextView(StringView(name)));
            Add(schema, name).fields.push_back(Field("width", Kind("float")));
        }

        const auto text = MakeScriptGuide(schema, "");

        ASSERT_TRUE(text.has_value());
        EXPECT_LE(text->size(), kMaxScriptGuideBytes);
        EXPECT_TRUE(StringView(*text).ends_with(": width\n(cut here: ask script_guide for one type)\n"));
    }

    TEST_F(ScriptGuideTest, TheFieldsOfACallsStructAreOptionalKeysReadDirectly) {
        const auto textList = [] { return Holding("list", Kind("string")); };
        SchemaAnswer schema;
        TypeSchemaEntry& order = Add(schema, "Order", "Ticket");
        order.fields.push_back(Field("tags", textList()));
        order.fields.push_back(Field("lines", Holding("list", Named("object", "Line"))));
        Add(schema, "Ticket").fields.push_back(Field("notes", textList()));
        Add(schema, "Line").fields.push_back(Field("count", Kind("int32")));
        Add(schema, "Report").fields.push_back(Field("rows", textList()));
        Add(schema, "Plain").fields.push_back(Field("items", textList()));
        TypeSchemaEntry& world = Add(schema, "World");
        world.fields.push_back(Field("log", textList()));
        world.methods.push_back(Method("Take", {{"order", Holding("optional", Named("object", "Order"))}}, Kind("void")));
        world.methods.push_back(Method("Report", {}, Holding("list", Named("object", "Report"))));
        world.methods.push_back(Method("Hidden", {{"plain", Named("object", "Plain")}}, Kind("void"), false));

        const auto block = [&schema](StringView type) {
            const std::expected<String, ControlError> text = MakeScriptGuide(schema, type, {}, {});
            return text ? *text : String();
        };

        const String orderBlocks = block("Order");
        EXPECT_NE(orderBlocks.find("---@field tags? string[]\n---@field lines? Line[]\n"), String::npos) << orderBlocks.c_str();
        EXPECT_NE(orderBlocks.find("---@field notes? string[]\n"), String::npos) << orderBlocks.c_str();
        EXPECT_EQ(block("Line"), "---@class Line\n---@field count? integer\n");
        EXPECT_EQ(block("Report"), "---@class Report\n---@field rows? string[]\n");
        EXPECT_EQ(block("Plain"), "---@class Plain\n---@field items string[] # not a value: read by path with bagi.get\n");
        const String worldBlock = block("World");
        EXPECT_NE(worldBlock.find("---@field log string[] # not a value"), String::npos) << worldBlock.c_str();
    }

}  // namespace BECore::Tests
