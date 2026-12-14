#include "ProfilerMemoryPanel.h"

#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/FrameStats/FrameStatsText.h>
#include <EASTL/algorithm.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kFrameArenaPlotHeightEm = 3.0f;
        constexpr size_t kOverlayCapacity = 64;

        /// Rows a table shows before it scrolls
        constexpr size_t kRegistryRowsShown = 8;
        constexpr size_t kTreeRowsShown = 14;

        constexpr int kArenaColumns = 6;
        constexpr int kPoolColumns = 7;
        constexpr int kTreeColumns = 6;
        constexpr int kGroupColumns = 4;
        constexpr int kLoadColumns = 4;
        constexpr float kNumberWidthEm = 5.0f;
        constexpr float kBytesWidthEm = 6.0f;
        constexpr float kUsedWidthEm = 8.0f;

        constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable;

        /// The height of a table of text rows that shows @p rows of them below its header
        float TableHeight(size_t rows) {
            const float rowHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.0f;
            return rowHeight * static_cast<float>(rows + 1);
        }

        void FixedColumn(const char* label, float widthEm) {
            ImGui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthFixed, widthEm * ImGui::GetFontSize());
        }

        void NameColumn(const char* label) {
            ImGui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthStretch);
        }

        void NumberCell(uint64_t value) {
            ImGui::TableNextColumn();
            ImGui::Text("%llu", static_cast<unsigned long long>(value));
        }

        void BytesCell(uint64_t bytes) {
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(FormatBytes(bytes).c_str());
        }

        void DrawHeap() {
            const AllocTotals totals = AllocTracker::GetTotals();
            ImGui::Text("Allocations %llu (%s), frees %llu", static_cast<unsigned long long>(totals.count), FormatBytes(totals.bytes).c_str(), static_cast<unsigned long long>(totals.frees));
            ImGui::Text("Live %s, peak %s, largest %s", FormatBytes(totals.liveBytes).c_str(), FormatBytes(totals.peakLiveBytes).c_str(), FormatBytes(totals.largest).c_str());
            ImGui::Text("Allocations in no-alloc scopes: %llu", static_cast<unsigned long long>(totals.noAllocViolations));
        }

        void MsCell(double ms) {
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", ms);
        }

        void DrawCache(const ProfilerAssets& assets) {
            ImGui::Text("Resources %llu, loads pending %llu", static_cast<unsigned long long>(assets.cacheCount), static_cast<unsigned long long>(assets.pending));
            if (assets.budgetBytes == 0) {
                ImGui::Text("Cache %s, no budget", FormatBytes(assets.cacheBytes).c_str());
                return;
            }
            ImGui::Text("Cache %s of %s", FormatBytes(assets.cacheBytes).c_str(), FormatBytes(assets.budgetBytes).c_str());
            const float fill = static_cast<float>(static_cast<double>(assets.cacheBytes) / static_cast<double>(assets.budgetBytes));
            ImGui::ProgressBar(fill, ImVec2(-FLT_MIN, ImGui::GetTextLineHeight()), "");
        }

        float FrameArenaBytesAt(void* history, int index) {
            return static_cast<float>((*static_cast<const Vector<FrameStats>*>(history))[static_cast<size_t>(index)].frameArenaUsedBytes);
        }

        void DrawFrameArena(const Vector<FrameStats>& history) {
            if (history.empty()) {
                return;
            }
            uint64_t largest = 0;
            for (const FrameStats& stats : history) {
                largest = eastl::max(largest, stats.frameArenaUsedBytes);
            }
            char overlay[kOverlayCapacity];
            const FormatResult written = FormatToN(overlay, kOverlayCapacity - 1, "newest {}, largest {}", FormatBytes(history.back().frameArenaUsedBytes), FormatBytes(largest));
            overlay[eastl::min(written.size, kOverlayCapacity - 1)] = '\0';
            ImGui::TextUnformatted("Frame arena of the main thread, per frame");
            // ImGui takes the history through a void*; the getter only reads it
            ImGui::PlotHistogram("##frameArena", &FrameArenaBytesAt, const_cast<Vector<FrameStats>*>(&history), static_cast<int>(history.size()), 0, overlay, 0.0f,
                                 static_cast<float>(eastl::max<uint64_t>(largest, 1)), ImVec2(-FLT_MIN, kFrameArenaPlotHeightEm * ImGui::GetFontSize()));
        }

    }  // namespace

    void ProfilerMemoryPanel::DrawMemory(bool allocTracked, const Vector<FrameStats>& history, const Vector<ArenaStatsEntry>& arenas, const Vector<PoolStatsEntry>& pools) {
        if (allocTracked) {
            DrawHeap();
        }
        DrawFrameArena(history);
        DrawArenas(arenas);
        DrawPools(pools);
    }

    void ProfilerMemoryPanel::DrawArenas(const Vector<ArenaStatsEntry>& arenas) {
        _drawnArenaRows = 0;
        if (!ImGui::TreeNodeEx("Arenas", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        if (ImGui::BeginTable("##arenas", kArenaColumns, kTableFlags, ImVec2(0.0f, TableHeight(eastl::min(arenas.size(), kRegistryRowsShown))))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            NameColumn("Arena");
            FixedColumn("Capacity", kBytesWidthEm);
            FixedColumn("Used", kUsedWidthEm);
            FixedColumn("Peak", kBytesWidthEm);
            FixedColumn("Overflows", kNumberWidthEm);
            FixedColumn("Chunks", kNumberWidthEm);
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(arenas.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const ArenaStatsEntry& arena = arenas[static_cast<size_t>(i)];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(arena.name);
                    BytesCell(arena.capacity);
                    ImGui::TableNextColumn();
                    const float fill = arena.capacity != 0 ? static_cast<float>(static_cast<double>(arena.used) / static_cast<double>(arena.capacity)) : 0.0f;
                    ImGui::ProgressBar(fill, ImVec2(-FLT_MIN, ImGui::GetTextLineHeight()), FormatBytes(arena.used).c_str());
                    BytesCell(arena.peak);
                    NumberCell(arena.overflows);
                    NumberCell(arena.chunks);
                    ++_drawnArenaRows;
                }
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }

    void ProfilerMemoryPanel::DrawPools(const Vector<PoolStatsEntry>& pools) {
        _drawnPoolRows = 0;
        if (!ImGui::TreeNodeEx("Pools", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        if (ImGui::BeginTable("##pools", kPoolColumns, kTableFlags, ImVec2(0.0f, TableHeight(eastl::min(pools.size(), kRegistryRowsShown))))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            NameColumn("Pool");
            FixedColumn("Block", kBytesWidthEm);
            FixedColumn("Live", kNumberWidthEm);
            FixedColumn("Peak", kNumberWidthEm);
            FixedColumn("Pages", kNumberWidthEm);
            FixedColumn("Page memory", kBytesWidthEm);
            FixedColumn("Allocs", kNumberWidthEm);
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(pools.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const PoolStatsEntry& pool = pools[static_cast<size_t>(i)];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(pool.name);
                    BytesCell(pool.blockSize);
                    NumberCell(pool.live);
                    NumberCell(pool.peak);
                    NumberCell(pool.pages);
                    BytesCell(pool.pageBytes);
                    NumberCell(pool.allocations);
                    ++_drawnPoolRows;
                }
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }

    void ProfilerMemoryPanel::DrawAssets(const ProfilerAssets& assets) {
        DrawCache(assets);
        DrawGroups(assets.groups);
        DrawLoads(assets.loads);
    }

    void ProfilerMemoryPanel::DrawGroups(const Vector<ProfilerAssetGroup>& groups) {
        _drawnGroupRows = 0;
        if (!ImGui::TreeNodeEx("Groups", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        if (ImGui::BeginTable("##groups", kGroupColumns, kTableFlags, ImVec2(0.0f, TableHeight(eastl::min(groups.size(), kRegistryRowsShown))))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            NameColumn("Group");
            FixedColumn("Loaded", kUsedWidthEm);
            FixedColumn("Failed", kNumberWidthEm);
            FixedColumn("Memory", kBytesWidthEm);
            ImGui::TableHeadersRow();
            for (const ProfilerAssetGroup& group : groups) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(group.name.CStr());
                ImGui::TableNextColumn();
                char counts[kOverlayCapacity];
                const FormatResult written = FormatToN(counts, kOverlayCapacity - 1, "{} of {}", group.loaded, group.items);
                counts[eastl::min(written.size, kOverlayCapacity - 1)] = '\0';
                ImGui::ProgressBar(group.progress, ImVec2(-FLT_MIN, ImGui::GetTextLineHeight()), counts);
                NumberCell(group.failed);
                BytesCell(group.bytes);
                ++_drawnGroupRows;
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }

    void ProfilerMemoryPanel::DrawLoads(const Vector<LoadRecord>& loads) {
        _drawnLoadRows = 0;
        if (!ImGui::TreeNodeEx("Recent loads", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        if (ImGui::BeginTable("##loads", kLoadColumns, kTableFlags, ImVec2(0.0f, TableHeight(eastl::min(loads.size(), kRegistryRowsShown))))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            NameColumn("Path");
            FixedColumn("Decode ms", kNumberWidthEm);
            FixedColumn("Main ms", kNumberWidthEm);
            FixedColumn("Memory", kBytesWidthEm);
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(loads.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const LoadRecord& load = loads[loads.size() - 1 - static_cast<size_t>(i)];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    if (load.failed) {
                        ImGui::TextColored(GetImGuiPalette().error, "%s (failed)", load.path.CStr());
                    } else {
                        ImGui::TextUnformatted(load.path.CStr());
                    }
                    MsCell(load.decodeMs);
                    MsCell(load.mainMs);
                    BytesCell(load.bytes);
                    ++_drawnLoadRows;
                }
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }

    void ProfilerMemoryPanel::DrawZoneTree(const Vector<AllocTreeRow>& rows, uint64_t dropped) {
        if (dropped != 0) {
            ImGui::TextColored(GetImGuiPalette().warning, "%llu zones got no node of their own and count in the zone above", static_cast<unsigned long long>(dropped));
        }
        if (!ImGui::BeginTable("##allocTree", kTreeColumns, kTableFlags, ImVec2(0.0f, TableHeight(kTreeRowsShown)))) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        NameColumn("Zone");
        FixedColumn("Calls", kNumberWidthEm);
        FixedColumn("Allocs", kNumberWidthEm);
        FixedColumn("Self allocs", kNumberWidthEm);
        FixedColumn("Bytes", kBytesWidthEm);
        FixedColumn("Self bytes", kBytesWidthEm);
        ImGui::TableHeadersRow();

        // The open nodes are on ImGui's ID stack, so a node's ID is its call path and stays open when the sort moves it
        uint32_t open = 0;
        for (size_t i = 0; i < rows.size(); ++i) {
            const AllocTreeRow& row = rows[i];
            if (row.depth > open) {
                continue;  // under a closed node
            }
            for (; open > row.depth; --open) {
                ImGui::TreePop();
            }
            const bool leaf = i + 1 == rows.size() || rows[i + 1].depth <= row.depth;
            const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | (leaf ? ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen : ImGuiTreeNodeFlags_None);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::TreeNodeEx(static_cast<const void*>(row.site), flags, "%s", row.ZoneLabel()) && !leaf) {
                ++open;
            }
            if (row.site != nullptr) {
                ImGui::SetItemTooltip("%s:%u", row.site->file, row.site->line);
            }
            NumberCell(row.calls);
            NumberCell(row.count);
            NumberCell(row.selfCount);
            BytesCell(row.bytes);
            BytesCell(row.selfBytes);
        }
        for (; open > 0; --open) {
            ImGui::TreePop();
        }
        ImGui::EndTable();
    }

}  // namespace BECore
