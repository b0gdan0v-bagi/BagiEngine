#include "ViewportToolbarModel.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Generated/ViewportToolbarModel.gen.hpp>
#include <Physics/PhysicsDebugDraw.h>
#include <Widgets/Icons/IconsLucide.h>
#include <cmath>

namespace BECore {

    namespace {

        // In the order of the enums (ViewportAspect, SafeAreaSimulation). The icon names the control (the shape of the image, the safe area), so a combo
        // that shows the current value tells what it is
        constexpr const char* kAspectLabels[] = {ICON_LC_MAXIMIZE " Free", ICON_LC_PROPORTIONS " 16:9", ICON_LC_PROPORTIONS " 4:3", ICON_LC_PROPORTIONS " 21:9", ICON_LC_PROPORTIONS " 9:16"};
        constexpr const char* kSafeAreaLabels[] = {ICON_LC_SHIELD_CHECK " No safe area", ICON_LC_SHIELD_CHECK " Notch", ICON_LC_SHIELD_CHECK " Side insets", ICON_LC_SHIELD_CHECK " Device"};
        static_assert(std::size(kAspectLabels) == EnumUtils<ViewportAspect>::Count());
        static_assert(std::size(kSafeAreaLabels) == EnumUtils<SafeAreaSimulation>::Count());
        // In the order of QualityLevel and RenderPlatform
        constexpr const char* kQualityNames[] = {"Low", "Medium", "High"};
        constexpr const char* kPlatformLabels[] = {ICON_LC_MONITOR " Desktop", ICON_LC_SMARTPHONE " Android", ICON_LC_SMARTPHONE " iOS", ICON_LC_GLOBE " Web"};
        static_assert(std::size(kQualityNames) == EnumUtils<QualityLevel>::Count());
        static_assert(std::size(kPlatformLabels) == EnumUtils<RenderPlatform>::Count());
        constexpr const char* kQualityAsSetLabel = ICON_LC_GAUGE " As set";
        // The rows of the quality combo: As set, the levels, a separator, the platforms
        constexpr int32_t kQualityRowAsSet = 0;
        constexpr int32_t kQualityRowFirstLevel = 1;
        constexpr int32_t kQualityRowFirstPlatform = kQualityRowFirstLevel + static_cast<int32_t>(std::size(kQualityNames)) + 1;
        constexpr const char* kCustomLabel = ICON_LC_RULER " Custom...";
        constexpr const char* kViewAutoLabel = ICON_LC_EYE " Auto";
        constexpr const char* kViewDefaultLabel = ICON_LC_EYE " Default";
        // The rows of the view combo before the variants: Auto, then the default view
        constexpr int32_t kViewRowAuto = 0;
        constexpr int32_t kViewRowDefault = 1;
        constexpr int32_t kViewRowFirstVariant = 2;
        // The switch of a canvas whose node has no name
        constexpr const char* kUnnamedCanvas = "(unnamed)";
        constexpr const char* kDegreeSign = "\xc2\xb0";
        // A device at least this wide (logical points, portrait) is shown with the tablet icon
        constexpr uint32_t kTabletMinWidth = 600;

        // A physics checkbox of the view and the option of the debug draw it shows
        struct PhysicsSwitch {
            bool ViewportToolbarView::* shown;
            bool PhysicsDebugDrawOptions::* option;
        };
        constexpr PhysicsSwitch kPhysicsSwitches[] = {
            {&ViewportToolbarView::physics, &PhysicsDebugDrawOptions::enabled},      {&ViewportToolbarView::physicsShapes, &PhysicsDebugDrawOptions::shapes},
            {&ViewportToolbarView::physicsBounds, &PhysicsDebugDrawOptions::bounds}, {&ViewportToolbarView::physicsContacts, &PhysicsDebugDrawOptions::contacts},
            {&ViewportToolbarView::physicsJoints, &PhysicsDebugDrawOptions::joints},
        };

        // The rows of the size combo: the aspects, a separator, the devices, a separator, Custom...
        constexpr int32_t kAspectRows = static_cast<int32_t>(std::size(kAspectLabels));
        constexpr int32_t kFirstDeviceRow = kAspectRows + 1;

        int32_t DeviceCount() {
            return static_cast<int32_t>(UIPreview::GetDevices().size());
        }

        int32_t CustomRow() {
            return kFirstDeviceRow + DeviceCount() + 1;
        }

        // The icon and the name of a device in the size combo
        String DeviceLabel(const PreviewDevice& device) {
            return Format("{} {} ({}x{})", device.width >= kTabletMinWidth ? ICON_LC_TABLET : ICON_LC_SMARTPHONE, device.name, device.width, device.height);
        }

        // A device of this build, so the Device safe area and the device row apply; not for a custom shape or an index this build lacks
        bool HasDevice(const PreviewShape& shape) {
            return !shape.custom && shape.device >= 0 && shape.device < DeviceCount();
        }

        int32_t SizeRowOf(const PreviewShape& shape) {
            if (shape.custom) {
                return CustomRow();
            }
            if (HasDevice(shape)) {
                return kFirstDeviceRow + shape.device;
            }
            return static_cast<int32_t>(shape.aspect);
        }

        bool IsFree(const PreviewShape& shape) {
            return !shape.custom && !HasDevice(shape) && shape.aspect == ViewportAspect::Free;
        }

        // The ratio of an aspect preset as its row of the size combo names it, after the icon
        StringView AspectName(ViewportAspect aspect) {
            const StringView label = kAspectLabels[static_cast<size_t>(aspect)];
            return label.substr(label.find(' ') + 1);
        }

        // The text of a variant in the view combo: its name, or its number when it has none
        String VariantLabel(const SceneViewVariant& variant, size_t index) {
            return variant.name.Empty() ? Format("{} #{}", ICON_LC_EYE, index) : Format("{} {}", ICON_LC_EYE, variant.name.ToStringView());
        }

        bool SameSnap(const Gizmo::SnapSettings& left, const Gizmo::SnapSettings& right) {
            return left.position == right.position && left.angle == right.angle && left.scale == right.scale && left.positionStep == right.positionStep && left.angleStep == right.angleStep &&
                   left.scaleStep == right.scaleStep;
        }

        // The same nodes with the same names in the same order
        bool SameCanvases(Span<const CanvasSwitchRow> canvases, const Vector<CanvasSwitchRow>& kept) {
            if (canvases.size() != kept.size()) {
                return false;
            }
            for (size_t i = 0; i < canvases.size(); ++i) {
                if (canvases[i].nodeId != kept[i].nodeId || canvases[i].name != kept[i].name) {
                    return false;
                }
            }
            return true;
        }

        // The variant names of @p variants equal @p names
        bool SameNames(Span<const SceneViewVariant> variants, const Vector<PoolString>& names) {
            if (variants.size() != names.size()) {
                return false;
            }
            for (size_t i = 0; i < variants.size(); ++i) {
                if (variants[i].name != names[i]) {
                    return false;
                }
            }
            return true;
        }

    }  // namespace

    ViewportToolbarModel::ViewportToolbarModel() {
        const Span<const PreviewDevice> devices = UIPreview::GetDevices();
        _view.sizeItems.reserve(static_cast<size_t>(CustomRow()) + 1);
        const auto addRow = [this](String text, bool separator) {
            ViewportSizeItem& item = _view.sizeItems.emplace_back();
            item.text = std::move(text);
            item.separator = separator;
        };
        for (const char* label : kAspectLabels) {
            addRow(label, false);
        }
        addRow({}, true);
        for (const PreviewDevice& device : devices) {
            addRow(DeviceLabel(device), false);
        }
        addRow({}, true);
        addRow(kCustomLabel, false);
        for (const char* label : kSafeAreaLabels) {
            _view.safeAreaItems.push_back(label);
        }
        const size_t shapeDevices = std::min(devices.size(), kMaxShapeDevices);
        _view.devices.resize(shapeDevices);
        for (size_t i = 0; i < shapeDevices; ++i) {
            _view.devices[i].name = String(devices[i].name.data(), devices[i].name.size());
        }
        const auto addQualityRow = [this](String text, bool separator) {
            ViewportSizeItem& item = _view.qualityItems.emplace_back();
            item.text = std::move(text);
            item.separator = separator;
        };
        addQualityRow(kQualityAsSetLabel, false);
        for (const char* name : kQualityNames) {
            addQualityRow(Format("{} {}", ICON_LC_GAUGE, name), false);
        }
        addQualityRow({}, true);
        for (const RenderPlatform platform : EnumUtils<RenderPlatform>::Values()) {
            const QualityLevel level = CoreManager::GetRenderQuality().GetDefaultLevel(platform);
            addQualityRow(Format("{}: {}", kPlatformLabels[static_cast<size_t>(platform)], kQualityNames[static_cast<size_t>(level)]), false);
        }
        _view.viewItems.push_back(kViewAutoLabel);
        _view.viewItems.push_back(kViewDefaultLabel);
        PublishCamera(0.0f, false);
        WriteView();
        SyncButtonTexts(nullptr);
    }

    ViewportToolbarModel::~ViewportToolbarModel() {
        CoreManager::GetRenderQuality().SetPreview(std::nullopt);
    }

    TypedRef ViewportToolbarModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ViewportToolbarModel::Initialize() {
        Subscribe<EditorPreferencesChangedEvent, &ViewportToolbarModel::OnPreferencesChanged>(this);
        Subscribe<ScenesWillRestoreEvent, &ViewportToolbarModel::OnScenesWillRestore>(this);
        _registration = ViewportToolbarRegistry::GetInstance().Register(*this);
    }

    void ViewportToolbarModel::Update() {
        Sync();
    }

    void ViewportToolbarModel::EndUpdate() {
        Sync();
    }

    void ViewportToolbarModel::Sync() {
        const SceneManager* scenes = CoreManager::FindSceneManager();
        const Scene* scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        ReadView(scene);
        ReadCanvasRows();
        if (_forcedView && !GetForcedView(scene)) {
            _forcedView = std::nullopt;
        }
        SyncScene(scene);
        WriteView();
        SyncButtonTexts(scene);
        EmitChanges();
    }

    bool ViewportToolbarModel::RunCommand(StringView id, StringView /*argument*/) {
        if (id == EditorCommandIds::kViewportInputMode.View()) {
            if (!CoreManager::GetPlaySession().IsEditing()) {
                _inputMode = _inputMode == ViewportInputMode::Play ? ViewportInputMode::Edit : ViewportInputMode::Play;
            }
        } else if (id == EditorCommandIds::kViewportToolTranslate.View()) {
            _gizmo.tool = Gizmo::Tool::Translate;
        } else if (id == EditorCommandIds::kViewportToolRotate.View()) {
            _gizmo.tool = Gizmo::Tool::Rotate;
        } else if (id == EditorCommandIds::kViewportToolScale.View()) {
            _gizmo.tool = Gizmo::Tool::Scale;
        } else if (id == EditorCommandIds::kViewportToolCollider.View()) {
            _gizmo.tool = Gizmo::Tool::Collider;
        } else if (id == EditorCommandIds::kViewportGizmoSpace.View()) {
            _gizmo.space = _gizmo.space == Gizmo::Space::World ? Gizmo::Space::Local : Gizmo::Space::World;
        } else if (id == EditorCommandIds::kViewportSnap.View()) {
            Gizmo::SnapSettings& snap = _gizmo.snap;
            const bool anyOn = snap.position || snap.angle || snap.scale;
            snap.position = snap.angle = snap.scale = !anyOn;
        } else if (id == EditorCommandIds::kViewportPreviewOff.View()) {
            CoreManager::GetRenderQuality().SetPreview(std::nullopt);
        } else {
            return false;
        }
        WriteView();
        return true;
    }

    void ViewportToolbarModel::SetTool(Gizmo::Tool tool) {
        _gizmo.tool = tool;
        WriteView();
    }

    void ViewportToolbarModel::ToggleSpace() {
        RunCommand(EditorCommandIds::kViewportGizmoSpace.View(), {});
    }

    PreviewSettings ViewportToolbarModel::GetPreview() const {
        return {_shape, _safeArea, _overlays};
    }

    Optional<int32_t> ViewportToolbarModel::GetForcedView(const Scene* scene) const {
        if (!_forcedView || scene == nullptr || scene->GetName() != _forcedViewScene) {
            return std::nullopt;
        }
        const int32_t variants = static_cast<int32_t>(scene->GetViewVariants().size());
        return *_forcedView >= -1 && *_forcedView < variants ? _forcedView : std::nullopt;
    }

    void ViewportToolbarModel::PublishCamera(float zoomPercent, bool moved) {
        _view.cameraMoved = moved;
        const int32_t shown = static_cast<int32_t>(std::lround(zoomPercent));
        if (_zoomShown != shown) {
            _zoomShown = shown;
            _view.zoomText = Format("{:3}%", shown);
        }
    }

    void ViewportToolbarModel::PublishCanvases(const Scene* scene, Span<const CanvasSwitchRow> canvases) {
        // A switch clicked in this frame's draw counts before the rows may be made again for the new list
        ReadCanvasRows();
        if (scene != _canvasScene) {
            _canvasScene = scene;
            _disabledNodes.clear();
        } else if (SameCanvases(canvases, _canvasList)) {
            return;
        }
        _canvasList.assign(canvases.begin(), canvases.end());
        _view.canvases.resize(canvases.size());
        for (size_t i = 0; i < canvases.size(); ++i) {
            ViewportCanvasRow& row = _view.canvases[i];
            const PoolString name = canvases[i].name;
            row.name = name.Empty() ? String(kUnnamedCanvas) : String(name.ToStringView().data(), name.ToStringView().size());
            row.enabled = std::find(_disabledNodes.begin(), _disabledNodes.end(), canvases[i].nodeId) == _disabledNodes.end();
        }
        _view.hasCanvases = !canvases.empty();
    }

    bool ViewportToolbarModel::IsCanvasEnabled(const SceneNode* node) const {
        return std::find(_disabledNodes.begin(), _disabledNodes.end(), node->GetRuntimeId()) == _disabledNodes.end();
    }

    void ViewportToolbarModel::ClearFindingsOverlay() {
        _overlays.findings = false;
        _view.overlayFindings = false;
    }

    uint64_t ViewportToolbarModel::GetShapeMask() const {
        uint64_t mask = 0;
        for (size_t i = 0; i < _view.devices.size(); ++i) {
            if (_view.devices[i].checked) {
                mask |= uint64_t{1} << i;
            }
        }
        return mask;
    }

    void ViewportToolbarModel::ReadCanvasRows() {
        const size_t count = std::min(_view.canvases.size(), _canvasList.size());
        for (size_t i = 0; i < count; ++i) {
            const uint64_t node = _canvasList[i].nodeId;
            const auto found = std::find(_disabledNodes.begin(), _disabledNodes.end(), node);
            const bool wasEnabled = found == _disabledNodes.end();
            if (_view.canvases[i].enabled == wasEnabled) {
                continue;
            }
            if (wasEnabled) {
                _disabledNodes.push_back(node);
            } else {
                _disabledNodes.erase(found);
            }
        }
    }

    void ViewportToolbarModel::OnScenesWillRestore() {
        // The canvases are made anew: the list and the switches start over
        _disabledNodes.clear();
        _canvasList.clear();
        _canvasScene = nullptr;
    }

    void ViewportToolbarModel::OnPreferencesChanged(const EditorPreferencesChangedEvent& event) {
        // The stored choice is also what the editor was last told, so applying it tells nothing back
        _storedPreview = event.GetPreview();
        _shape = _storedPreview.shape;
        _safeArea = _storedPreview.safeArea;
        _overlays = _storedPreview.overlays;
        _storedInputMode = event.viewportInputMode;
        _inputMode = _storedInputMode;
        // The view must show it before the next Update reads the view back, or the old fields would be taken for the user's
        WriteView();
    }

    void ViewportToolbarModel::ReadView(const Scene* scene) {
        if (_view.sizeRow != _writtenSizeRow) {
            ChooseSizeRow(_view.sizeRow);
        }
        if (_view.viewRow != _writtenViewRow) {
            ChooseViewRow(scene, _view.viewRow);
        }
        if (_view.qualityRow != _writtenQualityRow) {
            ChooseQualityRow(_view.qualityRow);
        }
        if (_view.safeAreaRow != _writtenSafeAreaRow && _view.safeAreaRow >= 0 && static_cast<size_t>(_view.safeAreaRow) < EnumUtils<SafeAreaSimulation>::Count()) {
            _safeArea = static_cast<SafeAreaSimulation>(_view.safeAreaRow);
        }
        _shape.customWidth = _view.customWidth;
        _shape.customHeight = _view.customHeight;
        _shape.rotated = _view.rotated;
        _overlays.safeArea = _view.overlaySafeArea;
        _overlays.viewBounds = _view.overlayViewBounds;
        _overlays.canvasBounds = _view.overlayCanvasBounds;
        _overlays.touchTargets = _view.overlayTouchTargets;
        _overlays.regions = _view.overlayRegions;
        _overlays.elementRects = _view.overlayElementRects;
        _overlays.anchors = _view.overlayAnchors;
        _overlays.designRect = _view.overlayDesignRect;
        _overlays.findings = _view.overlayFindings;
        static_assert(std::size(kPhysicsSwitches) == kPhysicsSwitchCount);
        PhysicsDebugDrawOptions& physics = PhysicsDebugDraw::GetInstance().GetOptions();
        for (size_t i = 0; i < kPhysicsSwitchCount; ++i) {
            const bool shown = _view.*kPhysicsSwitches[i].shown;
            if (shown != _writtenPhysics[i]) {
                physics.*kPhysicsSwitches[i].option = shown;
            }
        }
        if (_view.inputMode != _writtenInputMode) {
            _inputMode = _view.inputMode;
        }
        _gizmo.snap.position = _view.snapPosition;
        _gizmo.snap.angle = _view.snapAngle;
        _gizmo.snap.scale = _view.snapScale;
        _gizmo.snap.positionStep = _view.positionStep;
        _gizmo.snap.angleStep = _view.angleStep;
        _gizmo.snap.scaleStep = _view.scaleStep;
    }

    void ViewportToolbarModel::ChooseSizeRow(int32_t row) {
        // A device brings its own safe area; any other size drops it. The user can pick another simulation after either
        const auto dropDeviceSafeArea = [this] {
            if (_safeArea == SafeAreaSimulation::Device) {
                _safeArea = SafeAreaSimulation::None;
            }
        };
        if (row >= 0 && row < kAspectRows) {
            _shape.aspect = static_cast<ViewportAspect>(row);
            _shape.device = -1;
            _shape.custom = false;
            dropDeviceSafeArea();
        } else if (row >= kFirstDeviceRow && row < kFirstDeviceRow + DeviceCount()) {
            _shape.device = row - kFirstDeviceRow;
            _shape.custom = false;
            _safeArea = SafeAreaSimulation::Device;
        } else if (row == CustomRow()) {
            _shape.custom = true;
            dropDeviceSafeArea();
        }
    }

    void ViewportToolbarModel::ChooseQualityRow(int32_t row) {
        RenderQuality& quality = CoreManager::GetRenderQuality();
        const int32_t platform = row - kQualityRowFirstPlatform;
        const int32_t level = row - kQualityRowFirstLevel;
        if (row == kQualityRowAsSet) {
            quality.SetPreview(std::nullopt);
        } else if (level >= 0 && level < static_cast<int32_t>(std::size(kQualityNames))) {
            _qualityPlatform.reset();
            quality.SetPreview(static_cast<QualityLevel>(level));
        } else if (platform >= 0 && platform < static_cast<int32_t>(std::size(kPlatformLabels))) {
            _qualityPlatform = static_cast<RenderPlatform>(platform);
            quality.SetPreview(quality.GetDefaultLevel(*_qualityPlatform));
        }
    }

    void ViewportToolbarModel::WriteQuality() {
        const RenderQuality& quality = CoreManager::GetRenderQuality();
        const Optional<QualityLevel> preview = quality.GetPreview();
        if (!preview) {
            _qualityPlatform.reset();
            _writtenQualityRow = kQualityRowAsSet;
        } else if (_qualityPlatform && quality.GetDefaultLevel(*_qualityPlatform) == *preview) {
            _writtenQualityRow = kQualityRowFirstPlatform + static_cast<int32_t>(*_qualityPlatform);
        } else {
            _writtenQualityRow = kQualityRowFirstLevel + static_cast<int32_t>(*preview);
        }
        _view.qualityRow = _writtenQualityRow;
        _view.previewing = preview.has_value();
        if (preview && preview != _badgeQuality) {
            _badgeQuality = preview;
            _view.qualityBadge = Format("Preview: {}", kQualityNames[static_cast<size_t>(*preview)]);
        }
    }

    void ViewportToolbarModel::ChooseViewRow(const Scene* scene, int32_t row) {
        if (row == kViewRowAuto) {
            _forcedView = std::nullopt;
            return;
        }
        if (scene == nullptr || row < kViewRowDefault || row >= kViewRowFirstVariant + static_cast<int32_t>(scene->GetViewVariants().size())) {
            return;
        }
        _forcedView = row - kViewRowFirstVariant;
        _forcedViewScene = scene->GetName();
    }

    void ViewportToolbarModel::SyncScene(const Scene* scene) {
        _view.hasScene = scene != nullptr;
        const Span<const SceneViewVariant> variants = scene != nullptr ? scene->GetViewVariants() : Span<const SceneViewVariant>{};
        _view.hasViews = !variants.empty();
        if (scene != _itemsScene || !SameNames(variants, _itemsNames)) {
            _itemsScene = scene;
            _itemsNames.clear();
            _view.viewItems.resize(static_cast<size_t>(kViewRowFirstVariant));
            for (size_t i = 0; i < variants.size(); ++i) {
                _itemsNames.push_back(variants[i].name);
                _view.viewItems.push_back(VariantLabel(variants[i], i));
            }
        }

        if (scene == nullptr) {
            _hasTextView = false;
            _view.viewText.clear();
            return;
        }
        // The view the scene drew with last, picked by the size of the image or forced by the combo
        const ActiveSceneView active = scene->GetActiveView();
        if (!_hasTextView || !(active == _textView)) {
            _hasTextView = true;
            _textView = active;
            const StringView name = active.index < 0 ? StringView("default") : active.name.ToStringView();
            _view.viewText = Format("View: {} {:.0f} x {:.0f}", name, active.width, active.height);
        }
    }

    void ViewportToolbarModel::SyncButtonTexts(const Scene* scene) {
        if (!_snapShown || !SameSnap(*_snapShown, _gizmo.snap)) {
            _snapShown = _gizmo.snap;
            MakeSnapText();
        }
        const Optional<int32_t> forced = GetForcedView(scene);
        const PoolString forcedName = forced && *forced >= 0 ? scene->GetViewVariants()[static_cast<size_t>(*forced)].name : PoolString{};
        if (!_badgeShape || !(*_badgeShape == _shape) || _badgeView != forced || _badgeViewName != forcedName) {
            _badgeShape = _shape;
            _badgeView = forced;
            _badgeViewName = forcedName;
            MakeSizeBadge(scene);
        }
    }

    void ViewportToolbarModel::MakeSnapText() {
        String& text = _view.snapText;
        text = "Snap";
        const char* separator = ": ";
        const auto addStep = [&text, &separator](bool on, float step, const char* unit) {
            if (on) {
                text += Format("{}{:g}{}", separator, step, unit);
                separator = ", ";
            }
        };
        addStep(_gizmo.snap.position, _gizmo.snap.positionStep, "");
        addStep(_gizmo.snap.angle, _gizmo.snap.angleStep, kDegreeSign);
        addStep(_gizmo.snap.scale, _gizmo.snap.scaleStep, "x");
    }

    void ViewportToolbarModel::MakeSizeBadge(const Scene* scene) {
        String& text = _view.sizeBadge;
        text.clear();
        if (_shape.custom) {
            text = Format("{} x {}", _shape.customWidth, _shape.customHeight);
        } else if (HasDevice(_shape)) {
            const StringView name = UIPreview::GetDevices()[static_cast<size_t>(_shape.device)].name;
            text.assign(name.data(), name.size());
        } else if (!IsFree(_shape)) {
            const StringView name = AspectName(_shape.aspect);
            text.assign(name.data(), name.size());
        }
        if (_shape.rotated && !IsFree(_shape)) {
            text += ", rotated";
        }
        if (!_badgeView) {
            return;
        }
        if (!text.empty()) {
            text += ", ";
        }
        if (*_badgeView < 0) {
            text += "Default";
        } else if (_badgeViewName.Empty()) {
            text += Format("#{}", *_badgeView);
        } else {
            const StringView name = _badgeViewName.ToStringView();
            text.append(name.data(), name.size());
        }
    }

    void ViewportToolbarModel::WriteView() {
        _writtenSizeRow = SizeRowOf(_shape);
        _writtenSafeAreaRow = static_cast<int32_t>(_safeArea);
        _view.sizeRow = _writtenSizeRow;
        _view.isCustom = _shape.custom;
        _view.sizeFree = IsFree(_shape);
        _view.customWidth = _shape.customWidth;
        _view.customHeight = _shape.customHeight;
        _view.rotated = _shape.rotated;
        _view.safeAreaRow = _writtenSafeAreaRow;
        _view.overlaySafeArea = _overlays.safeArea;
        _view.overlayViewBounds = _overlays.viewBounds;
        _view.overlayCanvasBounds = _overlays.canvasBounds;
        _view.overlayTouchTargets = _overlays.touchTargets;
        _view.overlayRegions = _overlays.regions;
        _view.overlayElementRects = _overlays.elementRects;
        _view.overlayAnchors = _overlays.anchors;
        _view.overlayDesignRect = _overlays.designRect;
        _view.overlayFindings = _overlays.findings;
        const PhysicsDebugDrawOptions& physics = PhysicsDebugDraw::GetInstance().GetOptions();
        for (size_t i = 0; i < kPhysicsSwitchCount; ++i) {
            _writtenPhysics[i] = physics.*kPhysicsSwitches[i].option;
            _view.*kPhysicsSwitches[i].shown = _writtenPhysics[i];
        }
        _view.inputModeForced = CoreManager::GetPlaySession().IsEditing();
        _writtenInputMode = EffectiveInputMode(_inputMode, _view.inputModeForced);
        _view.inputMode = _writtenInputMode;
        _view.tool = _gizmo.tool;
        _view.space = _gizmo.space;
        _view.snapPosition = _gizmo.snap.position;
        _view.snapAngle = _gizmo.snap.angle;
        _view.snapScale = _gizmo.snap.scale;
        _view.positionStep = _gizmo.snap.positionStep;
        _view.angleStep = _gizmo.snap.angleStep;
        _view.scaleStep = _gizmo.snap.scaleStep;
        _writtenViewRow = _forcedView ? kViewRowFirstVariant + *_forcedView : kViewRowAuto;
        _view.viewRow = _writtenViewRow;
        WriteQuality();
    }

    void ViewportToolbarModel::EmitChanges() {
        const PreviewSettings current = GetPreview();
        if (!(current == _storedPreview)) {
            _storedPreview = current;
            ViewportPreviewChangedEvent::Emit(current);
        }
        if (_inputMode != _storedInputMode) {
            _storedInputMode = _inputMode;
            ViewportInputModeChangedEvent::Emit(_inputMode);
        }
    }

}  // namespace BECore
