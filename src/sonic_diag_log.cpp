#include "sonic_diag_log.h"
#include "runtime_arm.h"


#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace {

struct FallbackSiteStats {
    uint32_t cpu = 0;
    uint32_t pc = 0;
    uint32_t last_lr = 0;
    bool thumb = false;
    SonicFallbackReason reason = SonicFallbackReason::UnmappedSymbol;
    uint64_t entries = 0;
    uint64_t instructions = 0;
    uint64_t total_ns = 0;
};

struct DiagState {
    std::mutex lock;
    FILE* file = nullptr;
    std::unordered_map<uint64_t, FallbackSiteStats> fallbacks;
    std::array<uint64_t, 5> issue_counts{};
    std::array<uint64_t, 5> last_logged_frame{};
    bool active = false;
};

DiagState g_diag;

const char* reason_label(SonicFallbackReason r) {
    switch (r) {
    case SonicFallbackReason::UnmappedSymbol:            return "UNMAPPED_SYMBOL";
    case SonicFallbackReason::OverlayWriteDirty:         return "OVERLAY_WRITE_DIRTY";
    case SonicFallbackReason::DormantShardPending:       return "DORMANT_SHARD_PENDING";
    case SonicFallbackReason::UnalignedOrIndirectBranch: return "INDIRECT_BRANCH_MISS";
    case SonicFallbackReason::ForcedAudit:               return "FORCED_AUDIT";
    }
    return "UNKNOWN";
}

const char* issue_label(SonicTraceIssue issue) {
    switch (issue) {
    case SonicTraceIssue::HookSkippedInRecompiled: return "HOOK_SKIPPED_RECOMPILED";
    case SonicTraceIssue::TerrainRightEdgeOob:     return "TERRAIN_RIGHT_EDGE_OOB";
    case SonicTraceIssue::TerrainVramWrapFallback: return "TERRAIN_VRAM_WRAP_GLITCH";
    case SonicTraceIssue::SpinLoopDetected:        return "CPU_SPIN_LOOP_STALL";
    case SonicTraceIssue::WideFrameIncomplete:     return "WIDE_FRAME_INCOMPLETE";
    }
    return "TRACE_ISSUE";
}

} // namespace

void sonic_diag_init(const char* explicit_path) {
    std::lock_guard<std::mutex> guard(g_diag.lock);
    if (g_diag.active) return;

    const char* env_path = std::getenv("NDS_SONIC_DIAG_LOG");
    const char* path = (explicit_path && *explicit_path) ? explicit_path
                     : (env_path && *env_path)           ? env_path
                                                         : "sonic_rush_diag.log";
    g_diag.file = std::fopen(path, "w");
    if (!g_diag.file) return;

    std::setvbuf(g_diag.file, nullptr, _IOLBF, 4096);
    g_diag.fallbacks.clear();
    g_diag.issue_counts.fill(0);
    g_diag.last_logged_frame.fill(0);
    g_diag.active = true;
    std::fprintf(g_diag.file,
                 "=== Sonic Rush Recomp Diagnostic & Fallback Trace Log ===\n"
                 "Columns: [TAG] cpu | pc | lr | mode | reason | details\n\n");
}

void sonic_diag_record_fallback(uint32_t cpu_index, uint32_t entry_pc, uint32_t lr,
                                bool thumb, SonicFallbackReason reason,
                                uint64_t instructions, uint64_t elapsed_ns) {
    std::lock_guard<std::mutex> guard(g_diag.lock);
    if (!g_diag.active || !g_diag.file) return;

    const uint64_t key = (uint64_t{cpu_index} << 32) | entry_pc;
    auto& stats = g_diag.fallbacks[key];
    const bool first_seen = (stats.entries == 0);
    stats.cpu = cpu_index;
    stats.pc = entry_pc;
    stats.last_lr = lr;
    stats.thumb = thumb;
    stats.reason = reason;
    stats.entries += 1;
    stats.instructions += instructions;
    stats.total_ns += elapsed_ns;

    // Highlight first occurrence and heavy (>2 ms) Tier-3 stalls immediately.
    if (first_seen || elapsed_ns > 2'000'000ull) {
        std::fprintf(g_diag.file,
                     "[FALLBACK][%s] cpu=ARM%u pc=0x%08X lr=0x%08X mode=%s "
                     "reason=%s insns=%llu time=%.3fms (hits=%llu)\n",
                     first_seen ? "NEW" : "HOT",
                     cpu_index == 0 ? 9u : 7u, entry_pc, lr,
                     thumb ? "Thumb" : "ARM", reason_label(reason),
                     static_cast<unsigned long long>(instructions),
                     static_cast<double>(elapsed_ns) / 1e6,
                     static_cast<unsigned long long>(stats.entries));
    }
}

void sonic_diag_record_issue(SonicTraceIssue issue, uint64_t frame,
                             uint32_t pc_or_bg, uint32_t detail_a, uint32_t detail_b) {
    std::lock_guard<std::mutex> guard(g_diag.lock);
    if (!g_diag.active || !g_diag.file) return;

    const size_t idx = static_cast<size_t>(issue);
    g_diag.issue_counts[idx]++;
    // Throttle duplicate per-scanline spam to at most once every 30 frames per issue type.
    if (frame >= g_diag.last_logged_frame[idx] &&
        (frame - g_diag.last_logged_frame[idx]) < 30u &&
        g_diag.issue_counts[idx] > 1u) {
        return;
    }
    g_diag.last_logged_frame[idx] = frame;

    std::fprintf(g_diag.file,
                 "[TRACE-WARN][%s] frame=%llu target=0x%08X a=0x%X (%u) b=0x%X (%u) total=%llu\n",
                 issue_label(issue),
                 static_cast<unsigned long long>(frame),
                 pc_or_bg, detail_a, detail_a, detail_b, detail_b,
                 static_cast<unsigned long long>(g_diag.issue_counts[idx]));
}

void sonic_diag_dump_trace_window(const char* tag, uint32_t cpu_index, uint32_t pc) {
    std::lock_guard<std::mutex> guard(g_diag.lock);
    if (!g_diag.active || !g_diag.file) return;

    std::fprintf(g_diag.file,
                 "\n>>> [TRACE-DUMP:%s] cpu=ARM%u pc=0x%08X cpsr=0x%08X lr=0x%08X sp=0x%08X <<<\n",
                 tag, cpu_index == 0 ? 9u : 7u, pc,
                 g_cpu.cpsr, g_cpu.R[14], g_cpu.R[13]);
    for (int r = 0; r < 16; r += 4) {
        std::fprintf(g_diag.file, "    R%-2d=0x%08X  R%-2d=0x%08X  R%-2d=0x%08X  R%-2d=0x%08X\n",
                     r, g_cpu.R[r], r + 1, g_cpu.R[r + 1],
                     r + 2, g_cpu.R[r + 2], r + 3, g_cpu.R[r + 3]);
    }
    std::fprintf(g_diag.file, ">>> [END-TRACE-DUMP] <<<\n\n");
}

void sonic_diag_shutdown() {
    std::lock_guard<std::mutex> guard(g_diag.lock);
    if (!g_diag.active || !g_diag.file) return;

    std::vector<FallbackSiteStats> ranked;
    ranked.reserve(g_diag.fallbacks.size());
    for (const auto& kv : g_diag.fallbacks) ranked.push_back(kv.second);
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        return a.total_ns > b.total_ns;
    });

    std::fprintf(g_diag.file, "\n=== Ranked ARM9/ARM7 Tier-3 Fallback Hotspots ===\n");
    const size_t limit = std::min<size_t>(ranked.size(), 40);
    for (size_t i = 0; i < limit; ++i) {
        const auto& s = ranked[i];
        std::fprintf(g_diag.file,
                     "#%02zu ARM%u 0x%08X (%-5s) | %-23s | hits=%8llu | insns=%10llu | time=%8.2f ms | lr=0x%08X\n",
                     i + 1, s.cpu == 0 ? 9u : 7u, s.pc, s.thumb ? "Thumb" : "ARM",
                     reason_label(s.reason),
                     static_cast<unsigned long long>(s.entries),
                     static_cast<unsigned long long>(s.instructions),
                     static_cast<double>(s.total_ns) / 1e6,
                     s.last_lr);
    }

    std::fprintf(g_diag.file, "\n=== Tracing & Widescreen Anomaly Totals ===\n");
    for (size_t i = 0; i < g_diag.issue_counts.size(); ++i) {
        std::fprintf(g_diag.file, "  %-26s : %llu\n",
                     issue_label(static_cast<SonicTraceIssue>(i)),
                     static_cast<unsigned long long>(g_diag.issue_counts[i]));
    }

    std::fclose(g_diag.file);
    g_diag.file = nullptr;
    g_diag.active = false;
}
