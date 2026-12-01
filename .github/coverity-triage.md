# Coverity triage notes

Triage of the Coverity Scan export of 2026-11-30 (681 outstanding defects).
Use this file to mark defects in the Coverity UI and to avoid re-reviewing
them. Update it when a scan adds new first-party findings.

Status values:

- **False positive**: read and confirmed not to be a bug.
- **Pattern (likely FP)**: matches a pattern confirmed as a false positive by
  spot checks below; not every CID was read individually.
- **Third-party**: outside this repository's code; exclude from analysis.
- **Fixed**: fixed in this repository.

## Fixed

| CID | Location | Fix |
| --- | --- | --- |
| 1690198 | `src/alert.cpp` `file_prio_alert` | `op` initialized to `operation_t::unknown` |
| 1690021 | `src/alert.cpp` `oversized_file_alert` | `reserved` initialized to 0 |
| (none) | `include/libtorrent/aux_/disk_cache.hpp` `hash2` | Found while reviewing CID 1689878. `INVARIANT_CHECK` re-runs `check_invariant()` when its scope ends, and three exits called `l.unlock()` before `return f()`, so with invariant checks enabled the whole cache was validated without `m_mutex` while disk threads modified it. Restructured so the checked scope ends with the lock held and `f()` runs after it. Same control flow; debug builds only. |
| 1690340 | `src/mmap_disk_io.cpp` `add_job` | Hardening: reuse the pool chosen under `m_job_mutex` instead of re-reading the queued job after unlocking (matches `pread_disk_io::queue_job`). Not a live use-after-free: jobs are only freed on the network thread, where `add_job` runs. |

## Third-party (exclude, do not patch)

422 of 681 defects are not in libtorrent code:

- `deps/libdatachannel/...`: 287 (vendored WebRTC)
- `/usr/include/...`: 135 (libstdc++ and Boost headers)

Recommendation: add `--tu-pattern` / component exclusions for `deps/` and
system headers in the Coverity project settings instead of triaging these.

## False positives (read and confirmed)

| CID | Location | Reason |
| --- | --- | --- |
| 1690430 | `src/escape_string.cpp` `base64decode_i2p` | `find_last_not_of() + 1` wrapping `npos` to 0 is intentional and commented: an all-padding string yields an empty payload. |
| 1690299 | `src/torrent.cpp` `on_proxy_name_lookup` | `port` from `parse_url_components()` is replaced by a scheme default when it is -1, and the error path returns before it is used. |
| 1689859, 1690028 | `src/file_pool_impl.cpp` `open_file` | `wait_open_entry` members are class types (`FileHandle`, `storage_error`) that default-construct; the wait loop only reads them after a notifier sets one. |
| 1690017, 1690258 | `src/choker.cpp` `anti_leech_score`, `unchoke_compare_rr` | Spot check for the "Pointer to local outside scope" pattern: the only local is `std::shared_ptr<torrent> const t`, which outlives every use; nothing escapes. |
| 1690334 | `src/part_file.cpp` `read` | Spot check for the "Double unlock" pattern: `std::unique_lock::unlock()` releases ownership, so the destructor does not unlock again. |

## Pattern (likely FP, not individually reviewed)

These categories are dominated by Coverity modelling issues in asio-style
code. Spot checks above found no real defects. Review individually only if
a specific report looks suspicious.

- **Pointer to local outside scope** (50): 1689820 1689832 1689844 1689856
  1689861 1689865 1689868 1689875 1689892 1689897 1689903 1689907 1689915
  1689940 1689954 1690012 1690017 1690019 1690057 1690062 1690065 1690066
  1690069 1690087 1690105 1690120 1690121 1690139 1690159 1690166 1690180
  1690206 1690220 1690226 1690233 1690242 1690248 1690252 1690253 1690258
  1690279 1690280 1690313 1690331 1690341 1690355 1690376 1690387 1690390
  1690412
- **Using a moved object** (37), mostly the move-captured handler chains in
  `socks5_stream.hpp`, `http_stream.hpp`, `ssl_stream.hpp` and
  `proxy_base.hpp`, and handler lambdas in `session_handle.cpp` /
  `torrent_handle.cpp`: 1689827 1689843 1689864 1689866 1689900 1689911
  1689917 1689929 1689941 1689942 1689969 1689982 1689988 1690009 1690056
  1690089 1690097 1690138 1690172 1690193 1690214 1690218 1690228 1690231
  1690237 1690240 1690257 1690261 1690274 1690286 1690292 1690324 1690332
  1690343 1690352 1690418 1690432
- **Uncaught exception** (20), destructors and `abort()` paths that can
  only throw on allocation failure: 1689840 1689867 1689896 1689901 1689905
  1689924 1689939 1689980 1689995 1690008 1690016 1690068 1690122 1690126
  1690131 1690176 1690298 1690319 1690345 1690407

## Data races (reviewed 2026-12-01)

First-party reports only; the rest are in `deps/libdatachannel` (usrsctp,
libjuice) or Boost.Asio / libstdc++ headers.

| CID | Location | Verdict |
| --- | --- | --- |
| 1690185 | `include/libtorrent/aux_/disk_cache.hpp` `buffer_level` | False positive. Documented as requiring `m_mutex`; every caller in `disk_cache.cpp` holds it (the `flush_to_disk` `scope_end` asserts `l.owns_lock()`). |
| 1690200 | `src/disk_cache.cpp` `kick_hasher` | False positive. Hashes outside the lock by design: `hashing_flag` gives the hasher exclusive ownership of `ph` and `hasher_cursor`, and the block pointers are snapshotted under the lock (see `.claude/rules/disk-cache.md`). |
| 1690110 | `src/disk_cache.cpp` `flush_to_disk` | False positive. Same protocol with `flushing_flag`: the job snapshot is taken under the mutex and the write runs unlocked. |
| 1690064 | `src/disk_cache.cpp` `kick_pending_hashers` | False positive. Counters are modified with `m_mutex` held. |
| 1690140 | `src/mmap_disk_io.cpp` `add_fence_job` | False positive. Lock-free `m_abort` read is documented: only written on the network thread, which is where `add_fence_job` runs. |
| 1690340 | `src/mmap_disk_io.cpp` `add_job` | Hardened (see Fixed). |

## Double unlock (reviewed 2026-12-01)

All 24 first-party reports were read individually; none is a double unlock.
Three more (1690063, 1690288, 1690291) are in `deps/libdatachannel`.

Every case uses `std::unique_lock`, whose `unlock()` clears ownership so the
destructor does not unlock again. Coverity's model misses that. Each was
checked for a path that calls `unlock()` twice without a `lock()` between:

| CID | Location | Lock flow |
| --- | --- | --- |
| 1689858, 1689992, 1690334, 1690249 | `src/part_file.cpp` `write`, `writev`, `read`, `do_hash` | One `unlock()` before the unlocked I/O, then return. |
| 1690033 | `src/part_file.cpp` `export_file` | Loop unlocks for I/O and relocks before the next iteration; the mid-I/O `return` and a throw from `f` leave the lock unowned. |
| 1690153, 1689885 | `src/mmap_disk_io.cpp` `add_job`, `add_fence_job` | One `unlock()` after queueing. |
| 1689925, 1690108 | `src/mmap_disk_io.cpp` `async_delete_files`, `async_stop_torrent` | No locking of their own; reported through the inlined `add_fence_job`. |
| 1690096, 1690305 | `abort` (mmap, pread) | Early `return` while locked, otherwise one `unlock()`. |
| 1690362, 1689893 | `update_stats_counters` (mmap, pread) | One `unlock()`. |
| 1689888 | `src/mmap_disk_io.cpp` `thread_fun` | `wait_for_job(l)` returns with the lock held; the loop unlocks for the job and relocks; one final `unlock()`. |
| 1689950 | `src/pread_disk_io.cpp` `thread_fun` | Every `unlock()` is relocked before `continue`/`break`/loop; `flush_fenced_storages(l)` and `try_flush_cache(..., l)` return with the lock held. |
| 1689972, 1690124 | `src/pread_disk_io.cpp` `immediate_execute`, `queue_job` | One `unlock()` per lock scope. |
| 1690070, 1690194, 1690304 | `src/file_pool_impl.cpp` `release` (3 overloads) | One `unlock()`; the two-lock overload releases `l2` in its destructor. |
| 1690320 | `src/disk_completed_queue.cpp` `call_job_handlers` | One `unlock()` after taking the list. |
| 1689842, 1689944 | `src/disk_cache.cpp` `flush_storage`, `flush_to_disk` | Condition-variable waits and `flush_piece_impl(l)`, which returns with the lock held (asserted). |
| 1689878 | `include/libtorrent/aux_/disk_cache.hpp` `hash2` | No double unlock, but the review found the unlocked invariant check fixed above. |

## Not yet reviewed

The remaining first-party Medium/Low findings (null-dereference,
unchecked library return, uninitialized field and performance reports in
`src/` and `include/`) have not been triaged.
