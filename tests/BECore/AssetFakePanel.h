#pragma once

#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Widgets/PanelAssets/PanelControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// An `IPanelControl` over a panel asset text, with the sources of its own: what the control tests register in place of an `AssetPanelWidget`
    class AssetFakePanel final : public IPanelControl {
    public:
        AssetFakePanel(StringView id, StringView openCommand, StringView assetText, PanelWindowKind kind = PanelWindowKind::Floating)
            : _id(id), _title(Format("{} title", id)), _openCommand(openCommand), _kind(kind) {
            const PanelLoadResult loaded = LoadPanelAsset(assetText);
            EXPECT_TRUE(loaded.issues.empty());
            _asset = loaded.asset;
            if (_asset) {
                _commands = CollectPanelCommands(*_asset);
            }
            if (!_openCommand.empty()) {
                _commands.push_back(_openCommand);
            }
        }

        /// What the panel's bindings read; a test registers its objects here
        PanelDataSources sources;
        bool open = true;
        /// The bind of the last write the control told the panel of
        String writtenBind;

        const String& GetPanelId() const override {
            return _id;
        }
        const String& GetPanelTitle() const override {
            return _title;
        }
        PanelWindowKind GetWindowKind() const override {
            return _kind;
        }
        bool IsPanelOpen() const override {
            return open;
        }
        const String& GetOpenCommand() const override {
            return _openCommand;
        }
        Span<const String> GetPanelCommands() const override {
            return {_commands.data(), _commands.size()};
        }
        const PanelAsset* GetPanelAsset() const override {
            return _asset.Get();
        }
        const PanelDataSources& GetPanelSources() const override {
            return sources;
        }

        void OnOutsideWrite(StringView bind) override {
            writtenBind = String(bind);
        }

    private:
        String _id;
        String _title;
        String _openCommand;
        PanelWindowKind _kind;
        IntrusivePtr<PanelAsset> _asset;
        Vector<String> _commands;
    };

}  // namespace BECore::Tests
