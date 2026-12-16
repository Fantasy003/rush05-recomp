#pragma once

#include <cstdint>
#include <cstdio>

enum class SonicFallbackReason : uint8_t {
    UnmappedSymbol = 0,
    OverlayWriteDirty,
    DormantShardPending,
    UnalignedOrIndirectBranch,
    ForcedAudit
};

enum class SonicTraceIssue : uint8_t {
    HookSkippedInRecompiled = 0,
    TerrainRightEdgeOob,
    TerrainVramWrapFallback,
    SpinLoopDetected,
    WideFrameIncomplete
};

// Initialize log file (defaults to "sonic_rush_diag.log" or NDS_SONIC_DIAG_LOG).
void sonic_diag_init(const char* explicit_path = nullptr);
void sonic_diag_shutdown();

// Record a Tier-3 fallback entry and its execution duration/instruction count.
void sonic_diag_record_fallback(uint32_t cpu_index, uint32_t entry_pc, uint32_t lr,
                                bool thumb, SonicFallbackReason reason,
                                uint64_t instructions, uint64_t elapsed_ns);

// Record tracing / widescreen / terrain anomalies with frame deduplication.
void sonic_diag_record_issue(SonicTraceIssue issue, uint64_t frame,
                             uint32_t pc_or_bg, uint32_t detail_a, uint32_t detail_b);

// Dump recent instruction ring buffer when a deadlock, spin-loop, or crash occurs.
void sonic_diag_dump_trace_window(const char* tag, uint32_t cpu_index, uint32_t pc);
