#include "LinkedBindings.h"

#include <BECore/Bindings/BindingData.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Values/ContextMessages.h>
#include <BECore/Values/Programs/ExprChecker.h>
#include <BECore/Values/Programs/ExprLexer.h>
#include <BECore/Values/Programs/ProgramCompiler.h>
#include <EASTL/algorithm.h>
#include <Events/EventsByName.h>

namespace BECore {

    namespace {

        /// The level a condition and an argument read the delivered event from
        constexpr StringView kEventLevel = "event";

        /// A global event that no binding may name, and why
        struct RefusedEvent {
            StringView name;
            StringView reason;
        };

        constexpr StringView kSceneListReason = "the update list of a scene does not deliver it by name; use a transition without 'on'";

        constexpr Array<RefusedEvent, 3> kRefusedEvents{{
            {"SceneUpdateEvent", kSceneListReason},
            {"SceneFixedUpdateEvent", kSceneListReason},
            {"AssertEvent", "threads share it, and a subscription by name does not take its lock"},
        }};

        String Join(const Vector<String>& names) {
            String text;
            for (const String& name : names) {
                text += text.empty() ? "" : ", ";
                text += name;
            }
            return text;
        }

        /// `; its <kind> are: a, b`, or that the type has none
        String ListMembers(StringView kind, const Vector<String>& names) {
            return names.empty() ? Format("; it has no {}", kind) : Format("; its {} are: {}", kind, Join(names));
        }

        String UnknownMethod(const TypeInfo& type, StringView name, const TypeRegistry& registry) {
            Vector<const TypeInfo*> chain = registry.Bases(type);
            chain.insert(chain.begin(), &type);
            Vector<String> names;
            for (const TypeInfo* link : chain) {
                for (const MethodDesc& method : link->methods) {
                    if (eastl::find(names.begin(), names.end(), method.name) == names.end()) {
                        names.push_back(String(method.name));
                    }
                }
            }
            return Format("the type '{}' has no method '{}'{}{}", type.Name(), name, IDeserializer::MakeDidYouMeanHint(name, {&names}), ListMembers("methods", names));
        }

        String UnknownMemberEvent(const TypeInfo& type, StringView name, const TypeRegistry& registry) {
            Vector<String> names;
            for (const EventFieldRef& event : registry.AllEvents(type)) {
                names.push_back(String(event.event->name));
            }
            return Format("the type '{}' has no event '{}'{}{}", type.Name(), name, IDeserializer::MakeDidYouMeanHint(name, {&names}), ListMembers("events", names));
        }

        /// The two halves of `level[.path].member`
        struct MemberPath {
            StringView object;
            StringView member;
        };

        std::expected<MemberPath, String> SplitMember(StringView path, StringView member) {
            const size_t dot = path.rfind('.');
            if (dot == StringView::npos || dot == 0 || dot + 1 == path.size()) {
                return std::unexpected(Format("'{}' is not level[.path].{}", path, member));
            }
            return MemberPath{path.substr(0, dot), path.substr(dot + 1)};
        }

        /// The text of one argument inside `args`
        struct ArgumentText {
            StringView text;
            /// The byte of `args` the text starts at: added to a column in the argument it is a column in `args`
            uint32_t start = 0;
        };

        /// `args` cut at the commas that are inside no parenthesis or bracket; the formula lexer says what a comma is, so one inside a `'string'` cuts nothing
        std::expected<Vector<ArgumentText>, ProgramError> SplitArguments(StringView args) {
            const ScratchScope scratch;
            const auto tokens = LexExpression(args);
            if (!tokens.has_value()) {
                return std::unexpected(tokens.error());
            }
            Vector<ArgumentText> arguments;
            // A text of blanks is no argument, not an empty one
            if (tokens->size() == 1) {
                return arguments;
            }
            uint32_t start = 0;
            size_t depth = 0;
            bool empty = true;
            for (const ExprToken& token : *tokens) {
                const bool end = token.kind == ExprTokenKind::End;
                if (end || (depth == 0 && token.kind == ExprTokenKind::Comma)) {
                    if (empty) {
                        return std::unexpected(ProgramError{Format("argument #{} is empty", arguments.size() + 1), token.column});
                    }
                    const size_t stop = end ? args.size() : token.column - 1;
                    arguments.push_back(ArgumentText{args.substr(start, stop - start), start});
                    start = token.column;
                    empty = true;
                    continue;
                }
                if (token.kind == ExprTokenKind::LeftParen || token.kind == ExprTokenKind::LeftBracket) {
                    ++depth;
                } else if ((token.kind == ExprTokenKind::RightParen || token.kind == ExprTokenKind::RightBracket) && depth > 0) {
                    --depth;
                }
                empty = false;
            }
            return arguments;
        }

        /// ` (column N)`, nothing for an error that has no place in the text
        String AtColumn(uint32_t column) {
            return column == 0 ? String() : Format(" (column {})", column);
        }

        LevelMask ReadsOf(const CompiledExpression& compiled) {
            switch (compiled.kind) {
                case CompiledKind::Constant:
                    return 0;
                case CompiledKind::Slot:
                    return LevelBit(compiled.slot.level);
                case CompiledKind::Program:
                    break;
            }
            return ProgramPool::Get(compiled.program).Reads();
        }

        class Linker {
        public:
            Linker(const BindingsDocument& document, StringView documentName) : _document(document), _documentName(documentName), _linked(New<LinkedBindings>()) {
                _options.formulas = &document.formulas;
                _linked->documentName = String(documentName);
            }

            std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> Link() {
                _linked->levels = _document.context;
                CheckContext();
                _linked->bindings.reserve(_document.bindings.size());
                for (size_t index = 0; index < _document.bindings.size(); ++index) {
                    LinkRule(index);
                }
                _linked->machines.reserve(_document.machines.size());
                for (size_t index = 0; index < _document.machines.size(); ++index) {
                    LinkMachine(index);
                }
                if (!_problems.empty()) {
                    return std::unexpected(std::move(_problems));
                }
                return IntrusivePtr<const LinkedBindings>(_linked);
            }

        private:
            void Fail(StringView where, StringView what) {
                _problems.push_back(Format("Bindings '{}': {}: {}", _documentName, where, what));
            }

            void CheckContext() {
                constexpr StringView kWhere = "context";
                if (_document.context.IndexOf(kEventLevel).has_value()) {
                    Fail(kWhere, Format("the level name '{}' is reserved for what a rule with 'on' is delivered", kEventLevel));
                } else if (_document.context.Size() >= kMaxContextLevels && HasEventRules()) {
                    Fail(kWhere, Format("there is no room for the level '{}': a context has at most {} levels, so a document with a rule that has 'on' declares at most {}", kEventLevel,
                                        kMaxContextLevels, kMaxContextLevels - 1));
                }
            }

            /// Whether a delivery of an event can reach a rule, so the context needs the level of the event
            bool HasEventRules() const {
                if (!_document.bindings.empty()) {
                    return true;
                }
                for (const BindingMachine& machine : _document.machines) {
                    for (const BindingState& state : machine.states) {
                        if (eastl::any_of(state.transitions.begin(), state.transitions.end(), [](const BindingTransition& transition) { return !transition.on.empty(); })) {
                            return true;
                        }
                    }
                }
                return false;
            }

            void LinkRule(size_t index) {
                const BindingRule& rule = _document.bindings[index];
                LinkedBinding linked;
                linked.id = rule.id;
                linked.name = rule.id.Empty() ? Format("binding #{}", index + 1) : Format("binding '{}' (#{})", rule.id.ToStringView(), index + 1);
                const auto first = eastl::find_if(_document.bindings.begin(), _document.bindings.end(), [&rule](const BindingRule& other) { return other.id == rule.id; });
                if (!rule.id.Empty() && first != &rule) {
                    Fail(linked.name, "an earlier binding has this id");
                }

                // What `when` and `args` are compiled against; none when the event is not known, since a refusal for its level would only add noise
                Optional<ContextDecl> scope;
                if (rule.on.empty()) {
                    Fail(linked.name, "has no 'on'");
                } else {
                    scope = LinkOn(linked.name, rule.on, linked.source);
                }

                const ContextDecl* known = scope.has_value() ? &*scope : nullptr;
                LinkCondition(linked.name, rule.when, known, linked.when);
                LinkCall(linked.name, rule.call, rule.args, known, linked.call);
                _linked->bindings.push_back(std::move(linked));
            }

            /// The source `on` names, into @p source, and the context of what answers it
            Optional<ContextDecl> LinkOn(StringView where, StringView on, size_t& source) {
                const auto linked = LinkSource(on);
                if (!linked.has_value()) {
                    Fail(where, Format("on: {}", linked.error()));
                    return std::nullopt;
                }
                source = AddSource(*linked);
                return ScopeWith(*linked->event);
            }

            /// The condition @p text into @p condition, which stays as it is for no text; without a @p scope nothing is compiled
            void LinkCondition(StringView where, StringView text, const ContextDecl* scope, Value<bool>& condition) {
                if (scope == nullptr || text.empty()) {
                    return;
                }
                if (const auto compiled = CompileValue<bool>(text, *scope, _options); compiled.has_value()) {
                    condition = *compiled;
                } else {
                    Fail(where, Format("when: {}{}", compiled.error().message, AtColumn(compiled.error().column)));
                }
            }

            /// `<kind> '<id>'`, or `<kind> #n` for no id
            static String Named(StringView kind, PoolString id, size_t index) {
                return id.Empty() ? Format("{} #{}", kind, index + 1) : Format("{} '{}'", kind, id.ToStringView());
            }

            /// Refuses an item of @p items with no id, and one with the id of an earlier item
            template <typename T>
            void CheckId(StringView where, StringView kind, const Vector<T>& items, size_t index) {
                const PoolString id = items[index].id;
                if (id.Empty()) {
                    Fail(where, "has no 'id'");
                } else if (eastl::find_if(items.begin(), items.end(), [id](const T& other) { return other.id == id; }) != &items[index]) {
                    Fail(where, Format("an earlier {} has this id", kind));
                }
            }

            void LinkMachine(size_t index) {
                const BindingMachine& machine = _document.machines[index];
                LinkedMachine linked;
                linked.id = machine.id;
                linked.name = Named("machine", machine.id, index);
                CheckId(linked.name, "machine", _document.machines, index);
                if (machine.states.empty()) {
                    Fail(linked.name, "has no state");
                } else if (const auto initial = LinkState(machine, "initial", machine.initial); initial.has_value()) {
                    linked.initial = *initial;
                } else {
                    Fail(linked.name, initial.error());
                }
                linked.states.reserve(machine.states.size());
                for (size_t i = 0; i < machine.states.size(); ++i) {
                    LinkStateRules(machine, i, linked);
                }
                linked.reads = static_cast<LevelMask>(linked.reads & ~LevelBit(static_cast<LevelIndex>(_document.context.Size())));
                _linked->machines.push_back(std::move(linked));
            }

            /// The position of the state of @p machine that the key @p key names
            static std::expected<size_t, String> LinkState(const BindingMachine& machine, StringView key, PoolString id) {
                if (id.Empty()) {
                    return std::unexpected(Format("has no '{}'", key));
                }
                const auto found = eastl::find_if(machine.states.begin(), machine.states.end(), [id](const BindingState& state) { return state.id == id; });
                if (found != machine.states.end()) {
                    return static_cast<size_t>(found - machine.states.begin());
                }
                Vector<String> names;
                for (const BindingState& state : machine.states) {
                    names.push_back(String(state.id.ToStringView()));
                }
                return std::unexpected(Format("{}: there is no state '{}'{}{}", key, id.ToStringView(), IDeserializer::MakeDidYouMeanHint(id.ToStringView(), {&names}), ListMembers("states", names)));
            }

            void LinkStateRules(const BindingMachine& machine, size_t index, LinkedMachine& owner) {
                const BindingState& state = machine.states[index];
                LinkedState linked;
                linked.id = state.id;
                const String name = Format("{}, {}", owner.name, Named("state", state.id, index));
                CheckId(name, "state", machine.states, index);
                LinkActions(name, "enter", state.enter, linked.enter, owner.reads);
                LinkActions(name, "exit", state.exit, linked.exit, owner.reads);
                linked.transitions.reserve(state.transitions.size());
                for (size_t i = 0; i < state.transitions.size(); ++i) {
                    const BindingTransition& transition = state.transitions[i];
                    LinkedTransition rule;
                    rule.name = Format("{}, transition #{}", name, i + 1);
                    if (const auto target = LinkState(machine, "to", transition.to); target.has_value()) {
                        rule.target = *target;
                    } else {
                        Fail(rule.name, target.error());
                    }
                    Optional<ContextDecl> scope;
                    if (!transition.on.empty()) {
                        size_t source = 0;
                        scope = LinkOn(rule.name, transition.on, source);
                        rule.source = source;
                    } else {
                        scope = _document.context;
                        if (transition.when.empty()) {
                            Fail(rule.name, "has neither 'on' nor 'when'");
                        }
                    }
                    LinkCondition(rule.name, transition.when, scope.has_value() ? &*scope : nullptr, rule.when);
                    owner.reads |= rule.when.Reads();
                    linked.transitions.push_back(std::move(rule));
                }
                owner.states.push_back(std::move(linked));
            }

            /// The actions of one side of a state; @p reads takes the levels they read and call
            void LinkActions(StringView state, StringView side, const Vector<BindingAction>& actions, Vector<LinkedAction>& linked, LevelMask& reads) {
                linked.reserve(actions.size());
                for (size_t i = 0; i < actions.size(); ++i) {
                    LinkedAction action;
                    action.name = Format("{}, {} action #{}", state, side, i + 1);
                    LinkCondition(action.name, actions[i].when, &_document.context, action.when);
                    LinkCall(action.name, actions[i].call, actions[i].args, &_document.context, action.call);
                    reads |= static_cast<LevelMask>(action.when.Reads() | action.call.reads);
                    linked.push_back(std::move(action));
                }
            }

            /// The document's levels and the level `event` of the type @p event; none when the context cannot take it, which `CheckContext` reported
            Optional<ContextDecl> ScopeWith(const TypeInfo& event) const {
                ContextDecl scope = _document.context;
                if (!scope.Add(kEventLevel, event.Name()).has_value()) {
                    return std::nullopt;
                }
                return scope;
            }

            /// The object `level[.path]` names
            std::expected<BindingObject, String> LinkObject(StringView path) const {
                const size_t dot = path.find('.');
                const StringView levelName = path.substr(0, dot);
                const Optional<LevelIndex> level = _document.context.IndexOf(levelName);
                if (!level.has_value()) {
                    if (levelName == kEventLevel) {
                        return std::unexpected(Format("the level '{}' is read by 'when' and 'args' only: nothing is subscribed to or called on it", kEventLevel));
                    }
                    return std::unexpected(DescribeUnknownLevel(_document.context, levelName));
                }
                if (dot == StringView::npos) {
                    return BindingObject{*level, 0, _document.context.Levels()[*level].type};
                }
                const auto field = LinkField(_document.context, path);
                if (!field.has_value()) {
                    return std::unexpected(field.error().message);
                }
                if (field->type->kind != TypeKind::Object) {
                    return std::unexpected(Format("path '{}': the field is a {}, not an object held by value", path, TypeKindName(field->type->kind)));
                }
                const TypeInfo* type = _registry.Find(field->type->ObjectHash());
                if (type == nullptr) {
                    return std::unexpected(Format("path '{}': the type '{}' is not registered with the reflection", path, field->type->ObjectName()));
                }
                return BindingObject{*level, field->slot.offset, type};
            }

            std::expected<BindingSource, String> LinkSource(StringView on) const {
                return on.find('.') == StringView::npos ? LinkGlobalEvent(on) : LinkMemberEvent(on);
            }

            std::expected<BindingSource, String> LinkGlobalEvent(StringView name) const {
                for (const RefusedEvent& refused : kRefusedEvents) {
                    if (name == refused.name) {
                        return std::unexpected(Format("'{}' cannot be bound: {}", name, refused.reason));
                    }
                }
                const auto found = FindEventType(name, _registry);
                if (found.has_value()) {
                    return BindingSource{*found, nullptr, {}};
                }
                if (found.error().status != EventByNameStatus::unknown_event) {
                    return std::unexpected(found.error().message);
                }
                Vector<String> names;
                for (const TypeInfo* type : _registry.All()) {
                    if (type->events != nullptr) {
                        names.push_back(String(type->Name()));
                    }
                }
                return std::unexpected(Format("{}{}", found.error().message, IDeserializer::MakeDidYouMeanHint(name, {&names})));
            }

            std::expected<BindingSource, String> LinkMemberEvent(StringView on) const {
                const auto path = SplitMember(on, "event");
                if (!path.has_value()) {
                    return std::unexpected(path.error());
                }
                auto object = LinkObject(path->object);
                if (!object.has_value()) {
                    return std::unexpected(object.error());
                }
                const EventFieldRef found = _registry.FindEvent(*object->type, path->member);
                if (!found) {
                    return std::unexpected(UnknownMemberEvent(*object->type, path->member, _registry));
                }
                const TypeInfo* payload = _registry.Find(found.event->payload);
                if (payload == nullptr) {
                    return std::unexpected(Format("the payload of the event '{}' of '{}' is not registered with the reflection", path->member, object->type->Name()));
                }
                object->offset += static_cast<uint32_t>(found.offset);
                object->type = found.owner;
                return BindingSource{payload, found.event, *object};
            }

            size_t AddSource(const BindingSource& source) {
                Vector<BindingSource>& sources = _linked->sources;
                const auto same = eastl::find_if(sources.begin(), sources.end(), [&source](const BindingSource& other) {
                    return other.event == source.event && other.member == source.member && other.object.level == source.object.level && other.object.offset == source.object.offset;
                });
                if (same != sources.end()) {
                    return static_cast<size_t>(same - sources.begin());
                }
                sources.push_back(source);
                return sources.size() - 1;
            }

            /// The method `level[.path].Method` names, into @p call
            std::expected<void, String> LinkMethod(StringView text, BindingCall& call) const {
                const auto path = SplitMember(text, "Method");
                if (!path.has_value()) {
                    return std::unexpected(path.error());
                }
                auto object = LinkObject(path->object);
                if (!object.has_value()) {
                    return std::unexpected(object.error());
                }
                const MethodRef found = _registry.FindMethod(*object->type, path->member);
                if (!found) {
                    return std::unexpected(UnknownMethod(*object->type, path->member, _registry));
                }
                const MethodDesc& method = *found.method;
                if (!method.callable) {
                    return std::unexpected(
                        Format("the method '{}' of '{}' cannot be called from data: a parameter or the result is one the reflection cannot read or write", method.name, object->type->Name()));
                }
                if (method.invokeValues == nullptr) {
                    return std::unexpected(Format("the method '{}' of '{}' cannot be called with the values of a binding: a parameter takes its argument by move, or the result is an out list",
                                                  method.name, object->type->Name()));
                }
                if (method.params.size() > kMaxBindingArguments) {
                    return std::unexpected(
                        Format("the method '{}' of '{}' takes {} parameters; a binding calls a method with at most {}", method.name, object->type->Name(), method.params.size(), kMaxBindingArguments));
                }
                object->offset += static_cast<uint32_t>(found.offset);
                object->type = found.owner;
                call.target = *object;
                call.method = &method;
                call.reads = LevelBit(object->level);
                return {};
            }

            /// The method and its arguments; without a @p scope the arguments are counted and not compiled
            void LinkCall(StringView where, StringView text, StringView args, const ContextDecl* scope, BindingCall& call) {
                if (text.empty()) {
                    Fail(where, "has no 'call'");
                    return;
                }
                if (const auto method = LinkMethod(text, call); !method.has_value()) {
                    Fail(where, Format("call: {}", method.error()));
                    return;
                }
                const auto arguments = SplitArguments(args);
                if (!arguments.has_value()) {
                    Fail(where, Format("args: {}{}", arguments.error().message, AtColumn(arguments.error().column)));
                    return;
                }
                const Span<const ParamDesc> params = call.method->params;
                if (arguments->size() != params.size()) {
                    Vector<String> names;
                    for (const ParamDesc& param : params) {
                        names.push_back(String(param.name));
                    }
                    Fail(where, Format("args: the method '{}' takes {} argument(s){}; given: {}", call.method->name, params.size(), names.empty() ? String() : Format(" ({})", Join(names)),
                                       arguments->size()));
                    return;
                }
                if (scope == nullptr) {
                    return;
                }
                for (size_t i = 0; i < params.size(); ++i) {
                    LinkArgument(where, params[i], (*arguments)[i], *scope, call);
                }
            }

            void LinkArgument(StringView where, const ParamDesc& param, const ArgumentText& argument, const ContextDecl& scope, BindingCall& call) {
                BindingArgument linked;
                if (const auto computed = CheckExpectedType(*param.type); computed.has_value()) {
                    const auto compiled = CompileExpression(argument.text, scope, *param.type, _options);
                    if (!compiled.has_value()) {
                        const uint32_t column = compiled.error().column == 0 ? 0 : argument.start + compiled.error().column;
                        Fail(where, Format("args, parameter '{}': {}{}", param.name, compiled.error().message, AtColumn(column)));
                        return;
                    }
                    linked.value = EffectOperand::Of(*compiled, EffectOperand::FieldBytesOf(*computed));
                    call.reads |= ReadsOf(*compiled);
                } else {
                    const StringView path = StrictText::TrimAsciiSpaces(argument.text);
                    const auto field = LinkSlot(scope, path, *param.type);
                    if (!field.has_value()) {
                        const auto column = static_cast<uint32_t>(argument.start + (path.data() - argument.text.data()) + 1);
                        Fail(where, Format("args, parameter '{}': no formula computes its type, so it takes a whole field of that type (level.field): {}{}", param.name, field.error().message,
                                           AtColumn(column)));
                        return;
                    }
                    linked.field = *field;
                    call.reads |= LevelBit(field->level);
                }
                call.arguments.push_back(linked);
            }

            const BindingsDocument& _document;
            StringView _documentName;
            const TypeRegistry& _registry = TypeRegistry::GetInstance();
            CompileOptions _options;
            IntrusivePtr<LinkedBindings> _linked;
            Vector<String> _problems;
        };

    }  // namespace

    std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> LinkBindings(const BindingsDocument& document, StringView documentName) {
        return Linker(document, documentName).Link();
    }

}  // namespace BECore
