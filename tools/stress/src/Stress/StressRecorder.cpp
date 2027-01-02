#include "StressRecorder.h"

#include <BECore/Application/RenderBackendChoice.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore::Stress {

    namespace {

        constexpr double kRankNudge = 1e-9;
        constexpr double kMedian = 0.5;
        constexpr double kTail = 0.99;
        constexpr int kDecimals = 4;
        /// Room for the fixed line with large numbers in every key, so that writing it does not grow the string
        constexpr size_t kLineReserve = 2048;
        // The renderers by class name: the app includes none of the backends' headers
        constexpr StringView kSdlRendererType = "SDLRendererBackend";
        constexpr StringView kVulkanRendererType = "VulkanRendererBackend";
        constexpr StringView kSdlGpuApiRendererType = "SdlGpuRendererBackend";
        constexpr StringView kWebGlRendererType = "WebGlRendererBackend";
        constexpr StringView kWebGpuRendererType = "WebGpuRendererBackend";
        // No --backend spells them: a browser's page takes the renderer of its config
        constexpr StringView kWebGlBackendName = "webgl2";
        constexpr StringView kWebGpuBackendName = "webgpu";

        /// The sorted values of one field of the samples
        template <typename Field>
        Vector<double> SortedOf(const Vector<StressSample>& samples, Field field) {
            Vector<double> values;
            values.reserve(samples.size());
            for (const StressSample& sample : samples) {
                values.push_back(eastl::invoke(field, sample));
            }
            eastl::sort(values.begin(), values.end());
            return values;
        }

        template <typename Field>
        double MedianOf(const Vector<StressSample>& samples, Field field) {
            return NearestRank(SortedOf(samples, field), kMedian);
        }

        /// The tail of @p sorted that holds a value: the frames without one are the zeros in front
        Span<const double> WithValue(const Vector<double>& sorted) {
            const auto first = eastl::upper_bound(sorted.begin(), sorted.end(), 0.0);
            return Span<const double>(sorted.data(), sorted.size()).subspan(static_cast<size_t>(first - sorted.begin()));
        }

    }  // namespace

    StressSample SampleOf(const FrameStats& stats) {
        StressSample sample;
        sample.cpuMs = stats.cpuMs;
        sample.updateMs = stats.GetStageMs(FrameStage::Update);
        sample.submitMs = stats.GetStageMs(FrameStage::Submit);
        sample.drawMs = std::max(0.0, stats.GetStageMs(FrameStage::SceneDraw) - sample.submitMs);
        sample.presentMs = stats.GetStageMs(FrameStage::Present);
        sample.waitMs = stats.GetStageMs(FrameStage::Wait);
        sample.gpuMs = stats.gpuMs;
        sample.workMs = std::max(0.0, stats.cpuMs - sample.presentMs - sample.waitMs);
        sample.frameMs = stats.frameMs;
        sample.drawCalls = stats.draws.drawCalls;
        sample.primitives = stats.draws.primitives;
        sample.triangles = stats.draws.triangles;
        sample.culledInstances = stats.draws.culledInstances;
        sample.culledShadowInstances = stats.draws.culledShadowInstances;
        sample.localLights = stats.draws.localLights;
        sample.droppedLights = stats.draws.droppedLights;
        sample.lightLimitedInstances = stats.draws.lightLimitedInstances;
        sample.textureSwitches = stats.draws.textureSwitches;
        sample.batchBreaks = stats.draws.batchBreaks;
        sample.geometryUploadBytes = stats.draws.geometryUploadBytes;
        sample.textureUploadBytes = stats.draws.textureUploadBytes;
        sample.allocCount = stats.allocCount;
        sample.allocBytes = stats.allocBytes;
        sample.driverAllocCount = stats.driverAllocCount;
        return sample;
    }

    double NearestRank(Span<const double> sorted, double fraction) {
        if (sorted.empty()) {
            return 0.0;
        }
        const double rank = std::ceil(fraction * static_cast<double>(sorted.size()) - kRankNudge);
        const size_t index = rank < 1.0 ? 0 : std::min(sorted.size(), static_cast<size_t>(rank)) - 1;
        return sorted[index];
    }

    void SampleSum::Add(const StressSample& sample) {
        _sum.stages.updateMs += sample.updateMs;
        _sum.stages.drawMs += sample.drawMs;
        _sum.stages.submitMs += sample.submitMs;
        _sum.stages.presentMs += sample.presentMs;
        _sum.stages.waitMs += sample.waitMs;
        _sum.physics.contacts += sample.physics.contacts;
        _sum.physics.awakeBodies += sample.physics.awakeBodies;
        ++_frames;
        if (sample.gpuMs > 0.0) {
            _sum.stages.gpuMs += sample.gpuMs;
            ++_gpuFrames;
        }
        if (sample.physics.stepMs > 0.0) {
            _sum.physics.stepMs += sample.physics.stepMs;
            ++_stepFrames;
        }
    }

    SampleMeans SampleSum::Mean() const {
        SampleMeans mean;
        if (_frames > 0) {
            const double n = static_cast<double>(_frames);
            mean.stages.updateMs = _sum.stages.updateMs / n;
            mean.stages.drawMs = _sum.stages.drawMs / n;
            mean.stages.submitMs = _sum.stages.submitMs / n;
            mean.stages.presentMs = _sum.stages.presentMs / n;
            mean.stages.waitMs = _sum.stages.waitMs / n;
            mean.physics.contacts = _sum.physics.contacts / n;
            mean.physics.awakeBodies = _sum.physics.awakeBodies / n;
        }
        if (_gpuFrames > 0) {
            mean.stages.gpuMs = _sum.stages.gpuMs / static_cast<double>(_gpuFrames);
        }
        if (_stepFrames > 0) {
            mean.physics.stepMs = _sum.physics.stepMs / static_cast<double>(_stepFrames);
        }
        return mean;
    }

    void StressRecorder::Reserve(uint32_t frames) {
        _samples.clear();
        _samples.reserve(frames);
        _limit = frames;
    }

    bool StressRecorder::Add(const StressSample& sample) {
        if (_samples.size() >= _limit) {
            return false;
        }
        _samples.push_back(sample);
        return true;
    }

    StressSummary StressRecorder::Summarize() const {
        StressSummary summary;
        summary.frames = static_cast<uint32_t>(_samples.size());
        if (_samples.empty()) {
            return summary;
        }
        const auto frameMs = SortedOf(_samples, &StressSample::frameMs);
        const auto cpuMs = SortedOf(_samples, &StressSample::cpuMs);
        const auto workMs = SortedOf(_samples, &StressSample::workMs);
        summary.frameMsP50 = NearestRank(frameMs, kMedian);
        summary.frameMsP99 = NearestRank(frameMs, kTail);
        summary.cpuMsP50 = NearestRank(cpuMs, kMedian);
        summary.cpuMsP99 = NearestRank(cpuMs, kTail);
        summary.workMsP50 = NearestRank(workMs, kMedian);
        summary.workMsP99 = NearestRank(workMs, kTail);
        summary.workMsMax = workMs.back();

        summary.stagesP50.updateMs = MedianOf(_samples, &StressSample::updateMs);
        summary.stagesP50.drawMs = MedianOf(_samples, &StressSample::drawMs);
        summary.stagesP50.submitMs = MedianOf(_samples, &StressSample::submitMs);
        summary.stagesP50.presentMs = MedianOf(_samples, &StressSample::presentMs);
        summary.stagesP50.waitMs = MedianOf(_samples, &StressSample::waitMs);
        const auto gpuMs = SortedOf(_samples, &StressSample::gpuMs);
        summary.stagesP50.gpuMs = NearestRank(WithValue(gpuMs), kMedian);
        summary.gpuMsP99 = NearestRank(WithValue(gpuMs), kTail);
        const auto stepMs = SortedOf(_samples, [](const StressSample& sample) { return sample.physics.stepMs; });
        summary.stepMsP50 = NearestRank(WithValue(stepMs), kMedian);

        double drawCalls = 0.0;
        double primitives = 0.0;
        double triangles = 0.0;
        double culledInstances = 0.0;
        double culledShadowInstances = 0.0;
        double localLights = 0.0;
        double droppedLights = 0.0;
        double lightLimitedInstances = 0.0;
        double textureSwitches = 0.0;
        double allocCount = 0.0;
        double allocBytes = 0.0;
        double driverAllocCount = 0.0;
        SampleSum sum;
        for (const StressSample& sample : _samples) {
            sum.Add(sample);
            summary.cpuMs += sample.cpuMs;
            summary.workMs += sample.workMs;
            drawCalls += sample.drawCalls;
            primitives += static_cast<double>(sample.primitives);
            triangles += static_cast<double>(sample.triangles);
            culledInstances += sample.culledInstances;
            culledShadowInstances += sample.culledShadowInstances;
            localLights += sample.localLights;
            droppedLights += sample.droppedLights;
            lightLimitedInstances += sample.lightLimitedInstances;
            textureSwitches += sample.textureSwitches;
            for (size_t i = 0; i < kBatchBreakCount; ++i) {
                summary.batchBreaks[i] += sample.batchBreaks[i];
            }
            summary.geometryUploadBytes += static_cast<double>(sample.geometryUploadBytes);
            summary.textureUploadBytes += static_cast<double>(sample.textureUploadBytes);
            allocCount += static_cast<double>(sample.allocCount);
            allocBytes += static_cast<double>(sample.allocBytes);
            driverAllocCount += static_cast<double>(sample.driverAllocCount);
        }
        const double n = static_cast<double>(_samples.size());
        summary.cpuMs /= n;
        summary.workMs /= n;
        summary.drawCalls = drawCalls / n;
        summary.primitives = primitives / n;
        summary.triangles = triangles / n;
        summary.culledInstances = culledInstances / n;
        summary.culledShadowInstances = culledShadowInstances / n;
        summary.localLights = localLights / n;
        summary.droppedLights = droppedLights / n;
        summary.lightLimitedInstances = lightLimitedInstances / n;
        summary.textureSwitches = textureSwitches / n;
        for (double& breaks : summary.batchBreaks) {
            breaks /= n;
        }
        summary.geometryUploadBytes /= n;
        summary.textureUploadBytes /= n;
        summary.allocsPerFrame = allocCount / n;
        summary.allocBytesPerFrame = allocBytes / n;
        summary.driverAllocsPerFrame = driverAllocCount / n;
        const SampleMeans means = sum.Mean();
        summary.stages = means.stages;
        summary.physics = means.physics;
        return summary;
    }

    String FormatNumber(double value) {
        return std::isfinite(value) ? Format("{:.{}f}", value, kDecimals) : String("0");
    }

    JsonLineWriter::JsonLineWriter(size_t capacity) {
        _line.reserve(capacity);
        _line += '{';
    }

    void JsonLineWriter::AddKey(StringView key) {
        if (_line.size() > 1) {
            _line += ',';
        }
        _line += '"';
        _line.append(key.data(), key.size());
        _line += "\":";
    }

    void JsonLineWriter::AddNumber(StringView key, double value) {
        AddKey(key);
        _line += FormatNumber(value);
    }

    void JsonLineWriter::AddInteger(StringView key, uint32_t value) {
        AddKey(key);
        _line += Format("{}", value);
    }

    void JsonLineWriter::AddBool(StringView key, bool value) {
        AddKey(key);
        _line += value ? "true" : "false";
    }

    void JsonLineWriter::AddText(StringView key, StringView value) {
        AddKey(key);
        _line += '"';
        _line.append(value.data(), value.size());
        _line += '"';
    }

    String JsonLineWriter::Finish() {
        _line += '}';
        return std::move(_line);
    }

    StringView BackendNameOf(StringView rendererType, GeometryDetail detail) {
        if (rendererType == kSdlRendererType) {
            return detail == GeometryDetail::Reduced ? RenderBackendSpelling::kSoftware : RenderBackendSpelling::kSdlGpu;
        }
        if (rendererType == kVulkanRendererType) {
            return RenderBackendSpelling::kVulkan;
        }
        if (rendererType == kSdlGpuApiRendererType) {
            return RenderBackendSpelling::kSdlGpuApi;
        }
        if (rendererType == kWebGlRendererType) {
            return kWebGlBackendName;
        }
        if (rendererType == kWebGpuRendererType) {
            return kWebGpuBackendName;
        }
        return rendererType;
    }

    String FormatJsonLine(const StressSummary& summary, const StressRunContext& context) {
        JsonLineWriter line(kLineReserve);
        // Sorted by key (byte order, so `allocBytesPerFrame` < `allocTracking` < `allocsPerFrame`): a reader can diff two lines
        line.AddNumber("allocBytesPerFrame", summary.allocBytesPerFrame);
        line.AddBool("allocTracking", context.allocTracking);
        line.AddNumber("allocsPerFrame", summary.allocsPerFrame);
        line.AddText("ao", context.target.ambientOcclusion);
        line.AddInteger("atlases", context.atlases);
        line.AddNumber("awakeBodies", summary.physics.awakeBodies);
        line.AddText("backend", context.target.backend);
        line.AddNumber("batchBreakBlend", summary.batchBreaks[+BatchBreak::Blend]);
        line.AddNumber("batchBreakBoundary", summary.batchBreaks[+BatchBreak::Boundary]);
        line.AddNumber("batchBreakClip", summary.batchBreaks[+BatchBreak::Clip]);
        line.AddNumber("batchBreakFull", summary.batchBreaks[+BatchBreak::Full]);
        line.AddNumber("batchBreakMaterial", summary.batchBreaks[+BatchBreak::Material]);
        line.AddNumber("batchBreakTexture", summary.batchBreaks[+BatchBreak::Texture]);
        line.AddNumber("batchBreakUnbatched", summary.batchBreaks[+BatchBreak::Unbatched]);
        line.AddInteger("batching", context.batching ? 1 : 0);
        line.AddInteger("churn", context.load.churn);
        line.AddNumber("contacts", summary.physics.contacts);
        line.AddInteger("count", context.count);
        line.AddNumber("cpuMs", summary.cpuMs);
        line.AddNumber("cpuMsP50", summary.cpuMsP50);
        line.AddNumber("cpuMsP99", summary.cpuMsP99);
        line.AddNumber("culledInstances", summary.culledInstances);
        line.AddNumber("culledShadowInstances", summary.culledShadowInstances);
        line.AddBool("culling", context.target.culling);
        line.AddInteger("decals", context.load.decals);
        line.AddNumber("drawCalls", summary.drawCalls);
        line.AddNumber("drawMs", summary.stages.drawMs);
        line.AddNumber("drawMsP50", summary.stagesP50.drawMs);
        line.AddNumber("driverAllocsPerFrame", summary.driverAllocsPerFrame);
        line.AddNumber("droppedLights", summary.droppedLights);
        line.AddNumber("frameMsP50", summary.frameMsP50);
        line.AddNumber("frameMsP99", summary.frameMsP99);
        line.AddInteger("frames", summary.frames);
        line.AddNumber("geometryUploadBytes", summary.geometryUploadBytes);
        line.AddNumber("gpuMs", summary.stages.gpuMs);
        line.AddNumber("gpuMsP50", summary.stagesP50.gpuMs);
        line.AddNumber("gpuMsP99", summary.gpuMsP99);
        line.AddBool("interleave", context.interleave);
        line.AddNumber("lightLimitedInstances", summary.lightLimitedInstances);
        line.AddNumber("localLights", summary.localLights);
        line.AddBool("lod", context.target.lod);
        line.AddBool("manualClock", context.manualClock);
        line.AddBool("mix", context.load.mix);
        line.AddInteger("outputHeight", context.target.outputHeight);
        line.AddInteger("outputWidth", context.target.outputWidth);
        line.AddText("physicsFloor", ToFlagValue(context.load.physicsFloor));
        line.AddText("physicsMode", ToFlagValue(context.load.physicsMode));
        line.AddText("physicsShape", ToFlagValue(context.load.physicsShape));
        line.AddInteger("physicsThreads", context.physicsThreads);
        line.AddText("platform", context.target.platform);
        line.AddText("post", context.target.post);
        line.AddNumber("presentMs", summary.stages.presentMs);
        line.AddNumber("presentMsP50", summary.stagesP50.presentMs);
        line.AddNumber("primitives", summary.primitives);
        line.AddText("scene", ToFlagValue(context.scene));
        line.AddBool("shadow", context.target.shadow);
        line.AddInteger("spriteSize", context.load.spriteSize);
        line.AddNumber("stepMs", summary.physics.stepMs);
        line.AddNumber("stepMsP50", summary.stepMsP50);
        line.AddNumber("submitMs", summary.stages.submitMs);
        line.AddNumber("submitMsP50", summary.stagesP50.submitMs);
        line.AddText("terrainLayers", ToFlagValue(context.load.terrainLayers));
        line.AddNumber("textureSwitches", summary.textureSwitches);
        line.AddNumber("textureUploadBytes", summary.textureUploadBytes);
        line.AddNumber("triangles", summary.triangles);
        line.AddNumber("updateMs", summary.stages.updateMs);
        line.AddNumber("updateMsP50", summary.stagesP50.updateMs);
        line.AddNumber("waitMs", summary.stages.waitMs);
        line.AddNumber("waitMsP50", summary.stagesP50.waitMs);
        line.AddInteger("warmup", context.warmup);
        line.AddNumber("workMs", summary.workMs);
        line.AddNumber("workMsMax", summary.workMsMax);
        line.AddNumber("workMsP50", summary.workMsP50);
        line.AddNumber("workMsP99", summary.workMsP99);
        line.AddInteger("world", context.load.world);
        return line.Finish();
    }

}  // namespace BECore::Stress
