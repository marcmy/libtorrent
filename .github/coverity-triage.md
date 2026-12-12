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
| 1689829, 1690165 | `src/session_impl.cpp` `incoming_connection`, `insert_peer` | Before adding a connection, both reserve room in `m_undead_peers` for every connection, so `close_connection()` (`noexcept`) can later `push_back` without allocating. `std::vector::reserve()` allocates exactly the requested size, so once full this reallocated and copied the vector on every new connection. Capacity now grows geometrically (`reserve_at_least`), keeping the same guarantee. Tested with a Debug build (asserts, full invariant checks; the existing `capacity() >= m_connections.size()` assert holds): `test_session`, `test_fast_extension`, `test_privacy`, `test_transfer` pass. |
| 1690157 | `include/libtorrent/aux_/session_impl.hpp` `m_next_lsd_torrent`, `m_next_dht_torrent` | Not a live bug: both round-robin cursors were zeroed in `start_session()`, which runs before any announce timer. Moved to default member initializers so the object is never in an uninitialized state. |
| 1690118 | `include/libtorrent/torrent_status.hpp` `active_duration`, `finished_duration`, `seeding_duration` | Real, minor. `std::chrono::seconds` has a defaulted constructor, so in a default-constructed `torrent_status` (whose constructor is `{}`) these counters were indeterminate, unlike every other field. `torrent::status()` always overwrites them, so only users who build their own `torrent_status` could read garbage. Now `= seconds{0}`, like `next_announce`; the deprecated ABI-1 `announce_interval` got the same initializer. No layout change. |
| 1690365 | `include/libtorrent/aux_/chained_buffer.hpp` `buffer_t` | Hardening: `destruct_holder` and `move_holder` are always set by `init_buffer_entry()` right after `emplace_back()`/`emplace_front()`, so not a live bug. Now `= nullptr`. The `holder` storage stays uninitialized on purpose. |
| 1690164 | `src/torrent.cpp` `connect_web_seed` | Removed `if (!c) return;` after `std::make_shared`, which throws instead of returning null. |
| 1689918, 1690325 | `src/session_impl.cpp` `on_udp_packet`, `src/peer_connection.cpp` `update_interest` | Performance, on hot paths. The UDP re-arm lambda (run after every batch of packets) captured two `weak_ptr`s by copy, and its `std::move` of them was a no-op because the lambda was not `mutable`. Now init-captured by move. `update_interest` copied `self()` into the posted lambda; now init-captured. Saves atomic reference-count operations per packet batch and per interest update. |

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
| 1690141 | `src/merkle_tree.cpp` `add_hashes` | False positive (reviewed 2026-12-05). The overflow candidate is `merkle_num_leafs()`, which loops forever for counts above 2^30. `hash_picker::add_hashes()` only asserts `validate_hash_request()`, but its sole network caller, `bt_peer_connection::on_hashes()`, calls it in release builds too (count capped at 8192) and disconnects on failure, and only accepts responses matching a request it sent. |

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

## Round 3: remaining Medium/High reports (reviewed 2026-12-05)

The four fixed above are listed under "Fixed". Everything else is a false
positive; no code changes.

| CID | Location | Reason |
| --- | --- | --- |
| 1689848 | `src/torrent_info.cpp` `valid_path_character` | On Linux `invalid_chars` is `""_sv`; `std::find(begin, end)` compares `string_view` iterators, which is correct (an empty range). |
| 1689860 | `src/piece_picker.cpp` `dec_refcount` | `--p.peer_count` only runs for a peer that was counted (refcounts are paired, asserted with `p.peer_count > 0`). |
| 1689891 | `src/string_util.cpp` `parse_comma_separated_string_port` | `end - colon - 1` is only reached with `start < colon < end`. |
| 1690119 | `src/utp_stream.cpp` `parse_sack` | uTP sequence numbers are modulo 2^16 and masked with `ACK_MASK`; the wraparound is intended. |
| 1689877, 1690144 | `include/libtorrent/aux_/readwrite.hpp` `readwrite_impl`, `readwrite_vec_impl` | `ret` sums bytes transferred into one caller buffer whose size is an `int`, so it cannot exceed `INT_MAX`. |
| 1689993 | `include/libtorrent/aux_/io.hpp` `write_impl` | `shift` runs from `(sizeof(T) - 1) * 8` down to 0, always less than the width of `T`; one-byte types use a separate overload. |
| 1689920 | `src/kademlia/node_id.cpp` `generate_prefix_mask` | Intentional: `(0xff << (8 - (bits & 7))) & 0xff` is 0 when `bits` is a multiple of 8, which is the correct mask byte. |
| 1689973 | `src/enum_net.cpp` `parse_nl_address` | The two `IFA_LOCAL` branches differ (v6 adds the scope id); identical only after macro expansion of `rta_data`. |
| 1690207 | `src/peer_connection.cpp` `get_peer_info` | Division is inside `else` of `if (p.pieces.empty())`. |
| 1690310 | `src/utf8.cpp` `parse_utf8_codepoint` | Defensive: `case 1` and `sequence_len > 4` are unreachable after the early returns, but keep the switch complete. |
| 1689871, 1690090, 1690227 | `src/torrent.cpp` `set_ssl_cert_buffer` | Asio `use_*` overloads report through `ec`, which is checked; the ignored return is the same error code. |
| 1689930, 1690038, 1690055, 1690079, 1690106, 1690142, 1690155, 1690380, 1690391 | `upnp.cpp`, `udp_socket.cpp`, `natpmp.cpp`, `file.cpp`, `lsd.cpp` | Best-effort calls: socket options taken with `ignore_errors` or an `ec` that is handled, UDP sends whose loss is retried by the protocol, and `posix_fadvise` hints. |
| 1690203 | `src/torrent.cpp` `pick_time_critical_block` | The ignored `pick_busy_blocks()` result is redundant: the caller tests `interesting_blocks.empty()` straight after. |
| 1690235 | `src/bt_peer_connection.cpp` `on_receive_impl` (PE `crypto_select`) | Intentional: `mask << 1` on a `std::uint32_t` drops the top bit, which is well-defined for unsigned types. With `prefer_rc4`, the loop narrows `crypto_select` to its highest set bit (3 becomes 2, RC4). |
| 1690281, 1690322 | `session_impl::external_address`, `external_ip::external_address` | The `is_v6()` result is not ignored: it is used directly as an array index (`ips[...][addr.is_v6()]`, `m_addresses[...][ip.is_v6()]`). Coverity only counts a use inside a condition as checking it. |
| 1690374, 1690399 | `src/torrent.cpp`, `src/peer_connection.cpp` constructors | Every scalar has a default member initializer or is set in the constructor (checked mechanically against the class definitions). |
| 1690416 | `include/libtorrent/aux_/session_udp_sockets.hpp` | `handler_storage` is raw handler storage, uninitialized by design. |

## Low-impact performance reports (reviewed 2026-12-05)

The two on hot paths are fixed (see "Fixed"). The other 62 are upstream code
on paths where the copy is negligible, so changing them would only add merge
conflicts with upstream.

| CIDs | Report | Verdict |
| --- | --- | --- |
| 1202675, 1202686, 1689831, 1689851, 1689876, 1689894, 1690027, 1690046, 1690095, 1690161, 1690171, 1690192, 1690260, 1690300, 1690344, 1690357, 1690415 | Big parameter passed by value | Mostly the Asio idiom of taking completion handlers by value and moving them on (`proxy_base`, `utp_stream`, `polymorphic_socket` `async_read_some`/`async_write_some`). The rest are sink parameters moved into place (`add_torrent_alert`, tracker requests, `create_peer_connection`) on once-per-connection or once-per-announce paths. |
| 1689828, 1689836, 1689837, 1689839, 1689849, 1689852, 1689873, 1689890, 1689914, 1689926, 1689933, 1689946, 1689952, 1689955, 1689957, 1689966, 1690005, 1690010, 1690029, 1690035, 1690039, 1690073, 1690082, 1690100, 1690128, 1690133, 1690163, 1690178, 1690187, 1690190, 1690204, 1690210, 1690223, 1690225, 1690241, 1690256, 1690269, 1690272, 1690283, 1690296, 1690312, 1690336, 1690428 | Variable copied when it could be moved | One-off copies of a `shared_ptr`, string or small vector per connection, announce, DHT request, resolver lookup or torrent load. None runs per block or per packet. |
| 1690078, 1690147 | Use of auto that causes a copy | `on_choke` (once per choke message) and `resolver::on_lookup` (once per DNS lookup). |

## Still reported after the fixes (build 856627, reviewed 2026-12-08)

Build 856627 analysed `340354329`, which has every fix above. Coverity marks
a defect fixed only when all of its events go away, so these reports now point
at other events in the same functions.

| CID | Location | Verdict |
| --- | --- | --- |
| 1689918 | `src/session_impl.cpp` `on_udp_packet` | Fixed (second part). The re-arm lambda's copies were removed earlier. The remaining event was `listen_socket` copied into the `listen_socket_handle` for every DHT packet; it is now moved, because it is not used afterwards. |
| 1690157 | `src/session_impl.cpp` `session_impl()` | Intentional. The remaining members are `m_tick_handler_storage`, `m_abort_handler_storage` and `m_submit_jobs_handler_storage`. Their `.bytes` arrays are raw, aligned storage for completion handlers, which construct objects in them with placement new. |
| 1690287 | `src/torrent.cpp` `force_recheck` | False positive. The trace says `update_state_timers()` dereferences a null `m_picker`, but it only calls `is_seed()` and `is_finished()`, and both check `m_picker` / `has_picker()` first. The real bug in this function was fixed earlier. |
| 1690340 | `src/mmap_disk_io.cpp` `add_job` | False positive. `m_abort` is written in `abort()` and read in `add_job()`, and both run on the network thread. `abort()` takes `m_job_mutex` only to make setting the flag and checking the disk thread count one atomic step for the disk threads, which never read `m_abort` without the lock. |

## New in build 856627

| CID | Location | Verdict |
| --- | --- | --- |
| 1692694 | `src/http_connection.cpp` `start` | False positive. Introduced upstream by `37daf4b98`, which made `create_socket()` return early, without a socket, when the SSL context has expired. That path also sets `ec`, and `start()` returns as soon as `ec` is set, so `connect()` is only reached once `m_sock` has been created by `std::make_unique`. |

## Not yet reviewed

Nothing outstanding as of build 856627.
