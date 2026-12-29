#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Logger/ConsoleSink.h>
#include <BECore/Logger/LogHistorySink.h>
#include <BECore/ReflectedConfigDocumentTypes.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ReflectedConfigDocument.h>
#include <Widgets/ConfigEditor/ReflectedConfigDrawer.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        /// The DOM of a config text, its comments kept as a loaded config keeps them
        struct ConfigDom {
            XmlDocument document;

            explicit ConfigDom(const String& text) {
                EXPECT_TRUE(document.LoadFromString(StringView{text.data(), text.size()}));
            }

            pugi::xml_node Root() {
                return document.GetRoot().GetPugiNode();
            }

            String Text() {
                return XmlFieldDiff::CompactText(Root());
            }
        };

        String Shipped(StringView stem) {
            const String text = ReadShippedConfig(Format("{}.xml", stem));
            EXPECT_FALSE(text.empty()) << String(stem).c_str();
            return text;
        }

        /// @p text with the first occurrence of @p from replaced by @p to
        String With(String text, const char* from, const char* to) {
            const size_t at = text.find(from);
            EXPECT_NE(at, String::npos) << from;
            if (at != String::npos) {
                text.replace(at, String(from).size(), to);
            }
            return text;
        }

        /// The index of the first element of @p list whose type is @p type
        size_t IndexOf(const ReflectedConfigDocument::List& list, StringView type) {
            for (size_t i = 0; i < list.elements.size(); ++i) {
                if (list.elements[i].type->Name() == type) {
                    return i;
                }
            }
            ADD_FAILURE() << "no element of the type " << String(type).c_str();
            return 0;
        }

        template <typename T>
        T& ObjectAt(const ReflectedConfigDocument& document, size_t element) {
            return *static_cast<T*>(At(At(document.GetLists(), 0).elements, element).object.Get());
        }

        const TypeInfo& TypeOf(StringView name) {
            return Require(TypeRegistry::GetInstance().Find(name));
        }

        bool Offers(const ReflectedConfigDocument::List& list, StringView type) {
            return eastl::any_of(list.types.begin(), list.types.end(), [type](const TypeInfo* candidate) { return candidate->Name() == type; });
        }

        /// Why @p text does not open as the config @p stem; empty when it does
        String Refusal(StringView stem, const String& text, const ContentCookRegistry& registry = ContentCookRegistry::GetInstance()) {
            ConfigDom dom(text);
            const auto opened = ReflectedConfigDocument::Open(stem, dom.Root(), registry);
            return opened ? String() : opened.error();
        }

        bool Mentions(const String& text, const char* part) {
            return text.find(part) != String::npos;
        }

        /// What the owner of a history does with it: every command goes to @p document
        EditResult StepTo(CommandHistory& history, ReflectedConfigDocument& document, size_t position) {
            return history.JumpTo(position, [&document](IEditCommand& command, EditSide side) { return document.ApplyEdit(static_cast<ConfigEditCommand&>(command), side); });
        }

        EditResult Undo(CommandHistory& history, ReflectedConfigDocument& document) {
            return history.CanUndo() ? StepTo(history, document, history.GetPosition() - 1) : EditResult::NothingToDo;
        }

        EditResult Redo(CommandHistory& history, ReflectedConfigDocument& document) {
            return StepTo(history, document, history.GetPosition() + 1);
        }

    }  // namespace

    TEST(ReflectedConfigDocumentTest, AnApplyWithoutAnEditLeavesTheShippedConfigsAsTheyWere) {
        for (const StringView stem : {StringView{"LoggerConfig"}, StringView{"AssertHandlersConfig"}, StringView{"ApplicationConfig"}, StringView{"AudioConfig"}}) {
            SCOPED_TRACE(String(stem).c_str());
            ConfigDom dom(Shipped(stem));
            const String before = dom.Text();

            auto document = ReflectedConfigDocument::Open(stem, dom.Root());
            ASSERT_TRUE(document.has_value()) << document.error().c_str();
            document->NoteChange();
            EXPECT_FALSE(document->IsDirty());
            document->Apply();

            EXPECT_EQ(dom.Text(), before);
        }
    }

    TEST(ReflectedConfigDocumentTest, AnEditChangesItsFieldOnlyAndAnEditUndoneIsNoChange) {
        ConfigDom dom(Shipped("LoggerConfig"));
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        const size_t console = IndexOf(At(document.GetLists(), 0), "ConsoleSink");
        // The disabled sink is an object like the others
        EXPECT_FALSE(At(At(document.GetLists(), 0).elements, console).enabled);
        auto& sink = ObjectAt<ConsoleSink>(document, console);

        sink.SetPriority(3);
        document.NoteChange();
        EXPECT_TRUE(document.IsDirty());
        sink.SetPriority(0);
        document.NoteChange();
        EXPECT_FALSE(document.IsDirty());
        sink.SetPriority(3);
        document.NoteChange();
        document.Apply();

        EXPECT_FALSE(document.IsDirty());
        EXPECT_EQ(dom.Text(), With(before, R"(type="ConsoleSink" enabled="false" priority="0")", R"(type="ConsoleSink" enabled="false" priority="3")"));
    }

    TEST(ReflectedConfigDocumentTest, AFieldTheFileLeavesToItsDefaultAppearsOnlyWhenEdited) {
        ConfigDom dom(Shipped("ApplicationConfig"));
        auto opened = ReflectedConfigDocument::Open("ApplicationConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        const ReflectedConfigDocument::Object& root = Require(document.GetRoot());
        ASSERT_FALSE(dom.Root().attribute("manualClock"));
        const String before = dom.Text();

        auto& config = *static_cast<ApplicationConfig*>(root.object.Get());
        config._manualClock = true;
        config._clearColor.r = 1;
        document.NoteChange();
        document.Apply();

        String expected = With(before, R"(mode="Editor")", R"(mode="Editor" manualClock="true")");
        expected = With(expected, R"(<clearColor r="30")", R"(<clearColor r="1")");
        EXPECT_EQ(dom.Text(), expected);
    }

    TEST(ReflectedConfigDocumentTest, EnabledOfAnElementIsStagedAndSaved) {
        ConfigDom dom(Shipped("LoggerConfig"));
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        const size_t console = IndexOf(At(document.GetLists(), 0), "ConsoleSink");

        document.SetEnabled(0, console, true);
        EXPECT_TRUE(document.IsDirty());
        document.SetEnabled(0, console, false);
        EXPECT_FALSE(document.IsDirty());
        document.SetEnabled(0, console, true);
        EXPECT_EQ(dom.Text(), before);
        document.Apply();

        EXPECT_EQ(dom.Text(), With(before, R"(type="ConsoleSink" enabled="false")", R"(type="ConsoleSink" enabled="true")"));
    }

    TEST(ReflectedConfigDocumentTest, AReflectedEnabledFieldIsTheOneControlOfTheAttribute) {
        ContentCookRegistry registry;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeDocument", false, registry};
        ConfigDom dom(R"(<root><items><item type="ProbeDocumentSwitch" enabled="true"/></items></root>)");
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("ProbeDocument", dom.Root(), registry);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        EXPECT_TRUE(At(At(document.GetLists(), 0).elements, 0).hasEnabledField);

        ObjectAt<ProbeDocumentSwitch>(document, 0).enabled = false;
        document.NoteChange();
        EXPECT_TRUE(document.IsDirty());
        document.Apply();

        EXPECT_EQ(dom.Text(), With(before, R"(enabled="true")", R"(enabled="false")"));
        const auto reopened = ReflectedConfigDocument::Open("ProbeDocument", dom.Root(), registry);
        ASSERT_TRUE(reopened.has_value()) << reopened.error().c_str();
        EXPECT_FALSE(ObjectAt<ProbeDocumentSwitch>(*reopened, 0).enabled);
    }

    TEST(ReflectedConfigDocumentTest, AChangedTypeIsSavedWithTheAttributesItDoesNotRead) {
        ConfigDom dom(Shipped("LoggerConfig"));
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        const ReflectedConfigDocument::List& sinks = At(document.GetLists(), 0);
        const size_t file = IndexOf(sinks, "FileSink");

        document.SetEnabled(0, file, false);
        ASSERT_TRUE(document.ChangeType(0, file, TypeOf("ConsoleSink")).has_value());
        EXPECT_EQ(At(sinks.elements, file).type->Name(), "ConsoleSink");
        // What is staged beside the object stays
        EXPECT_FALSE(At(sinks.elements, file).enabled);
        ASSERT_TRUE(document.ChangeType(0, file, TypeOf("FileSink")).has_value());
        document.SetEnabled(0, file, true);
        EXPECT_FALSE(document.IsDirty());
        ASSERT_TRUE(document.ChangeType(0, file, TypeOf("ConsoleSink")).has_value());
        EXPECT_TRUE(document.IsDirty());
        document.Apply();

        EXPECT_EQ(dom.Text(), With(before, R"(type="FileSink")", R"(type="ConsoleSink")"));
    }

    TEST(ReflectedConfigDocumentTest, ATypeThatCannotReadTheElementIsRefusedAndTheElementStays) {
        ConfigDom dom(R"(<root><sinks><sink type="ConsoleSink" capacity="many"/></sinks></root>)");
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;

        const auto changed = document.ChangeType(0, 0, TypeOf("LogHistorySink"));

        ASSERT_FALSE(changed.has_value());
        EXPECT_TRUE(Mentions(changed.error(), "many")) << changed.error().c_str();
        EXPECT_EQ(At(At(document.GetLists(), 0).elements, 0).type->Name(), "ConsoleSink");
        EXPECT_FALSE(document.IsDirty());
    }

    TEST(ReflectedConfigDocumentTest, OpeningAndChangingATypeStartNoSink) {
        const TestTempFolder folder("BagiReflectedConfigDocumentTest");
        const String logFile = folder.PathOf("sink.log");
        ConfigDom dom(Format(R"(<root><sinks><sink type="FileSink" filename="{0}"/><sink type="LogHistorySink"/><sink type="OutputSink" filename="{0}"/></sinks></root>)", logFile));

        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        ASSERT_TRUE(document.ChangeType(0, 2, TypeOf("FileSink")).has_value());

        // Initialize() opens the file of a FileSink, makes the history of a LogHistorySink and subscribes either to the log
        EXPECT_FALSE(PathExists(Path(StringView{logFile.data(), logFile.size()})));
        EXPECT_EQ(ObjectAt<LogHistorySink>(document, 1).GetHistory(), nullptr);
    }

    TEST(ReflectedConfigDocumentTest, AConfigItCannotHoldIsRefusedWithTheReason) {
        const String unknown = Refusal("LoggerConfig", R"(<root><sinks><sink type="Console"/></sinks></root>)");
        EXPECT_TRUE(Mentions(unknown, "unknown type 'Console'")) << unknown.c_str();

        const String untyped = Refusal("LoggerConfig", R"(<root><sinks><sink priority="1"/></sinks></root>)");
        EXPECT_TRUE(Mentions(untyped, "no 'type'")) << untyped.c_str();

        // A disabled element is read too, and strictly
        const String malformed = Refusal("LoggerConfig", R"(<root><sinks><sink type="ConsoleSink" enabled="false" priority="high"/></sinks></root>)");
        EXPECT_TRUE(Mentions(malformed, "sinks[0]") && Mentions(malformed, "high")) << malformed.c_str();

        const String rootValue = Refusal("ApplicationConfig", R"(<root mode="Editr"/>)");
        EXPECT_TRUE(Mentions(rootValue, "Editr")) << rootValue.c_str();

        EXPECT_FALSE(Refusal("SceneConfig", "<root/>").empty());
        EXPECT_FALSE(Refusal("TextureLibrary", "<root/>").empty());
    }

    TEST(ReflectedConfigDocumentTest, TheDrawerLeavesTheListsOfTheRootToTheElements) {
        ContentCookRegistry registry;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeDocument", false, registry};
        ConfigDom dom(R"(<root limit="5"><items><item type="ProbeDocumentLeaf" weight="2"/></items></root>)");
        auto document = ReflectedConfigDocument::Open("ProbeDocument", dom.Root(), registry);
        ASSERT_TRUE(document.has_value()) << document.error().c_str();

        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(800.0f, 600.0f);
        io.IniFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        {
            ImGuiItemIndex index;
            index.Arm(*ImGui::GetCurrentContext());
            ReflectedConfigDrawer drawer;
            drawer.Prepare(*document);
            for (int frame = 0; frame < 2; ++frame) {
                ImGui::NewFrame();
                ImGui::SetNextWindowSize(io.DisplaySize);
                ImGui::Begin("config");
                drawer.Draw(*document);
                ImGui::End();
                ImGui::Render();
            }
            const auto drawn = [&index](StringView part) {
                return eastl::count_if(index.Items().begin(), index.Items().end(), [part](const ImGuiItemRecord& item) { return item.label.find(part.data(), 0, part.size()) != String::npos; });
            };
            // A number has a hidden label of its place among the fields of its object: the first of the root and of the element
            EXPECT_EQ(drawn("##0"), 2);
            EXPECT_EQ(drawn("items##"), 0) << "the root's list is not a node among its fields";
            EXPECT_EQ(drawn("items[0]: ProbeDocumentLeaf"), 1);
            index.Disarm();
        }
        ImGui::DestroyContext();
        EXPECT_FALSE(document->IsDirty());
    }

    TEST(ReflectedConfigDocumentTest, TheOwnFieldsOfARootStandBesideItsList) {
        ContentCookRegistry registry;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeDocument", false, registry};
        ConfigDom dom(R"(<root limit="5"><items><item type="ProbeDocumentLeaf" weight="2"/></items></root>)");
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("ProbeDocument", dom.Root(), registry);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        auto& root = *static_cast<ProbeDocumentRoot*>(Require(document.GetRoot()).object.Get());
        EXPECT_EQ(root.limit, 5);
        EXPECT_TRUE(root.items.empty());

        root.limit = 6;
        ObjectAt<ProbeDocumentLeaf>(document, 0).weight = 4;
        document.NoteChange();
        document.Apply();

        EXPECT_EQ(dom.Text(), With(With(before, R"(limit="5")", R"(limit="6")"), R"(weight="2")", R"(weight="4")"));
        // An element that has a factory list of its own would be initialized by the reflected load of that list
        EXPECT_FALSE(Offers(At(document.GetLists(), 0), "ProbeDocumentNest"));
        EXPECT_FALSE(Refusal("ProbeDocument", R"(<root><items><item type="ProbeDocumentNest"/></items></root>)", registry).empty());
    }

    TEST(ReflectedConfigDocumentTest, AFieldOfTheRootAndOneOfAnElementAreUndoneAndRedone) {
        ContentCookRegistry registry;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeDocument", false, registry};
        ConfigDom dom(R"(<root limit="5"><items><item type="ProbeDocumentLeaf" weight="2"/></items></root>)");
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("ProbeDocument", dom.Root(), registry);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        auto& root = *static_cast<ProbeDocumentRoot*>(Require(document.GetRoot()).object.Get());
        auto& leaf = ObjectAt<ProbeDocumentLeaf>(document, 0);

        root.limit = 6;
        document.NoteChange();
        leaf.weight = 4;
        document.NoteChange();
        ASSERT_EQ(history.GetStepCount(), 2u) << "another object is another step";

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(leaf.weight, 2);
        EXPECT_EQ(root.limit, 6);
        EXPECT_TRUE(document.IsDirty());
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(root.limit, 5);
        EXPECT_FALSE(document.IsDirty());
        document.Apply();
        EXPECT_EQ(dom.Text(), before);

        EXPECT_EQ(StepTo(history, document, 2), EditResult::Applied);
        EXPECT_EQ(root.limit, 6);
        EXPECT_EQ(leaf.weight, 4);
        EXPECT_TRUE(document.IsDirty());
        // What an undo wrote is no edit to record
        document.NoteChange();
        EXPECT_EQ(history.GetStepCount(), 2u);
        EXPECT_EQ(history.GetPosition(), 2u);
    }

    TEST(ReflectedConfigDocumentTest, TheNotesOfOneObjectJoinTheOpenStep) {
        ConfigDom dom(Shipped("LoggerConfig"));
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        const size_t console = IndexOf(At(document.GetLists(), 0), "ConsoleSink");
        auto& sink = ObjectAt<ConsoleSink>(document, console);

        sink.SetPriority(2);
        document.NoteChange();
        sink.SetPriority(3);
        document.NoteChange();
        EXPECT_EQ(history.GetStepCount(), 1u);
        history.Seal();
        sink.SetPriority(4);
        document.NoteChange();
        ASSERT_EQ(history.GetStepCount(), 2u);

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(sink.GetPriority(), 3);
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(sink.GetPriority(), 0);
        EXPECT_FALSE(document.IsDirty());
    }

    TEST(ReflectedConfigDocumentTest, AListAndAMapUndoneToTheLoadedStateAreNoChange) {
        ContentCookRegistry registry;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeDocument", false, registry};
        ConfigDom dom(R"(<root><items><item type="ProbeDocumentBag"><marks><item value="3"/><item value="1"/></marks>)"
                      R"(<scores><entry key="b" value="2"/><entry key="a" value="1"/></scores></item></items></root>)");
        auto opened = ReflectedConfigDocument::Open("ProbeDocument", dom.Root(), registry);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        auto& bag = ObjectAt<ProbeDocumentBag>(document, 0);
        ASSERT_EQ(bag.marks, (Vector<int32_t>{3, 1}));
        ASSERT_EQ(bag.scores.size(), 2u);

        bag.marks.clear();
        bag.scores["c"] = 3;
        bag.scores.erase(String("a"));
        document.NoteChange();
        ASSERT_TRUE(document.IsDirty());

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(bag.marks, (Vector<int32_t>{3, 1}));
        EXPECT_EQ(bag.scores.size(), 2u);
        EXPECT_EQ(bag.scores["a"], 1);
        EXPECT_FALSE(document.IsDirty());
        EXPECT_EQ(Redo(history, document), EditResult::Applied);
        EXPECT_TRUE(bag.marks.empty()) << "an emptied list comes back emptied";
        EXPECT_EQ(bag.scores["c"], 3);
    }

    TEST(ReflectedConfigDocumentTest, TheEnabledBoxIsAStepOfItsOwn) {
        ConfigDom dom(Shipped("LoggerConfig"));
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        const size_t console = IndexOf(At(document.GetLists(), 0), "ConsoleSink");
        const ReflectedConfigDocument::Element& element = At(At(document.GetLists(), 0).elements, console);

        document.SetEnabled(0, console, false);
        EXPECT_EQ(history.GetStepCount(), 0u) << "it was disabled already";
        document.SetEnabled(0, console, true);
        document.SetEnabled(0, console, false);
        ASSERT_EQ(history.GetStepCount(), 2u) << "two ticks of the box never join";

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_TRUE(element.enabled);
        EXPECT_TRUE(document.IsDirty());
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_FALSE(element.enabled);
        EXPECT_FALSE(document.IsDirty());
    }

    TEST(ReflectedConfigDocumentTest, AChangeOfTypeUndoneBringsTheElementBackWhole) {
        ConfigDom dom(Shipped("LoggerConfig"));
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        const size_t console = IndexOf(At(document.GetLists(), 0), "ConsoleSink");
        const ReflectedConfigDocument::Element& element = At(At(document.GetLists(), 0).elements, console);

        // Nobody noted this edit before the type changed
        ObjectAt<ConsoleSink>(document, console).SetPriority(5);
        ASSERT_TRUE(document.ChangeType(0, console, TypeOf("OutputSink")).has_value());
        ASSERT_FALSE(document.ChangeType(0, console, TypeOf("DebugBreakHandler")).has_value());
        ASSERT_EQ(history.GetStepCount(), 2u) << "the edit and the type; a refused type is no step";

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(element.type->Name(), "ConsoleSink");
        EXPECT_EQ(ObjectAt<ConsoleSink>(document, console).GetPriority(), 5);
        EXPECT_FALSE(element.enabled);
        EXPECT_EQ(Redo(history, document), EditResult::Applied);
        EXPECT_EQ(element.type->Name(), "OutputSink");
        EXPECT_EQ(StepTo(history, document, 0), EditResult::Applied);
        EXPECT_EQ(ObjectAt<ConsoleSink>(document, console).GetPriority(), 0);
        EXPECT_FALSE(document.IsDirty());
    }

    TEST(ReflectedConfigDocumentTest, AnUndoAfterAnApplyWritesTheOldValuesAndTheOldType) {
        ContentCookRegistry registry;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeDocument", false, registry};
        ConfigDom dom(R"(<root limit="5"><items><item type="ProbeDocumentLeaf" weight="2"/></items></root>)");
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("ProbeDocument", dom.Root(), registry);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);

        ObjectAt<ProbeDocumentLeaf>(document, 0).weight = 4;
        document.NoteChange();
        ASSERT_TRUE(document.ChangeType(0, 0, TypeOf("ProbeDocumentBag")).has_value());
        ObjectAt<ProbeDocumentBag>(document, 0).marks.push_back(7);
        document.NoteChange();
        document.Apply();
        const String saved = dom.Text();

        EXPECT_EQ(StepTo(history, document, 1), EditResult::Applied);
        EXPECT_TRUE(document.IsDirty()) << "the file holds the new type";
        document.Apply();
        EXPECT_NE(dom.Text().find(R"(type="ProbeDocumentLeaf" weight="4")"), String::npos) << dom.Text().c_str();

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        document.Apply();
        // The attributes the old type does not read stay, as after any change of type
        EXPECT_NE(dom.Text().find(R"(type="ProbeDocumentLeaf" weight="2")"), String::npos) << dom.Text().c_str();
        EXPECT_NE(dom.Text(), before);

        EXPECT_EQ(StepTo(history, document, 3), EditResult::Applied);
        document.Apply();
        EXPECT_EQ(dom.Text().find("ProbeDocumentLeaf"), String::npos);
        EXPECT_EQ(ObjectAt<ProbeDocumentBag>(document, 0).marks, (Vector<int32_t>{7}));
        EXPECT_NE(saved.find(R"(<item value="7")"), String::npos) << saved.c_str();
        EXPECT_NE(dom.Text().find(R"(<item value="7")"), String::npos) << dom.Text().c_str();
    }

    TEST(ReflectedConfigDocumentTest, AnUndoToATypeThatCannotReadTheElementAnyMoreDropsTheStep) {
        ConfigDom dom(R"(<root><sinks><sink type="LogHistorySink"/></sinks></root>)");
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        ASSERT_TRUE(document.ChangeType(0, 0, TypeOf("ConsoleSink")).has_value());
        // As a save that wrote such a value for the new type, which the old one reads too
        dom.Root().child("sinks").child("sink").append_attribute("capacity") = "many";

        EXPECT_EQ(Undo(history, document), EditResult::StepDropped);

        EXPECT_EQ(At(At(document.GetLists(), 0).elements, 0).type->Name(), "ConsoleSink");
        EXPECT_EQ(history.GetStepCount(), 0u);
    }

    namespace {

        /// The `type` of the `<sink>` nodes of the logger's list, in the order of the DOM
        Vector<String> SinkTypes(ConfigDom& dom) {
            Vector<String> types;
            for (pugi::xml_node sink = dom.Root().child("sinks").child("sink"); sink; sink = sink.next_sibling("sink")) {
                types.push_back(sink.attribute("type").value());
            }
            return types;
        }

        Vector<String> ElementTypes(const ReflectedConfigDocument& document) {
            Vector<String> types;
            for (const ReflectedConfigDocument::Element& element : At(document.GetLists(), 0).elements) {
                types.push_back(String(element.type->Name()));
            }
            return types;
        }

        const Vector<String> kShippedSinks{"OutputSink", "ConsoleSink", "FileSink", "LogHistorySink"};

    }  // namespace

    TEST(ReflectedConfigDocumentTest, AnElementIsAddedAndTakenOutAsStepsThatUndoAndRedoWalk) {
        ConfigDom dom(Shipped("LoggerConfig"));
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);

        ASSERT_TRUE(document.InsertElement(0, 0, TypeOf("ConsoleSink")).has_value());
        // The disabled sink of the file is at 2 now
        ObjectAt<ConsoleSink>(document, 2).SetPriority(5);
        document.NoteChange();
        document.RemoveElement(0, 2);
        EXPECT_EQ(ElementTypes(document), (Vector<String>{"ConsoleSink", "OutputSink", "FileSink", "LogHistorySink"}));
        ASSERT_EQ(history.GetStepCount(), 3u);

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(ElementTypes(document), (Vector<String>{"ConsoleSink", "OutputSink", "ConsoleSink", "FileSink", "LogHistorySink"}));
        const ReflectedConfigDocument::Element& back = At(At(document.GetLists(), 0).elements, 2);
        EXPECT_EQ(ObjectAt<ConsoleSink>(document, 2).GetPriority(), 5);
        EXPECT_FALSE(back.enabled) << "the element comes back whole";
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(ObjectAt<ConsoleSink>(document, 2).GetPriority(), 0);
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(ElementTypes(document), kShippedSinks);
        EXPECT_FALSE(document.IsDirty());

        EXPECT_EQ(StepTo(history, document, 3), EditResult::Applied);
        EXPECT_EQ(ElementTypes(document), (Vector<String>{"ConsoleSink", "OutputSink", "FileSink", "LogHistorySink"}));
        EXPECT_TRUE(document.IsDirty());
    }

    TEST(ReflectedConfigDocumentTest, AnElementTheFileHasNoNodeOfYetChangesItsTypeAndTheChangeIsRedone) {
        ConfigDom dom(Shipped("LoggerConfig"));
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        ASSERT_TRUE(document.InsertElement(0, 0, TypeOf("ConsoleSink")).has_value());

        const auto changed = document.ChangeType(0, 0, TypeOf("FileSink"));
        ASSERT_TRUE(changed.has_value()) << changed.error().c_str();
        EXPECT_EQ(ElementTypes(document).front(), "FileSink");

        // The redo makes the element again, without a node, before it changes its type
        ASSERT_EQ(StepTo(history, document, 0), EditResult::Applied);
        ASSERT_EQ(StepTo(history, document, 2), EditResult::Applied);
        EXPECT_EQ(ElementTypes(document).front(), "FileSink");
        EXPECT_EQ(history.GetStepCount(), 2u);

        document.Apply();
        EXPECT_EQ(SinkTypes(dom).front(), "FileSink");
    }

    TEST(ReflectedConfigDocumentTest, ASaveWritesANewElementAtItsPlaceAndKeepsEveryOtherNodeAndComment) {
        ConfigDom dom(Shipped("LoggerConfig"));
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);

        ASSERT_TRUE(document.InsertElement(0, 2, TypeOf("LogHistorySink")).has_value());
        document.RemoveElement(0, 1);
        EXPECT_EQ(dom.Text(), before) << "the DOM changes at a save only";
        EXPECT_TRUE(document.IsDirty());
        document.Apply();

        EXPECT_EQ(SinkTypes(dom), (Vector<String>{"OutputSink", "LogHistorySink", "FileSink", "LogHistorySink"}));
        EXPECT_NE(dom.Text().find("File sink runs after Output"), String::npos);
        EXPECT_NE(dom.Text().find(R"(filename="engine.log" append="false")"), String::npos);
        EXPECT_FALSE(document.IsDirty());
        auto reopened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(reopened.has_value()) << reopened.error().c_str();
        EXPECT_EQ(ElementTypes(*reopened), ElementTypes(document));
    }

    TEST(ReflectedConfigDocumentTest, AnInsertAndItsRemovalAreNoChangeAndTheFirstElementOfAnEmptyListMakesItsContainer) {
        ConfigDom dom(Shipped("LoggerConfig"));
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        ASSERT_TRUE(document.InsertElement(0, 4, TypeOf("FileSink")).has_value());
        document.RemoveElement(0, 4);
        EXPECT_FALSE(document.IsDirty());
        document.Apply();
        EXPECT_EQ(dom.Text(), before);

        ConfigDom bare("<root/>");
        auto none = ReflectedConfigDocument::Open("LoggerConfig", bare.Root());
        ASSERT_TRUE(none.has_value()) << none.error().c_str();
        ASSERT_TRUE(none->InsertElement(0, 0, TypeOf("ConsoleSink")).has_value());
        none->Apply();
        EXPECT_EQ(SinkTypes(bare), (Vector<String>{"ConsoleSink"}));
    }

    TEST(ReflectedConfigDocumentTest, AnUndoAfterASaveTakesTheWrittenNodeOutAndBringsTheRemovedOneBack) {
        ConfigDom dom(Shipped("LoggerConfig"));
        const String before = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);

        ASSERT_TRUE(document.InsertElement(0, 0, TypeOf("ConsoleSink")).has_value());
        document.Apply();
        EXPECT_EQ(SinkTypes(dom).front(), "ConsoleSink");
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_TRUE(document.IsDirty()) << "the file holds the node";
        document.Apply();
        EXPECT_EQ(dom.Text(), before);
        EXPECT_EQ(Redo(history, document), EditResult::Applied);
        document.Apply();
        EXPECT_EQ(SinkTypes(dom).front(), "ConsoleSink");

        document.RemoveElement(0, 1);
        document.Apply();
        EXPECT_EQ(SinkTypes(dom), (Vector<String>{"ConsoleSink", "ConsoleSink", "FileSink", "LogHistorySink"}));
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        document.Apply();
        EXPECT_EQ(SinkTypes(dom), (Vector<String>{"ConsoleSink", "OutputSink", "ConsoleSink", "FileSink", "LogHistorySink"}));
    }

    TEST(ReflectedConfigDocumentTest, AnUndoOfARemovalBeforeASaveKeepsTheAttributesOfItsNode) {
        ConfigDom dom(Shipped("LoggerConfig"));
        const String before = dom.Text();
        dom.Root().child("sinks").find_child_by_attribute("type", "ConsoleSink").append_attribute("note") = "kept";
        const String marked = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);

        document.RemoveElement(0, 1);
        EXPECT_TRUE(document.IsDirty());
        EXPECT_EQ(Undo(history, document), EditResult::Applied);

        EXPECT_FALSE(document.IsDirty()) << "the node never left the DOM";
        document.Apply();
        EXPECT_EQ(dom.Text(), marked);
        EXPECT_NE(marked, before);
    }

    TEST(ReflectedConfigDocumentTest, AnUndoGivesANodeBackToItsOwnElementAndNotToAnotherTakenOutAtThatPlace) {
        ConfigDom dom(Shipped("LoggerConfig"));
        dom.Root().child("sinks").find_child_by_attribute("type", "OutputSink").append_attribute("note") = "kept";
        const String marked = dom.Text();
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", dom.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);

        document.RemoveElement(0, 0);
        ASSERT_TRUE(document.InsertElement(0, 0, TypeOf("ConsoleSink")).has_value());
        document.RemoveElement(0, 0);
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_FALSE(At(At(document.GetLists(), 0).elements, 0).node) << "the added element has no node, so a save makes it one";

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_FALSE(document.IsDirty());
        document.Apply();
        EXPECT_EQ(dom.Text(), marked);
    }

    TEST(ReflectedConfigDocumentTest, AnElementOfAClassTheListDoesNotOfferIsRefusedAndLeavesNoStep) {
        ConfigDom logger(Shipped("LoggerConfig"));
        auto opened = ReflectedConfigDocument::Open("LoggerConfig", logger.Root());
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        CommandHistory history;
        opened->SetHistory(&history);

        EXPECT_FALSE(opened->InsertElement(0, 0, TypeOf("DebugBreakHandler")).has_value());
        EXPECT_FALSE(opened->InsertElement(0, 5, TypeOf("ConsoleSink")).has_value()) << "past the end";

        EXPECT_EQ(history.GetStepCount(), 0u);
        EXPECT_FALSE(opened->IsDirty());
        // A widget whose destructor changes the program is no element the editor makes
        ConfigDom widgets("<root><widgets/></root>");
        auto list = ReflectedConfigDocument::Open("PlayWidgetsConfig", widgets.Root());
        ASSERT_TRUE(list.has_value()) << list.error().c_str();
        EXPECT_FALSE(list->InsertElement(0, 0, TypeOf("ViewportWidget")).has_value());
        EXPECT_FALSE(Offers(At(list->GetLists(), 0), "EditorLayoutWidget"));
    }

    TEST(ReflectedConfigDocumentTest, AValueThatReadsTheContextIsLoadedBack) {
        ContentCookRegistry registry;
        const CookableConfig<ProbeDocumentContextRoot> cookable{"ProbeContextDocument", false, registry};
        ConfigDom dom(R"(<root><context hero="ProbeDocumentStats"/><items><item type="ProbeDocumentReader"><amount from="hero.power"/></item></items></root>)");
        auto opened = ReflectedConfigDocument::Open("ProbeContextDocument", dom.Root(), registry);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        auto& reader = ObjectAt<ProbeDocumentReader>(document, 0);
        ASSERT_TRUE(reader.amount.IsSlot());

        reader.amount = 12;
        document.NoteChange();
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        ASSERT_TRUE(reader.amount.IsSlot());
        EXPECT_EQ(reader.amount.Path(), "hero.power"_intern);
        EXPECT_FALSE(document.IsDirty());

        // The same for the fields a change of type holds
        ASSERT_TRUE(document.ChangeType(0, 0, TypeOf("ProbeDocumentLeaf")).has_value());
        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        EXPECT_TRUE(ObjectAt<ProbeDocumentReader>(document, 0).amount.IsSlot());
        EXPECT_FALSE(document.IsDirty());
    }

    namespace {

        /// A registry that names the probe file by `ProbeRows` and by `<Rows>`, and spells its `list` as `row`
        struct RowsRegistry {
            ContentCookRegistry cookers;
            EditableConfigRegistry editable;
            ContentRootRegistry roots;
            EditableConfig<ProbeDocumentRows> byStem{{.stem = "ProbeRows", .listElements = {{"list", "row"}}}, editable};
            EditableConfig<ProbeDocumentRows> byRoot{{.rootElement = "Rows", .listElements = {{"list", "row"}}}, editable};

            std::expected<ReflectedConfigDocument, String> Open(StringView stem, ConfigDom& dom) const {
                return ReflectedConfigDocument::Open(stem, dom.Root(), cookers, roots, editable);
            }
        };

        ProbeDocumentRows& RowsOf(ReflectedConfigDocument& document) {
            return *static_cast<ProbeDocumentRows*>(Require(document.GetRoot()).object.Get());
        }

        ProbeDocumentSize Row(int32_t width) {
            ProbeDocumentSize row;
            row.width = width;
            return row;
        }

    }  // namespace

    TEST(ReflectedConfigDocumentTest, AConfigNoCookerClaimsOpensByItsStemOrByTheNameOfItsRootElement) {
        const RowsRegistry registry;
        ConfigDom byStem(R"(<root limit="4"/>)");
        ConfigDom byRoot(R"(<Rows limit="5"/>)");
        ConfigDom unknown(R"(<Other limit="5"/>)");

        auto first = registry.Open("ProbeRows", byStem);
        ASSERT_TRUE(first.has_value()) << first.error().c_str();
        EXPECT_EQ(RowsOf(*first).limit, 4);
        auto second = registry.Open("AnyStemAtAll", byRoot);
        ASSERT_TRUE(second.has_value()) << second.error().c_str();
        EXPECT_EQ(RowsOf(*second).limit, 5);
        const auto refused = registry.Open("AnyStemAtAll", unknown);
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error(), "no reflected type is registered for this config");
    }

    TEST(ReflectedConfigDocumentTest, ACookerOfTheStemWinsOverAnEditableConfigOfTheSameStem) {
        RowsRegistry registry;
        const CookableConfig<ProbeDocumentRoot> cookable{"ProbeRows", false, registry.cookers};
        ConfigDom dom(R"(<root limit="4"/>)");

        auto opened = registry.Open("ProbeRows", dom);

        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        EXPECT_EQ(Require(opened->GetRoot()).type->Name(), "ProbeDocumentRoot");
    }

    TEST(ReflectedConfigDocumentTest, TheFirstElementOfAnEmptyOrAbsentListIsWrittenWithTheNameOfTheFile) {
        const RowsRegistry registry;
        for (const char* text : {R"(<Rows limit="4"><!-- kept --><list/><marks/></Rows>)", R"(<Rows limit="4"><!-- kept --></Rows>)"}) {
            SCOPED_TRACE(text);
            ConfigDom dom(text);
            auto opened = registry.Open("Rows", dom);
            ASSERT_TRUE(opened.has_value()) << opened.error().c_str();

            RowsOf(*opened).list.push_back(Row(7));
            RowsOf(*opened).marks.push_back(2);
            opened->NoteChange();
            opened->Apply();

            EXPECT_TRUE(Mentions(dom.Text(), R"(<list><row width="7")")) << dom.Text().c_str();
            EXPECT_FALSE(Mentions(dom.Text(), "<list><item")) << dom.Text().c_str();
            // A list the registry does not name keeps the name the reflected write gives
            EXPECT_TRUE(Mentions(dom.Text(), R"(<marks><item value="2"/></marks>)")) << dom.Text().c_str();
            EXPECT_TRUE(Mentions(dom.Text(), "<!-- kept -->")) << dom.Text().c_str();
            EXPECT_TRUE(Mentions(dom.Text(), R"(limit="4")")) << dom.Text().c_str();
        }
    }

    TEST(ReflectedConfigDocumentTest, AListThatHadElementsKeepsTheirNameWhenItGrowsAndWhenItEmptiesAndFillsAgain) {
        const RowsRegistry registry;
        ConfigDom dom(R"(<Rows><list><row width="1" height="2"/></list></Rows>)");
        auto opened = registry.Open("Rows", dom);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();

        RowsOf(*opened).list.push_back(Row(5));
        opened->NoteChange();
        opened->Apply();
        EXPECT_TRUE(Mentions(dom.Text(), R"(<list><row width="1" height="2"/><row width="5")")) << dom.Text().c_str();

        RowsOf(*opened).list.clear();
        opened->NoteChange();
        opened->Apply();
        EXPECT_FALSE(Mentions(dom.Text(), "<row")) << dom.Text().c_str();
        EXPECT_FALSE(Mentions(dom.Text(), "<item")) << dom.Text().c_str();

        RowsOf(*opened).list.push_back(Row(9));
        opened->NoteChange();
        opened->Apply();
        EXPECT_TRUE(Mentions(dom.Text(), R"(<list><row width="9")")) << dom.Text().c_str();
    }

    TEST(ReflectedConfigDocumentTest, AnUndoAndARedoOfAnInsertIntoAnEmptyListWriteTheSameFile) {
        const RowsRegistry registry;
        ConfigDom dom(R"(<Rows><list/></Rows>)");
        auto opened = registry.Open("Rows", dom);
        ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
        ReflectedConfigDocument& document = *opened;
        CommandHistory history;
        document.SetHistory(&history);
        const String before = dom.Text();

        RowsOf(document).list.push_back(Row(3));
        document.NoteChange();
        document.Apply();
        const String inserted = dom.Text();
        ASSERT_TRUE(Mentions(inserted, R"(<list><row width="3")")) << inserted.c_str();

        EXPECT_EQ(Undo(history, document), EditResult::Applied);
        document.Apply();
        EXPECT_EQ(dom.Text(), before);

        EXPECT_EQ(Redo(history, document), EditResult::Applied);
        document.Apply();
        EXPECT_EQ(dom.Text(), inserted);
    }

}  // namespace BECore::Tests
