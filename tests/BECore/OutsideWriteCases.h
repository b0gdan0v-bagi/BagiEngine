#pragma once

// What a kind of editor document answers so that OutsideWriteTest.cpp can hold it to the rule of that file: an adapter a kind, with a factory below.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ConfigReloadSupport.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
// An editor header: it is what keeps every file that includes this one out of a build without the editor (tests/CMakeLists.txt)
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore::Tests {

    /// What somebody else does to the file of an open document
    CORE_ENUM(OutsideWrite, uint8_t, ValidChange, BrokenText, FileGone, EngineStamp)

    /// The error toasts shown while it lives: how a person is told that a save was refused
    class ErrorToasts : public SubscriptionHolder {
    public:
        ErrorToasts() {
            Subscribe<EditorToastEvent, &ErrorToasts::OnToast>(this);
        }

        [[nodiscard]] size_t GetCount() const {
            return _count;
        }

    private:
        void OnToast(const EditorToastEvent& event) {
            _count += event.level == ToastLevel::Error ? 1 : 0;
        }

        size_t _count = 0;
    };

    /// A config manager that watches its files over a fake backend, so that a case says when the program notices a change
    class WatchedConfigs {
    public:
        WatchedConfigs() = default;
        WatchedConfigs(const WatchedConfigs&) = delete;
        WatchedConfigs& operator=(const WatchedConfigs&) = delete;

        ~WatchedConfigs() {
            manager.StopWatching();
            _watcher.Stop();
        }

        /// Loads the configs of `files`, which the caller has mounted, and the documents of @p roots, then watches them
        void Start(const ContentRootRegistry* roots = nullptr) {
            files.Initialize();
            manager.Initialize();
            if (roots != nullptr) {
                manager.LoadContentRoots(*roots);
            }
            _fake = New<FakeFileWatchBackend>();
            _watcher.Start(IntrusivePtr<IFileWatchBackend>(_fake));
            manager.StartWatching(_watcher);
        }

        /// The manager takes in the change of @p file, or fails to; a change it does not notice at all fails the case
        void Announce(const Path& file) {
            const ChangeRecorder changes;
            const FailureRecorder failures;
            Require(_fake).Emit(file);
            _watcher.Update(_now);
            _now = After(_now);
            _watcher.Update(_now);
            EXPECT_FALSE(changes.names.empty() && failures.names.empty()) << "the manager did not notice " << file.View().data();
        }

        FileSystem files;
        ConfigManager manager{files};

    private:
        FileWatcher _watcher{files};
        IntrusivePtr<FakeFileWatchBackend> _fake;
        double _now = 0.0;
    };

    /// One editor document over files of its own, driven as its person or its client drives it
    class OutsideWriteDocument {
    public:
        virtual ~OutsideWriteDocument() = default;

        [[nodiscard]] virtual EditorDocumentKind GetKind() const = 0;

        /// Makes the files below @p folder, an empty one, and opens the document; a failure is fatal for the case
        virtual void Open(const Path& folder) = 0;

        /// Edit A: a change of one element, left unsaved
        virtual void Edit() = 0;

        /// The Save of the person or the client; false when they were told that it was refused
        [[nodiscard]] virtual bool Save() = 0;

        [[nodiscard]] virtual bool IsUnsaved() = 0;

        /// The file the document reads and a save writes
        [[nodiscard]] virtual Path File() const = 0;

        /// What the file holds after another writer changed an element edit A did not
        [[nodiscard]] virtual String OtherText() const = 0;

        /// Whether the engine writes a stamp of its own into the file, which WriteStamp() then does
        [[nodiscard]] virtual bool HasStamp() const {
            return false;
        }

        virtual void WriteStamp() {}

        /// A text the file holds exactly when edit A is in it
        [[nodiscard]] virtual StringView EditMark() const = 0;

        /// A text the file holds exactly when the other writer's change is in it, of a ValidChange or an EngineStamp
        [[nodiscard]] virtual StringView OtherMark(OutsideWrite write) const = 0;

        /// The program learns of a change of the file the way this kind does ahead of a Save
        virtual void Announce() = 0;

        /// Whether a drop of edit A was told otherwise than by a refused Save: a notice, a note of the answer
        [[nodiscard]] virtual bool ToldOfDrop() = 0;

        // What follows a save that could not write (FailedSaveSequenceTest.cpp); a kind overrides what it has

        /// Whether the live object holds edit A; nothing while the kind cannot show it
        [[nodiscard]] virtual Optional<bool> LiveHasEdit() = 0;

        /// The file is read again with nobody asking to drop anything
        virtual void Reload() {
            Announce();
        }

        /// The person asks to drop the edits and take the file
        virtual void Discard() {}

        /// Another document, or another part of this one, is shown and then this one again
        virtual void SwitchAndBack() {}

        /// True when a step was taken back
        [[nodiscard]] virtual bool Undo() {
            return false;
        }

        /// True when a step was applied again
        [[nodiscard]] virtual bool Redo() {
            return false;
        }
    };

    /// What the documents of the `doc_*` methods share: an edit, a save and an unsaved mark as `doc_set`, `doc_save` and a row of `doc_list` give them
    class ContentDocumentCase : public OutsideWriteDocument {
    public:
        void Edit() override {
            const std::expected<void, ControlError> written = _document->Set(EditAddress(), EditedValue());
            EXPECT_TRUE(written.has_value()) << written.error().message.c_str();
        }

        [[nodiscard]] bool Save() override {
            const std::expected<Vector<String>, ControlError> saved = _document->Save();
            if (!saved) {
                return false;
            }
            for (const String& note : *saved) {
                _told = _told || note.find("dropped") != String::npos;
            }
            return true;
        }

        [[nodiscard]] bool IsUnsaved() override {
            return _document->GetInfo().dirty;
        }

        [[nodiscard]] bool ToldOfDrop() override {
            return _told;
        }

        // A read of a file that cannot be read is refused, so the kind shows nothing then
        [[nodiscard]] Optional<bool> LiveHasEdit() override {
            const std::expected<PropertyValue, ControlError> value = _document->Get(EditAddress());
            return value ? Optional<bool>(IsEdited(*value)) : std::nullopt;
        }

        [[nodiscard]] bool Undo() override {
            CommandHistory* const steps = _document->PeekSteps();
            return steps != nullptr && steps->CanUndo() && Jump(steps->GetPosition() - 1);
        }

        [[nodiscard]] bool Redo() override {
            CommandHistory* const steps = _document->PeekSteps();
            return steps != nullptr && steps->CanRedo() && Jump(steps->GetPosition() + 1);
        }

    protected:
        /// The property path edit A writes, and the text it writes there
        [[nodiscard]] virtual StringView EditPath() const = 0;
        [[nodiscard]] virtual StringView EditValue() const {
            return {};
        }

        /// The whole address and value of edit A, for a property of a component or one that is no text
        [[nodiscard]] virtual ContentAddress EditAddress() const {
            ContentAddress address;
            address.path = String(EditPath());
            return address;
        }

        [[nodiscard]] virtual PropertyValue EditedValue() const {
            return PropertyValue(std::in_place_type<String>, String(EditValue()));
        }

        /// Whether @p value, read at EditAddress(), is the one edit A wrote
        [[nodiscard]] virtual bool IsEdited(const PropertyValue& value) const {
            return value == EditedValue();
        }

        /// Keeps what `doc_open` gave; fatal without a document
        void Take(const std::expected<ContentDocument*, ControlError>& opened) {
            ASSERT_TRUE(opened.has_value()) << opened.error().message.c_str();
            ASSERT_NE(*opened, nullptr);
            _document = *opened;
        }

        ContentDocument* _document = nullptr;  // of the source of the adapter

    private:
        [[nodiscard]] bool Jump(size_t position) {
            const std::expected<EditResult, ControlError> jumped = _document->JumpTo(position);
            return jumped && *jumped == EditResult::Applied;
        }

        bool _told = false;
    };

    /// A config opened as objects, edited and saved by a person at the Config Editor
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeReflectedConfigCase();
    /// A hand-read config with a shape, a client's document
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeShapedConfigCase();
    /// A document of a content root, a client's
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeContentRootCase();
    /// The manifest of a project, which the engine stamps
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeProjectManifestCase();
    /// The help of the component fields, edited by a person at the Field Help panel
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeFieldHelpCase();

    /// The active scene in the Scene Editor; the other writer changes it and another scene of the file
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeSceneCase();
    /// The same, the other writer changing another scene alone
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeOtherSceneCase();
    /// A node file, a client's document
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeNodeFileCase();
    /// A `.ui.xml` screen, a client's document
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeScreenCase();
    /// A `.material.xml`, a client's document
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeMaterialCase();
    /// The open document of an app, saved through AppDocuments
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeAppDocumentCase();

    /// The sprite library, edited by a person at its panel
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeSpriteLibraryCase();
    /// The string table, edited by a person at its panel
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeStringTableCase();
    /// The themes, edited by a person at the Theme Editor
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeThemeCase();
    /// The app's particle presets, written by the Particle Editor
    [[nodiscard]] UniquePtr<OutsideWriteDocument> MakeParticlePresetsCase();

}  // namespace BECore::Tests
