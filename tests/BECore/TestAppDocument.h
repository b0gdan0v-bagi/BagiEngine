#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Format/Format.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/StringUtils.h>
#include <Widgets/AppDocuments/IAppDocument.h>
#include <Widgets/AppDocuments/IAppDocumentTool.h>

namespace BECore::Tests {

    /// A viewport tool that keeps what it was told and draws one rect of its own colour
    class RecordingDocumentTool final : public IAppDocumentTool {
    public:
        static constexpr uint8_t kMarkRed = 250;
        void OnPointer(const AppDocumentPointerEvent& event) override {
            events.push_back(event);
        }

        [[nodiscard]] bool OnWheel(const AppDocumentWheelEvent& event) override {
            wheels.push_back(event);
            return takesWheel;
        }

        void Draw(IRenderer& renderer, const Scene* /*scene*/) override {
            ++draws;
            renderer.DrawFilledRect(10.0f, 10.0f, 20.0f, 20.0f, Color{kMarkRed, 0, 0, 255});
        }

        [[nodiscard]] bool NeedsFrames() const override {
            return needsFrames;
        }

        [[nodiscard]] Vector<AppDocumentPointerPhase> Phases() const {
            Vector<AppDocumentPointerPhase> phases;
            for (const AppDocumentPointerEvent& event : events) {
                phases.push_back(event.phase);
            }
            return phases;
        }

        Vector<AppDocumentPointerEvent> events;
        Vector<AppDocumentWheelEvent> wheels;
        bool takesWheel = false;
        int draws = 0;
        bool needsFrames = false;
    };

    /// A document of one number, "saved" into a map by name, with a command `add` whose argument is a number and whatever panels a case gives it. Without `BE_CLASS`, so `AppDocuments::Discover` never
    /// makes it
    class TestAppDocument : public IAppDocument {
    public:
        explicit TestAppDocument(PoolString kind) : _kind(kind) {}

        [[nodiscard]] PoolString GetKind() const override {
            return _kind;
        }

        [[nodiscard]] StringView GetTitle() const override {
            return "Test Number";
        }

        [[nodiscard]] Vector<String> ListNames() const override {
            Vector<String> names;
            for (const auto& [name, value] : files) {
                names.push_back(name);
            }
            return names;
        }

        void DeclareCommands(Vector<AppDocumentCommand>& commands) override {
            AppDocumentCommand& add = commands.emplace_back();
            add.name = "add";
            add.title = "Add";
            add.argument = "what to add to the number";
            add.run = [this](StringView argument) -> AppDocumentResult {
                const Optional<int> amount = StringUtils::ParseNumber<int>(argument);
                if (!amount) {
                    return std::unexpected(String("Add what?"));
                }
                Set(_value + *amount);
                return {};
            };
        }

        [[nodiscard]] Span<const StringView> GetPanelAssets() const override {
            return {panels.data(), panels.size()};
        }

        [[nodiscard]] IAppDocumentTool* GetViewportTool() override {
            return hasTool ? &tool : nullptr;
        }

        [[nodiscard]] Vector<String> GetDocumentFiles() const override {
            return documentFiles;
        }

        AppDocumentResult New(StringView name) override {
            if (files.find(String(name)) != files.end()) {
                return std::unexpected(String("The name is taken"));
            }
            Take(name, 0);
            return {};
        }

        AppDocumentResult Open(StringView name) override {
            const auto found = files.find(String(name));
            if (found == files.end() || failOpen) {
                return std::unexpected(String("There is no such document"));
            }
            Take(name, found->second);
            return {};
        }

        AppDocumentResult Save() override {
            if (failSave) {
                return std::unexpected(String("The disk is full"));
            }
            files[_name] = _value;
            _history.MarkSaved();
            return {};
        }

        void Close() override {
            ++closes;
            _name.clear();
            _path.clear();
            _history.Clear();
        }

        [[nodiscard]] StringView GetDocumentPath() const override {
            return _path;
        }

        [[nodiscard]] const CommandHistory& GetHistory() const override {
            return _history;
        }

        [[nodiscard]] StringView GetDocumentName() const override {
            return _name;
        }

        EditResult JumpTo(size_t position) override {
            if (!TakesSteps()) {
                return EditResult::NothingToDo;
            }
            return _history.JumpTo(position, [this](IEditCommand& command, EditSide side) {
                const SetCommand& set = static_cast<SetCommand&>(command);
                _value = side == EditSide::Before ? set.before : set.after;
                return true;
            });
        }

        /// An edit of the person: one step
        void Set(int value) {
            EditStep step;
            step.label = "Set";
            step.commands.push_back(MakeUnique<SetCommand>(_value, value));
            _value = value;
            _history.Push(std::move(step));
        }

        [[nodiscard]] int GetValue() const {
            return _value;
        }

        RecordingDocumentTool tool;
        bool hasTool = false;
        HashMap<String, int> files;
        Vector<StringView> panels;
        /// None by default: its documents are no files of the disk
        Vector<String> documentFiles;
        bool failSave = false;
        bool failOpen = false;
        int closes = 0;

    private:
        class SetCommand : public IEditCommand {
        public:
            SetCommand(int before, int after) : before(before), after(after) {}

            int before;
            int after;
        };

        void Take(StringView name, int value) {
            _name = String(name);
            _path = Format("assets/test_documents/{}.txt", name);
            _value = value;
            _history.Clear();
        }

        PoolString _kind;
        String _name;
        String _path;
        int _value = 0;
        CommandHistory _history;
    };

}  // namespace BECore::Tests
