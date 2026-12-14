#include "UISettings.h"

#include <cmath>

namespace BECore {

    namespace {

        /// The attribute @p name of @p node; nothing when it is missing, is no number or is not finite
        Optional<float> ReadFinite(const XmlNode& node, StringView name) {
            const Optional<float> value = node.ParseAttribute<float>(name);
            return value && std::isfinite(*value) ? value : std::nullopt;
        }

    }  // namespace

    float UISettings::ClampUserScale(float scale) {
        // std::clamp hands a NaN through
        return std::isnan(scale) ? UISettings{}.userScale : std::clamp(scale, kMinUserScale, kMaxUserScale);
    }

    float UISettings::ClampStateTransition(float seconds) {
        return seconds >= 0.0f ? std::min(seconds, kMaxStateTransition) : 0.0f;
    }

    UISettings UISettings::FromConfig(const XmlNode& node) {
        UISettings settings;
        if (!node) {
            return settings;
        }
        if (auto userScale = ReadFinite(node, "userScale")) {
            settings.userScale = ClampUserScale(*userScale);
        }
        if (auto minTouchSize = ReadFinite(node, "minTouchSize")) {
            settings.minTouchSize = std::max(*minTouchSize, 0.0f);
        }
        if (auto hotReloadInterval = ReadFinite(node, "hotReloadInterval")) {
            settings.hotReloadInterval = std::max(*hotReloadInterval, 0.0f);
        }
        if (auto stateTransition = ReadFinite(node, "stateTransition")) {
            settings.stateTransition = ClampStateTransition(*stateTransition);
        }
        return settings;
    }

}  // namespace BECore
