# ramcast TODO

## Short-term
- [ ] Create fixture files (`tests/fixtures/*.mdl`) so `test_assets` exercises real I/O on PC
- [ ] Review `Mem_Set32` remainder path — SQ portion invalidates cache, but the byte-level fallback (non-SQ) writes directly to cache; verify coherency when a single buffer spans both paths
- [ ] Add CI (GitHub Actions) — build `make pc` + `make test_pc` on push

## Future / Investigate
- [ ] **DMA bulk copy/zero** — SH-4 DMAC for memory-to-memory; marginal gain over SQ (~800 MB/s already), only useful if CPU needs to overlap work. Not worth it for an allocator.
- [ ] **Loading optimizations** (GTA 3 DC, Quake 2, etc.) — bottleneck is always GD-ROM read speed (~1.5 MB/s), not RAM copy. DMA doesn't help. Real leverage: compression (PVRTC/DXT1), better disc layout, predictive prefetch via KOS threads.
- [ ] **Write-back / purge for DMA reads** — `ram_cache_wback` / `ram_cache_wback_inval` already implemented in `sh4.h`; memory in place if someone adds DMA later.
- [ ] **SH-4 SQ errata completeness** — currently 3 NOPs after `pref` in `src/sh4/core.S`; verify against latest SH-4 errata document for any additional corner cases.
