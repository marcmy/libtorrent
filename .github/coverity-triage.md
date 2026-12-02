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
| 1690287 | `src/torrent.cpp` `force_recheck` | Latent null dereference. `force_recheck()` reset `m_add_torrent_params` for any errored torrent and then called `clear_error()`, which re-runs `init()` for a torrent that never finished initializing; `init()` dereferences `m_add_torrent_params`. Not reachable today (every pre-init error path either leaves the metadata invalid or is already ruled out by `torrent_info` parsing), but one new error path away from a crash. The reset is now limited to initialized torrents, the only ones that can take the resume-retry branch it guards against. |
| (none) | `src/torrent.cpp` `second_tick` / `request_time_critical_pieces` | `request_time_critical_pieces()` dereferences `m_picker` whenever piece deadlines are set. `handle_inconsistent_hashes()` drops the picker without clearing deadlines (`clear_time_critical()` is never called), and resuming that torrent does not recreate it, so the next tick dereferenced null until a peer connection called `need_picker()`. Library users of `set_piece_deadline()` could hit it (qBittorrent does not use deadlines). Now only called when a picker exists. Found while reviewing CID 1690123; this is separate from its actual `busy_blocks` report. |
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
| 1690123 | `src/torrent.cpp` `pick_busy_blocks` | False positive (live trace reviewed 2026-12-02). `TORRENT_ALLOCA` sizes `busy_blocks` with `blocks_in_piece(i.piece)`. The caller obtains `pi` for that same piece; `blocks_for_piece(pi)` returns a span of `blocks_in_piece(pi.index)` elements. If the count is zero, the loop has no iterations; otherwise `busy_count` cannot exceed the allocated count. The separate missing-picker fix does not address this report. |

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

## Uncaught exception (reviewed 2026-12-01)

All 20 first-party reports are in functions that are `noexcept` by design
(destructors, `abort()`, `close_connection()`, `remove_peer()`,
`on_remove_peers()`), where upstream libtorrent deliberately lets an
allocation failure terminate. Each body was checked for anything that can
throw other than `std::bad_alloc`; nothing realistic was found. Nine more
reports are in Boost/libstdc++ headers and `deps/`.

| CID | Location | What can throw |
| --- | --- | --- |
| 1689896, 1690016, 1690319 | `src/disk_cache.cpp` `cached_block_entry::data`, `take_write_job`, `take_buf` | `std::get` on `write_state` / the job action, guarded by asserted preconditions (`has_buf()`, `holds_alternative<disk_job*>`, job type is write). Only a broken cache invariant could throw; terminating is the right outcome. |
| 1689840, 1690131, 1690126 | `src/torrent.cpp` `on_remove_peers`, `remove_peer` | Allocation only (`weak_ptr::lock` and container ops). |
| 1689995 | `src/session_impl.cpp` `close_connection` | Allocation only. |
| 1689867, 1690122, 1690298 | `src/session_impl.cpp` `abort` | Allocation, and Asio timer `cancel()`, which only throws if the OS call fails (not possible for an initialized timer). Sockets are closed with `error_code` overloads (`udp_socket::close()` included). |
| 1689901, 1690068 | `src/session.cpp` `~session`, `src/session_impl.cpp` `~session_impl` | Allocation only (posting the abort, iterating torrents). |
| 1689905, 1689980, 1690345 | `src/tracker_manager.cpp` `~tracker_manager` | Allocation only (`abort_all_requests`). |
| 1689924 | `src/peer_connection.cpp` `~peer_connection` | Allocation only. |
| 1690008 | `src/rtc_stream.cpp` `~rtc_stream` | Allocation only. |
| 1690176 | `src/kademlia/rpc_manager.cpp` `~rpc_manager` | Allocation only. |
| 1689939, 1690407 | `include/libtorrent/aux_/scope_end.hpp` `~scope_end_impl` | Whatever the stored callback throws. All 21 uses were checked: they adjust counters, relock a mutex, restore saved state, re-arm an Asio `async_receive_from`, or update the cache. Beyond allocation, only `std::mutex::lock` and Asio async-operation setup can throw, and those fail only on resource exhaustion. |

## Out-of-bounds (reviewed 2026-12-01)

No first-party reports. The two are in Boost.JSON
(`monotonic_resource.ipp`) and `deps/libdatachannel` (libjuice).

## Resource leak (reviewed 2026-12-01)

No first-party reports. All three are in libstdc++ (`<future>`) and Boost
headers.

## Null dereference (reviewed 2026-12-01)

Fifteen first-party reports; seventeen more are in `deps/` and system headers.
CID 1690287 and a separate issue found while reviewing CID 1690123 led to fixes (see Fixed). CID 1690123 itself is a confirmed false positive. Tested with a Debug build
(asserts, full invariant checks): `test_recheck`, `test_checking`,
`test_time_critical`, `test_torrent`, `test_read_piece`,
`test_resume_unavailable_storage`, `test_slow_hash` and `test_remap_files`
pass (116 cases).

| CID | Location | Verdict |
| --- | --- | --- |
| 1690364, 1690328 | `src/torrent.cpp` `handle_inconsistent_hashes`, `maybe_done_flushing` | No unguarded path found. After `m_picker.reset()` they call `set_have_all`, `update_state_timers`, `update_gauge` and `pause()`; every `m_picker->` reachable from those is behind `has_picker()` or an `m_picker` check (`is_seed`, `is_finished`, `remove_peer`, `clear_time_critical`). The deadline path these resets enable is fixed separately (see Fixed; discovered while reviewing CID 1690123). |
| 1689834, 1690149, 1690395 | `src/torrent.cpp` `scrape_tracker_impl`, `build_tracker_request` | False positive. `m_torrent_file` is never null: the constructor always creates one and `set_metadata` only assigns parsed metadata. The `m_torrent_file &&` checks are redundant. |
| 1690307 | `src/torrent.cpp` `add_piece` | False positive. `need_picker()` always creates the picker before `picker()` is used. |
| 1689963 | `src/torrent.cpp` `add_hashes` | False positive. Picker uses are behind `m_picker &&`; `have_piece()` handles a missing picker. |
| 1689838 | `src/peer_connection.cpp` constructor | False positive (and assert-only). `m_peer_info` is only null for incoming connections, which have no torrent, so the `!t` test short-circuits first. |
| 1690160 | `src/peer_connection.cpp` `disconnect` | False positive. Every `t->` is inside `if (t)`; picker access is behind `has_picker()`. |
| 1690221 | `src/web_peer_connection.cpp` `disconnect` | False positive. `m_web` is only nulled right after `disconnect()` has run, and `disconnect()` returns immediately once disconnecting, so it is non-null whenever the body runs. |
| 1689987 | `include/libtorrent/aux_/visit_block_iovecs.hpp` | False positive. `TORRENT_ALLOCA` yields an empty span (null data) for zero blocks, but `iovec` is only written when at least one block exists. |
| 1689912 | `src/pread_disk_io.cpp` flush lambda | False positive. `blocks` holds null for slots without a write job, but `write_buf(nullptr)` is empty, so every run passed to the lambda starts at a non-null job. |
| 1690302 | `src/piece_picker.cpp` `pick_pieces` | False positive. `ordered_partials` is only written while iterating the list it is sized from; `partials` returns early when its size would be 0. |

## Not yet reviewed

The remaining first-party Medium/Low findings (null-dereference,
unchecked library return, uninitialized field and performance reports in
`src/` and `include/`) have not been triaged.
