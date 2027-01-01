#include "ScriptGuide.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Control/SchemaAnswers.h>
#include <BECore/Reflection/MathTypes.h>
#include <BECore/Reflection/TypeDesc.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The factory whose types a script asks a node for
        constexpr StringView kComponentBase = "IComponent";
        /// A game whose schema has no canvas has no UI elements to tell of
        constexpr StringView kCanvasType = "UICanvasComponent";
        constexpr StringView kElementBase = "UIElement";
        constexpr StringView kElementComponentBase = "UIComponent";
        constexpr StringView kCutNote = "(cut here: ask script_guide for one type)\n";

        constexpr StringView kRootsHead = "## This app's API\n\n"
                                          "Call script_guide with `type` for the types of the fields and the methods of one of these, or of a type they name.\n\n"
                                          "### Roots of `bagi.root(name)`\n\n";
        constexpr StringView kEventsHead = "\n### Global events of `self:on(name, handler)`, with the fields of `event`\n\n";
        constexpr StringView kInputHead = "\n### The action map: `input` is what is held, and a press is the event `ActionEvent`\n\n";
        /// The annotations of the global `input`, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kInputLibrary = R"(---@class inputlib
input = {}

---Whether the action is held.
---@param action string
---@return boolean
function input:down(action) end

---The value of the axis, from -1 to 1. A mouse axis (`mouse` in InputActions) is instead the units the mouse moved in the last frame: do not multiply it by dt.
---@param axis string
---@return number
function input:axis(axis) end

---Asks to hide and lock the cursor, for mouse look; a pause or a lost focus only suspends it. In the editor it takes a click on the Viewport.
function input:captureCursor() end

---Gives the cursor back.
function input:releaseCursor() end
)";
        constexpr StringView kStoreHead = "\n### `bagi.store`: values kept between launches\n\n";
        /// The annotations of `bagi.store`, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kStoreLibrary = R"(---@class storelib
bagi.store = {}

---The value kept under the name, else the default.
---@param name string
---@param default? any
---@return any
function bagi.store.get(name, default) end

---Keeps the value between launches; nil removes it.
---@param name string
---@param value boolean|number|string|nil
function bagi.store.set(name, value) end

---Removes every value.
function bagi.store.clear() end
)";
        constexpr StringView kNodesHead = "\n### Scene nodes (`ScriptSelf` is the `self` of a script)\n\n";
        /// The annotations of the node calls, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kNodeLibrary =
            R"(---A node of the scene, from `self:node`, `self:spawn`, `self:clone`, a `node` field or an event (`node` of ActionEvent, `other` of TouchEvent). Once it is removed, only `exists` answers.
---@class ScriptNode
---@field name string # read-only
---@field layer integer
---@field visible boolean
local ScriptNode = {}

---The component of that type of the node, nil when there is none; with `script`, the ScriptComponent of that file.
---@generic T
---@param type `T`
---@param script? string
---@return T|nil
function ScriptNode:component(type, script) end

---The node at the path below this one, this one for "", nil when there is none.
---@param path string
---@return ScriptNode|nil
function ScriptNode:node(path) end

---The node above this one, nil for the root.
---@return ScriptNode|nil
function ScriptNode:parent() end

---The nodes right below this one, in their order.
---@return ScriptNode[]
function ScriptNode:children() end

---Where a point of the node's box is in the scene, its top left corner by default; nil without a TransformComponent.
---@param point? vector
---@return vector|nil
function ScriptNode:worldPosition(point) end

---False once the node is removed, never an error.
---@return boolean
function ScriptNode:exists() end

---Removes the node and what is below it: gone for scripts at once.
function ScriptNode:remove() end

---Its own node, or the one at the path from the scene's root ("" the root), nil when there is none.
---@param path? string
---@return ScriptNode|nil
function ScriptSelf:node(path) end

---A new node of a node file such as "nodes/Bullet", the last child of the parent; it is never saved.
---@param file string
---@param parent string|ScriptNode
---@param name? string
---@return ScriptNode
function ScriptSelf:spawn(file, parent, name) end

---The same of a copy of a node of the scene.
---@param source string|ScriptNode
---@param parent string|ScriptNode
---@param name? string
---@return ScriptNode
function ScriptSelf:clone(source, parent, name) end
)";
        /// How scripts reach each other and a UI element by its name, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kScriptCallsLibrary = R"(---Calls `handler(self, ...)` at each `emit` of the name by a script of the scene, its own included.
---@param name string
---@param handler fun(self: any, ...: any)
function ScriptSelf:listen(name, handler) end

---Calls the listeners of the name with the values before it returns; a script that has not started yet hears nothing.
---@param name string
---@param ... any
function ScriptSelf:emit(name, ...) end

---Calls a function of the first script of the node that has it, which starts first if it has not, and gives all its results.
---@param method string
---@param ... any
---@return any ...
function ScriptNode:call(method, ...) end

---The same of the script of the node that runs that file.
---@param script string
---@param method string
---@param ... any
---@return any ...
function ScriptNode:callScript(script, method, ...) end

---The first UI element of that name of the canvas of the node, nil when there is none.
---@param name string
---@return UIElement|nil
function ScriptNode:element(name) end

---The same of the canvas of its own node.
---@param name string
---@return UIElement|nil
function ScriptSelf:element(name) end

---The object of the scene's system of that type, nil while the scene has made none.
---@generic T
---@param name `T`
---@return T|nil
function ScriptSelf:sceneSystem(name) end
)";
        /// What LuauHost gives every UI element besides its reflected members, the same lines `tools/schema/schema_to_luals.py` writes
        constexpr Array<StringView, 5> kElementComponentStub = {"---The component of that type of the element, nil when it has none.", "---@generic T", "---@param type `T`", "---@return T|nil",
                                                                "function UIElement:component(type) end"};
        /// The paths are here because the type stubs name `style` and a colour as `any`
        constexpr StringView kElementsHead =
            "\n### Elements of a canvas (`UICanvasComponent.elements`, no nodes)\n\n"
            "Read and write one by a path on the canvas component: `elements[0].style.width.value` (`x`, `y`, `width` and `height` of `style` are lengths, each a `value` and a `unit`), "
            "`elements[0].style.fontSize`, `elements[0].color` (read as a table `r`, `g`, `b`, `a`, plus `token` when it names one; written as such a table or as a text `\"#RRGGBB\"` or "
            "`\"@token\"`; "
            "`elements[0].color.r` is one channel), `elements[0].components[0].textColor.r`, "
            "`elements[0].children[0].name`. Call script_guide with `type` UIElement for the fields every element has.\n\n";
        constexpr StringView kElementByName =
            "By name too, but for the items of a list: `self:element(\"Total\")`, or `self:node(\"Hud\"):element(\"Total\")` on the canvas of another node, is a value with the fields of the element "
            "(`label.opacity = 0.5`) and `label:component(\"UITextComponent\")`; its `style` is reached as in `bagi.set(label, \"style.visible\", false)`.\n\n";
        constexpr StringView kElementComponentsHead = "\nComponents of an element (`components[i]`), with their fields:\n\n";
        constexpr StringView kComponentsHead = "\n### Components of `self:component(name)` and `self:find(path, name)`, with their fields\n\n";
        constexpr StringView kVarsHead = "\n### `bagi.vars`: the UI variables, which a `{name}` in a text and the `bind` of a control read\n\n";
        /// The annotations of `bagi.vars`, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kVarsLibrary = R"(---@class varslib
bagi.vars = {}

---The variable's text, else the default.
---@param name string
---@param default? any
---@return any
function bagi.vars.get(name, default) end

---Writes the variable; nil removes it.
---@param name string
---@param value string|number|boolean|nil
function bagi.vars.set(name, value) end
)";
        constexpr StringView kAppHead = "\n### `bagi.audio`, `bagi.theme`, `bagi.quality` and `bagi.takeBack`: the sound levels, the UI theme, the 3D quality and Back\n\n";
        /// The annotations of the app's calls, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kAppLibrary = R"(---@class audiolib
bagi.audio = {}

---The slider position, 0 to 1, of the level "master", "sfx", "music" or "ui".
---@param bus string
---@return number
function bagi.audio.volume(bus) end

---Sets the slider position of the level; a number past 0 to 1 is clamped.
---@param bus string
---@param level number
function bagi.audio.setVolume(bus, level) end

---@param bus string
---@return boolean
function bagi.audio.muted(bus) end

---@param bus string
---@param muted boolean
function bagi.audio.setMuted(bus, muted) end

---@class themelib
bagi.theme = {}

---The current UI theme; "" in an app with no themes.
---@return string
function bagi.theme.get() end

---Switches the UI theme, one of config/UIThemes.xml.
---@param name string
function bagi.theme.set(name) end

---@class qualitylib
bagi.quality = {}

---The quality level of the 3D picture: "low", "medium" or "high".
---@return string
function bagi.quality.get() end

---Sets how much of what a 3D scene asks for is drawn: "low", "medium" or "high".
---@param name string
function bagi.quality.set(name) end

---In a handler of BackEvent: takes the Back, so that nothing else answers it and the app does not quit. False outside one and when another took it first.
---@return boolean
function bagi.takeBack() end
)";
        constexpr StringView kTurnHead = "\n### `bagi.turn`: turns in degrees\n\n";
        /// The annotations of `bagi.turn`, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kTurnLibrary = R"(---@class turnlib
bagi.turn = {}

---A turn as a quaternion, from degrees: a number is a turn about Z (clockwise on a 2D screen), a vector the angles x, y, z. A `Quat` field takes the number or the vector itself.
---@param degrees number|vector
---@return Quat
function bagi.turn.of(degrees) end

---The turn of the degrees about the axis; a zero axis gives no turn.
---@param axis vector
---@param degrees number
---@return Quat
function bagi.turn.about(axis, degrees) end

---The turn b, then a.
---@param a Quat
---@param b Quat
---@return Quat
function bagi.turn.mul(a, b) end
)";
        constexpr StringView kSheetHead = "\n### `bagi.sheet`: the values of the calculation sheets\n\n";
        /// The annotations of `bagi.sheet`, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kSheetLibrary = R"(---@class sheetlib
bagi.sheet = {}

---The number of a row of a calculation sheet, in the row's unit. The name is <Sheet>.<name>.
---@param name string
---@return number
function bagi.sheet.get(name) end

---The limits of the row: ok for all of them, and min and max with bound, margin, ok and factor where the row has them.
---@param name string
---@return {ok: boolean, min: table?, max: table?}
function bagi.sheet.check(name) end
)";
        constexpr StringView kChartsHead = "\n### `bagi.charts`: the named series and grids that a chart component draws\n\n";
        /// The annotations of `bagi.charts`, the same bytes `tools/schema/schema_to_luals.py` writes
        constexpr StringView kChartsLibrary = R"(---@class chartslib
bagi.charts = {}

---Appends a point to the series of that name, which is made when there is none.
---@param name string
---@param x number
---@param y number
function bagi.charts.add(name, x, y) end

---Keeps the newest n points of the series, now and from now on; the series is made when there is none.
---@param name string
---@param n integer
function bagi.charts.limit(name, n) end

---Drops the points of the series and the values of the grid of that name; with no name, every series with its limit and every grid.
---@param name? string
function bagi.charts.clear(name) end

---Makes the grid of values of that name, or resizes it: another size empties it. x0, x1, y0 and y1, all or none, say what part of the chart it covers.
---@param name string
---@param columns integer
---@param rows integer
---@param x0? number
---@param x1? number
---@param y0? number
---@param y1? number
function bagi.charts.grid(name, columns, rows, x0, x1, y0, y1) end

---Sets one cell of a grid that was made. Column and row count from 1, row 1 at the bottom.
---@param name string
---@param column integer
---@param row integer
---@param value number
function bagi.charts.cell(name, column, row, value) end
)";
        /// A root has a type only while it resolves to an object, which the game's does not while the scene is edited
        constexpr StringView kNoRootType = "(no object while the scene is edited, so no type here; list_types with base IApp names the apps)";
        constexpr StringView kNoFields = "(no fields)";
        constexpr StringView kNoNames = "(none)";

        constexpr StringView kAny = "any";
        constexpr StringView kScriptNode = "ScriptNode";
        /// The `object` of a `uint64` that is a `NodeId`
        constexpr StringView kNodeId = "NodeId";
        /// What a field of a turn takes besides its table
        constexpr StringView kTurnForms = "|number|vector";
        constexpr StringView kSelfParameter = "self";
        constexpr Array<StringView, 22> kLuaKeywords = {"and", "break", "do",  "else", "elseif", "end",    "false",  "for",  "function", "goto",  "if",
                                                        "in",  "local", "nil", "not",  "or",     "repeat", "return", "then", "true",     "until", "while"};

        using TypeMap = HashMap<StringView, const TypeSchemaEntry*>;

        /// EASTL's string takes no view in `+=`
        void Append(String& out, StringView text) {
            out.append(text.data(), text.size());
        }

        bool IsLuaKeyword(StringView name) {
            return eastl::find(kLuaKeywords.begin(), kLuaKeywords.end(), name) != kLuaKeywords.end();
        }

        /// A kind that is none of the reflection's (a foreign JSON value) is `Unknown`
        TypeKind KindOf(const TypeSchemaDesc& desc) {
            for (const TypeKind kind : EnumUtils<TypeKind>::Values()) {
                if (TypeKindName(kind) == desc.kind.View()) {
                    return kind;
                }
            }
            return TypeKind::Unknown;
        }

        bool IsMathObject(const TypeSchemaDesc& desc) {
            return desc.object && EnumUtils<MathType>::Cast(desc.object->View()).has_value();
        }

        bool IsNodeId(const TypeSchemaDesc& desc) {
            return desc.object && desc.object->View() == kNodeId;
        }

        /// A value a script holds as a node or a component, or nil for none
        bool IsLink(const TypeSchemaDesc& desc) {
            const TypeKind kind = KindOf(desc);
            return kind == TypeKind::Node || kind == TypeKind::Component || (kind == TypeKind::UInt64 && IsNodeId(desc));
        }

        /// A turn that a script writes: it takes degrees too (BECore/Scripting/CLAUDE.md, "Reads and writes")
        bool IsTurn(const TypeSchemaDesc& desc) {
            return KindOf(desc) == TypeKind::Opaque && desc.object && desc.object->View() == EnumUtils<MathType>::ToString(MathType::Quat);
        }

        String Quoted(StringView text) {
            String quoted;
            JsonWriter writer(quoted);
            writer.Value(text);
            return quoted;
        }

        String LuaType(const TypeSchemaDesc* desc, const TypeMap& types) {
            if (desc == nullptr) {
                return String(kAny);
            }
            switch (KindOf(*desc)) {
                case TypeKind::Bool:
                    return "boolean";
                case TypeKind::Int8:
                case TypeKind::Int16:
                case TypeKind::Int32:
                case TypeKind::Int64:
                case TypeKind::UInt8:
                case TypeKind::UInt16:
                case TypeKind::UInt32:
                    return "integer";
                case TypeKind::UInt64:
                    return String(IsNodeId(*desc) ? kScriptNode : "integer");
                case TypeKind::Node:
                    return String(kScriptNode);
                case TypeKind::Float:
                case TypeKind::Double:
                    return "number";
                case TypeKind::String:
                    return "string";
                case TypeKind::Enum: {
                    String values;
                    if (desc->values) {
                        values = StringUtils::Join(*desc->values, "|", [](const TextView& value) { return Quoted(value.View()); });
                    }
                    return values.empty() ? String("string") : values;
                }
                case TypeKind::Opaque:
                    return IsMathObject(*desc) ? String(desc->object->View()) : String(kAny);
                case TypeKind::Object:
                case TypeKind::Pointer:
                case TypeKind::Component:
                    return desc->object && types.contains(desc->object->View()) ? String(desc->object->View()) : String(kAny);
                case TypeKind::List: {
                    const String element = LuaType(desc->element.Get(), types);
                    return element.find('|') == String::npos ? "{}[]"_format(element) : "({})[]"_format(element);
                }
                case TypeKind::Map:
                    return "table<{}, {}>"_format(LuaType(desc->key.Get(), types), LuaType(desc->element.Get(), types));
                case TypeKind::Optional: {
                    const String element = LuaType(desc->element.Get(), types);
                    return element == kAny ? element : "{}|nil"_format(element);
                }
                default:
                    return String(kAny);
            }
        }

        /// The value an optional holds, else the value itself
        const TypeSchemaDesc& Held(const TypeSchemaDesc& desc) {
            return KindOf(desc) == TypeKind::Optional && desc.element ? *desc.element.Get() : desc;
        }

        /// The annotation of what the engine hands to a script, where a link may be nil
        String GivenType(const TypeSchemaDesc& desc, const TypeMap& types) {
            String type = LuaType(&desc, types);
            if (IsLink(desc) && type != kAny) {
                Append(type, "|nil");
            }
            return type;
        }

        /// The entries of a type and of its ancestors, the type first; empty for a name the schema does not have
        Vector<const TypeSchemaEntry*> Chain(StringView name, const TypeMap& types) {
            Vector<const TypeSchemaEntry*> chain;
            for (auto found = types.find(name); found != types.end();) {
                const TypeSchemaEntry* const entry = found->second;
                if (eastl::find(chain.begin(), chain.end(), entry) != chain.end()) {
                    break;
                }
                chain.push_back(entry);
                found = entry->parent ? types.find(entry->parent->View()) : types.end();
            }
            return chain;
        }

        /// The rule of `ScriptShapeOf` read off the schema, for one direction of a signature: a `const` link is taken but never given
        class CrossingWalk {
        public:
            CrossingWalk(const TypeMap& types, bool given) : _types(types), _given(given) {}

            bool Carries(const TypeSchemaDesc& desc) {
                switch (KindOf(desc)) {
                    case TypeKind::Bool:
                    case TypeKind::Int8:
                    case TypeKind::Int16:
                    case TypeKind::Int32:
                    case TypeKind::Int64:
                    case TypeKind::UInt8:
                    case TypeKind::UInt16:
                    case TypeKind::UInt32:
                    case TypeKind::UInt64:
                    case TypeKind::Float:
                    case TypeKind::Double:
                    case TypeKind::String:
                    case TypeKind::Enum:
                        return true;
                    case TypeKind::Opaque:
                        return IsMathObject(desc);
                    case TypeKind::Optional:
                    case TypeKind::List:
                        return desc.element && Carries(*desc.element.Get());
                    case TypeKind::Node:
                    case TypeKind::Component:
                        return !(_given && desc.constPointee.value_or(false));
                    case TypeKind::Object:
                        return desc.object && CarriesFields(desc.object->View());
                    default:
                        return false;
                }
            }

        private:
            bool CarriesFields(StringView name) {
                if (!_types.contains(name)) {
                    return false;
                }
                // A struct that is being walked answers for itself
                if (!_entered.insert(name).second) {
                    return true;
                }
                for (const TypeSchemaEntry* const owner : Chain(name, _types)) {
                    for (const TypeSchemaField& field : owner->fields) {
                        if (!Carries(*field.type.Get())) {
                            return false;
                        }
                    }
                }
                return true;
            }

            const TypeMap& _types;
            const bool _given;
            HashSet<StringView> _entered;
        };

        bool ScriptCanCall(const TypeSchemaMethod& method, const TypeMap& types) {
            CrossingWalk taken(types, false);
            if (!method.callable || !eastl::all_of(method.params.begin(), method.params.end(), [&taken](const TypeSchemaParam& param) { return taken.Carries(*param.type.Get()); })) {
                return false;
            }
            return KindOf(*method.result.Get()) == TypeKind::Void || CrossingWalk(types, true).Carries(*method.result.Get());
        }

        /// A comment of an annotation ends with its line
        String OneLine(StringView text) {
            constexpr StringView kBlanks = " \t\r\n\v\f";
            String line;
            bool blank = false;
            for (const char letter : text) {
                if (kBlanks.find(letter) != StringView::npos) {
                    blank = !line.empty();
                    continue;
                }
                if (blank) {
                    line += ' ';
                    blank = false;
                }
                line += letter;
            }
            return line;
        }

        /// The methods of a class that get a stub: a field wins over a method of the same name
        Vector<const TypeSchemaMethod*> StubbedMethods(const TypeSchemaEntry& entry, const TypeMap& types) {
            HashSet<StringView> fieldNames;
            for (const TypeSchemaEntry* const owner : Chain(entry.name.View(), types)) {
                for (const TypeSchemaField& field : owner->fields) {
                    fieldNames.insert(field.name.View());
                }
            }
            Vector<const TypeSchemaMethod*> methods;
            for (const TypeSchemaMethod& method : entry.methods) {
                if (ScriptCanCall(method, types) && !fieldNames.contains(method.name.View()) && !IsLuaKeyword(method.name.View())) {
                    methods.push_back(&method);
                }
            }
            return methods;
        }

        /// The classes a stubbed call takes or gives as a table, through lists, optionals and structs, their ancestors too
        HashSet<StringView> StructClasses(const TypeMap& types) {
            Vector<const TypeSchemaDesc*> pending;
            for (const auto& [name, entry] : types) {
                for (const TypeSchemaMethod* const method : StubbedMethods(*entry, types)) {
                    for (const TypeSchemaParam& param : method->params) {
                        pending.push_back(param.type.Get());
                    }
                    pending.push_back(method->result.Get());
                }
            }
            HashSet<StringView> found;
            while (!pending.empty()) {
                const TypeSchemaDesc& desc = *pending.back();
                pending.pop_back();
                const TypeKind kind = KindOf(desc);
                if (kind == TypeKind::Optional || kind == TypeKind::List) {
                    pending.push_back(desc.element.Get());
                } else if (kind == TypeKind::Object) {
                    for (const TypeSchemaEntry* const owner : Chain(desc.object->View(), types)) {
                        if (found.insert(owner->name.View()).second) {
                            for (const TypeSchemaField& field : owner->fields) {
                                pending.push_back(field.type.Get());
                            }
                        }
                    }
                }
            }
            return found;
        }

        /// With @p inStruct the class is a call's table: a key may be left out, and a list is read directly
        String FieldLine(const TypeSchemaField& field, const TypeMap& types, bool inStruct) {
            String notes;
            const auto note = [&notes](StringView text) {
                notes += notes.empty() ? " # " : "; ";
                Append(notes, text);
            };
            if (field.attributes.readonly.value_or(false)) {
                note("read-only");
            }
            if (field.attributes.hidden.value_or(false)) {
                note("hidden: cannot be written");
            }
            const TypeKind held = KindOf(Held(*field.type.Get()));
            if (!inStruct && (held == TypeKind::List || held == TypeKind::Map || held == TypeKind::Pointer)) {
                note("not a value: read by path with bagi.get");
            }
            if (field.attributes.tooltip && !field.attributes.tooltip->View().empty()) {
                note(OneLine(field.attributes.tooltip->View()));
            }
            String type = GivenType(*field.type.Get(), types);
            if (IsTurn(*field.type.Get()) && !field.attributes.readonly.value_or(false)) {
                Append(type, kTurnForms);
            }
            return "---@field {}{} {}{}"_format(field.name.View(), inStruct ? "?" : "", type, notes);
        }

        void AppendMethodStub(Vector<String>& lines, StringView owner, const TypeSchemaMethod& method, const TypeMap& types) {
            String names;
            for (const TypeSchemaParam& param : method.params) {
                String name(param.name.View());
                if (IsLuaKeyword(name) || name == kSelfParameter) {
                    name += '_';
                }
                names += names.empty() ? "" : ", ";
                names += name;
                const bool optional = KindOf(*param.type.Get()) == TypeKind::Optional;
                lines.push_back("---@param {}{} {}"_format(name, optional ? "?" : "", LuaType(&Held(*param.type.Get()), types)));
            }
            if (KindOf(*method.result.Get()) != TypeKind::Void) {
                lines.push_back("---@return {}"_format(GivenType(*method.result.Get(), types)));
            }
            lines.push_back("function {}:{}({}) end"_format(owner, method.name.View(), names));
        }

        String ClassBlock(const TypeSchemaEntry& entry, const TypeMap& types, const HashSet<StringView>& structs) {
            const StringView name = entry.name.View();
            Vector<String> annotations;
            annotations.push_back(entry.parent && types.contains(entry.parent->View()) ? "---@class {} : {}"_format(name, entry.parent->View()) : "---@class {}"_format(name));
            for (const TypeSchemaField& field : entry.fields) {
                annotations.push_back(FieldLine(field, types, structs.contains(name)));
            }

            Vector<String> stubs;
            for (const TypeSchemaMethod* const method : StubbedMethods(entry, types)) {
                stubs.push_back({});
                AppendMethodStub(stubs, name, *method, types);
            }
            if (name == kElementBase) {
                stubs.push_back({});
                for (const StringView line : kElementComponentStub) {
                    stubs.emplace_back(line);
                }
            }

            String block;
            if (stubs.empty()) {
                for (const String& line : annotations) {
                    block += line;
                    block += '\n';
                }
                return block;
            }
            // A block per class: a Lua function holds a limited number of locals, and the language server says so
            annotations.push_back("local {} = {{}}"_format(name));
            block = "do\n";
            for (const Vector<String>* const lines : {&annotations, &stubs}) {
                for (const String& line : *lines) {
                    block += line.empty() ? "" : "    ";
                    block += line;
                    block += '\n';
                }
            }
            block += "end\n";
            return block;
        }

        /// The names of the fields a script sees on an object of the type, the ancestors' first; a hidden one is the engine's own
        String FieldNames(StringView type, const TypeMap& types) {
            const Vector<const TypeSchemaEntry*> chain = Chain(type, types);
            String names;
            for (auto entry = chain.rbegin(); entry != chain.rend(); ++entry) {
                for (const TypeSchemaField& field : (*entry)->fields) {
                    if (!field.attributes.hidden.value_or(false)) {
                        names += names.empty() ? "" : ", ";
                        Append(names, field.name.View());
                    }
                }
            }
            return names.empty() ? String(kNoFields) : names;
        }

        /// The types the factory of @p base makes; nullptr without such a factory
        const TypeSchemaFactory* FindFactory(const SchemaAnswer& schema, StringView base) {
            const auto found = eastl::find_if(schema.factories.begin(), schema.factories.end(), [base](const TypeSchemaFactory& factory) { return factory.base.View() == base; });
            return found != schema.factories.end() ? &*found : nullptr;
        }

        /// One line per type the factory of @p base makes: its name and the fields a script sees
        void AppendFactoryFields(String& text, const SchemaAnswer& schema, StringView base, const TypeMap& types) {
            if (const TypeSchemaFactory* const factory = FindFactory(schema, base)) {
                for (const TextView& name : factory->derived) {
                    text += "- {}: {}\n"_format(name.View(), FieldNames(name.View(), types));
                }
            }
        }

        void AppendElements(String& text, const SchemaAnswer& schema, const TypeMap& types) {
            Append(text, kElementsHead);
            Append(text, kElementByName);
            if (const TypeSchemaFactory* const factory = FindFactory(schema, kElementBase)) {
                text += "Element types: {}\n"_format(StringUtils::Join(factory->derived, ", ", [](const TextView& name) { return name.View(); }));
            }
            Append(text, kElementComponentsHead);
            AppendFactoryFields(text, schema, kElementComponentBase, types);
        }

        String NameList(Span<const PoolString> names) {
            const String list = StringUtils::Join(names, ", ", [](PoolString name) { return name.ToStringView(); });
            return list.empty() ? String(kNoNames) : list;
        }

        String Index(const SchemaAnswer& schema, const TypeMap& types, Span<const PoolString> actions, Span<const PoolString> axes) {
            String text(kRootsHead);
            for (const TypeSchemaRoot& root : schema.roots) {
                const StringView type = root.type ? root.type->View() : StringView();
                text += "- {}: {}\n"_format(StringView(root.name.data(), root.name.size()), type.empty() ? kNoRootType : type);
            }
            Append(text, kEventsHead);
            for (const TypeSchemaEvent& event : schema.events) {
                text += "- {}: {}\n"_format(event.name.View(), FieldNames(event.name.View(), types));
            }
            // Before the components: the cut of a long index is at its end
            Append(text, kStoreHead);
            Append(text, kStoreLibrary);
            Append(text, kInputHead);
            Append(text, kInputLibrary);
            text += "\nActions: {}\nAxes: {}\n"_format(NameList(actions), NameList(axes));
            Append(text, kVarsHead);
            Append(text, kVarsLibrary);
            Append(text, kAppHead);
            Append(text, kAppLibrary);
            Append(text, kTurnHead);
            Append(text, kTurnLibrary);
            Append(text, kChartsHead);
            Append(text, kChartsLibrary);
            Append(text, kSheetHead);
            Append(text, kSheetLibrary);
            Append(text, kNodesHead);
            Append(text, kNodeLibrary);
            text += '\n';
            Append(text, kScriptCallsLibrary);
            if (types.contains(kCanvasType)) {
                AppendElements(text, schema, types);
            }
            Append(text, kComponentsHead);
            AppendFactoryFields(text, schema, kComponentBase, types);
            return text;
        }

        String Limited(String text) {
            if (text.size() <= kMaxScriptGuideBytes) {
                return text;
            }
            const size_t end = text.rfind('\n', kMaxScriptGuideBytes - kCutNote.size() - 1);
            text.resize(end == String::npos ? 0 : end + 1);
            Append(text, kCutNote);
            return text;
        }

    }  // namespace

    std::expected<String, ControlError> MakeScriptGuide(const SchemaAnswer& schema, StringView type, Span<const PoolString> actions, Span<const PoolString> axes) {
        TypeMap types;
        for (const TypeSchemaEntry& entry : schema.types) {
            types[entry.name.View()] = &entry;
        }
        if (type.empty()) {
            return Limited(Index(schema, types, actions, axes));
        }

        const Vector<const TypeSchemaEntry*> chain = Chain(type, types);
        if (chain.empty()) {
            return std::unexpected(
                MakeControlError(ReflectionControlErrors::kUnknownType, Format("there is no type '{}' in this app; call script_guide with no type for the list", ShownClientText(type))));
        }
        const HashSet<StringView> structs = StructClasses(types);
        return Limited(StringUtils::Join(chain, "\n", [&types, &structs](const TypeSchemaEntry* entry) { return ClassBlock(*entry, types, structs); }));
    }

}  // namespace BECore
