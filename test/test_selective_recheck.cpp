/*

Copyright (c) 2026
All rights reserved.

You may use, distribute and modify this code under the terms of the BSD license,
see LICENSE file.
*/

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "libtorrent/aux_/file_pool.hpp"
#include "libtorrent/aux_/path.hpp"
#include "libtorrent/aux_/pread_storage.hpp"
#include "libtorrent/aux_/session_settings.hpp"
#include "libtorrent/alert_types.hpp"
#include "libtorrent/bencode.hpp"
#include "libtorrent/create_torrent.hpp"
#include "libtorrent/download_priority.hpp"
#include "libtorrent/hasher.hpp"
#include "libtorrent/load_torrent.hpp"
#include "libtorrent/mmap_disk_io.hpp"
#include "libtorrent/pread_disk_io.hpp"
#include "libtorrent/session.hpp"
#include "libtorrent/session_params.hpp"
#include "libtorrent/settings_pack.hpp"
#include "libtorrent/torrent_flags.hpp"
#include "libtorrent/torrent_handle.hpp"

#include "settings.hpp"
#include "setup_transfer.hpp"
#include "test.hpp"
#include "test_utils.hpp"

#ifdef TORRENT_WINDOWS
#include "libtorrent/aux_/windows.hpp"
#include "libtorrent/aux_/win_util.hpp"
#include <winioctl.h>
#endif

using namespace lt;
using namespace std::chrono_literals;

namespace {

constexpr int test_piece_size = 0x10000;
constexpr int kept_size = 5 * test_piece_size + 0x8000;
constexpr int other_size = test_piece_size;

// Two files that share piece 5. The data is compressible, but every block is
// different.
std::vector<char> spanning_data()
{
	std::vector<char> ret(std::size_t(kept_size + other_size));
	for (std::size_t i = 0; i < ret.size(); ++i)
		ret[i] = char((i / 512) % 251);
	return ret;
}

add_torrent_params spanning_torrent(std::vector<char> const& data)
{
	std::vector<create_file_entry> fs;
	fs.emplace_back(combine_path("wof", "kept"), kept_size);
	fs.emplace_back(combine_path("wof", "other"), other_size);
	lt::create_torrent t(std::move(fs), test_piece_size, create_torrent::v1_only);
	for (piece_index_t const p : t.piece_range())
	{
		std::ptrdiff_t const start = static_cast<int>(p) * std::ptrdiff_t(test_piece_size);
		std::ptrdiff_t const len =
			std::min(std::ptrdiff_t(test_piece_size), std::ptrdiff_t(data.size()) - start);
		t.set_hash(p, hasher(span<char const>(data).subspan(start, len)).final());
	}
	return load_torrent_buffer(bencode(t.generate()));
}

void write_file(std::string const& path, span<char const> data)
{
	std::ofstream f(path.c_str(), std::ios::binary | std::ios::trunc);
	f.write(data.data(), data.size());
	TEST_CHECK(f.good());
}

std::vector<char> read_file(std::string const& path)
{
	std::ifstream f(path.c_str(), std::ios::binary);
	return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// creates <dir>/wof/kept and, optionally, <dir>/wof/other
std::string make_files(std::string const& dir, span<char const> data, bool const other)
{
	error_code ec;
	remove_all(dir, ec);
	ec.clear();
	create_directories(combine_path(dir, "wof"), ec);
	TEST_CHECK(!ec);
	std::string const kept = combine_path(dir, combine_path("wof", "kept"));
	write_file(kept, data.first(kept_size));
	if (other)
		write_file(combine_path(dir, combine_path("wof", "other")), data.subspan(kept_size));
	return kept;
}

enum class read_op { hash, read, readv };

// The skipped file is gone and the part file has nothing for the shared piece.
// However that is discovered, rebuilding the piece must not write to the file
// that is still complete.
void test_missing_part_file_guard(read_op const op)
{
	std::string const dir = complete("tmp_partfile_guard");
	std::vector<char> const data = spanning_data();
	std::string const kept = make_files(dir, data, false);
	add_torrent_params const atp = spanning_torrent(data);

	{
		aux::session_settings sett;
		aux::file_pool pool;
		aux::vector<download_priority_t, file_index_t> const prio(
			std::vector<download_priority_t>{default_priority, dont_download});
		renamed_files rf;
		storage_params const params{atp.ti->layout(),
			rf,
			dir,
			{},
			storage_mode_sparse,
			prio,
			sha1_hash{},
			true,
			false};
		aux::pread_storage s(params, pool);
		storage_error se;
		s.initialize(sett, se);
		TEST_CHECK(!se);

		std::vector<char> buf(test_piece_size);
		if (op == read_op::hash)
		{
			hasher h;
			s.hash(sett, h, test_piece_size, 5_piece, 0, aux::open_mode::read_only, {}, se);
		}
		else if (op == read_op::read)
		{
			s.read(sett, buf, 5_piece, 0, aux::open_mode::read_only, {}, se);
		}
		else
		{
			std::array<span<char>, 2> const vec{
				{span<char>(buf).first(0x8000), span<char>(buf).subspan(0x8000)}};
			s.readv(sett, vec, 5_piece, 0, aux::open_mode::read_only, {}, se);
		}
		TEST_EQUAL(se.ec, error_code(errors::partfile_missing_piece));
		TEST_CHECK(s.partfile_repair(5_piece));

		// use data that differs from the file, to tell whether it's written
		std::vector<char> const junk(test_piece_size, 'x');
		se = storage_error();
		TEST_EQUAL(s.write(sett, span<char const>(junk), 5_piece, 0, {}, {}, se), test_piece_size);
		TEST_CHECK(!se);
	}
	TEST_CHECK(read_file(kept) == std::vector<char>(data.begin(), data.begin() + kept_size));
	error_code ec;
	remove_all(dir, ec);
}

#ifdef TORRENT_WINDOWS

struct win_file
{
	win_file(std::string const& path, DWORD const access)
		: h(::CreateFileW(convert_to_native_path_string(path).c_str(),
			  access,
			  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			  nullptr,
			  OPEN_EXISTING,
			  FILE_ATTRIBUTE_NORMAL,
			  nullptr))
	{}
	win_file(win_file const&) = delete;
	win_file& operator=(win_file const&) = delete;
	~win_file()
	{
		if (h != INVALID_HANDLE_VALUE)
			::CloseHandle(h);
	}
	HANDLE h;
};

struct wofutil
{
	static constexpr char const* library_name = "Wofutil.dll";
};

// the equivalent of "compact /c /exe:lzx". Returns false if the volume doesn't
// support it, which is the case when the WOF driver isn't attached to it
bool wof_compress(std::string const& path)
{
	using set_location_t = HRESULT(WINAPI*)(HANDLE, ULONG, PVOID, ULONG);
	auto const set_location =
		aux::get_library_procedure<wofutil, set_location_t>("WofSetFileDataLocation");
	if (set_location == nullptr)
		return false;

	ULONG const wof_provider_file = 2;
	// WOF_FILE_COMPRESSION_INFO_V1, the algorithm (LZX) and flags
	std::array<ULONG, 2> info{{1, 0}};
	win_file f(path, GENERIC_READ | GENERIC_WRITE);
	HRESULT const ret = set_location(f.h, wof_provider_file, info.data(), ULONG(sizeof(info)));
	if (ret == HRESULT_FROM_WIN32(ERROR_INVALID_FUNCTION)
		|| ret == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED))
		return false;
	if (FAILED(ret))
		std::printf("WofSetFileDataLocation: 0x%08x\n", unsigned(ret));
	TEST_CHECK(SUCCEEDED(ret));
	return true;
}

bool is_wof_compressed(std::string const& path)
{
	std::array<ULONG, 16> out{};
	DWORD const fsctl_get_external_backing = 0x90310;
	win_file f(path, GENERIC_READ);
	DWORD ret = 0;
	return ::DeviceIoControl(f.h,
			   fsctl_get_external_backing,
			   nullptr,
			   0,
			   out.data(),
			   DWORD(sizeof(out)),
			   &ret,
			   nullptr)
		!= FALSE;
}

// "kept" is complete and compressed and "other" is missing. A full check fails
// the piece they share, and it is downloaded again from a seed. That must not
// decompress "kept", unless its content really has to change.
void test_redownload_shared_piece(disk_io_constructor_type const& disk_io,
	download_priority_t const other_priority,
	bool const corrupt)
{
	std::string const seed_dir = complete("tmp_wof_seed");
	std::string const dir = complete("tmp_wof_download");
	std::vector<char> const data = spanning_data();
	make_files(seed_dir, data, true);

	std::vector<char> local = data;
	if (corrupt)
		local[std::size_t(kept_size - 1)] ^= 1;
	std::string const kept = make_files(dir, local, false);
	if (!wof_compress(kept))
	{
		std::printf("SKIPPED: WOF compression is not supported on this volume\n");
		return;
	}
	TEST_CHECK(is_wof_compressed(kept));

	{
		settings_pack pack = settings();
		pack.set_str(settings_pack::listen_interfaces, test_listen_interface());
		pack.set_int(settings_pack::max_retry_port_bind, 10);
		pack.set_bool(settings_pack::enable_dht, false);
		pack.set_bool(settings_pack::enable_lsd, false);
		pack.set_bool(settings_pack::enable_upnp, false);
		pack.set_bool(settings_pack::enable_natpmp, false);
		lt::session seed(pack);
		session_params params(pack);
		params.disk_io_constructor = disk_io;
		lt::session ses(std::move(params));

		add_torrent_params p = spanning_torrent(data);
		p.flags &= ~(torrent_flags::paused | torrent_flags::auto_managed);
		p.save_path = seed_dir;
		torrent_handle const seed_h = seed.add_torrent(p);
		p.save_path = dir;
		p.file_priorities = {default_priority, other_priority};
		torrent_handle const h = ses.add_torrent(p);

		// the check must have dropped the shared piece, or this tests nothing
		wait_for_alert(ses, torrent_checked_alert::alert_type, "ses");
		TEST_CHECK(h.have_piece(0_piece));
		TEST_CHECK(!h.have_piece(5_piece));
		TEST_CHECK(is_wof_compressed(kept));

		for (int i = 0; i < 100 && !seed_h.status().is_seeding; ++i)
			std::this_thread::sleep_for(100ms);
		h.connect_peer(tcp::endpoint(make_address("127.0.0.1"), seed.listen_port()));

		for (int i = 0; i < 200 && !h.status().is_finished; ++i)
			std::this_thread::sleep_for(100ms);
		TEST_CHECK(h.status().is_finished);
		TEST_CHECK(h.have_piece(5_piece));
		h.flush_cache();
		wait_for_alert(ses, cache_flushed_alert::alert_type, "ses");
	}

	TEST_EQUAL(is_wof_compressed(kept), !corrupt);
	TEST_CHECK(read_file(kept) == std::vector<char>(data.begin(), data.begin() + kept_size));
	if (other_priority != dont_download)
	{
		TEST_CHECK(read_file(combine_path(dir, combine_path("wof", "other")))
			== std::vector<char>(data.begin() + kept_size, data.end()));
	}

	error_code ec;
	remove_all(seed_dir, ec);
	remove_all(dir, ec);
}
#endif // TORRENT_WINDOWS

} // anonymous namespace

TORRENT_TEST(missing_part_file_guard_hash) { test_missing_part_file_guard(read_op::hash); }
TORRENT_TEST(missing_part_file_guard_read) { test_missing_part_file_guard(read_op::read); }
TORRENT_TEST(missing_part_file_guard_readv) { test_missing_part_file_guard(read_op::readv); }

#ifdef TORRENT_WINDOWS
// the missing file is not selected, its part of the piece goes to the part file
TORRENT_TEST(wof_skipped_neighbor_pread)
{
	test_redownload_shared_piece(pread_disk_io_constructor, dont_download, false);
}

// the missing file is selected, it's downloaded again
TORRENT_TEST(wof_wanted_neighbor_pread)
{
	test_redownload_shared_piece(pread_disk_io_constructor, default_priority, false);
}

// the compressed file is damaged, it has to be written to
TORRENT_TEST(wof_corrupt_file_pread)
{
	test_redownload_shared_piece(pread_disk_io_constructor, default_priority, true);
}

#if TORRENT_HAVE_MAP_VIEW_OF_FILE
#include "libtorrent/aux_/disable_deprecation_warnings_push.hpp"
TORRENT_TEST(wof_skipped_neighbor_mmap)
{
	test_redownload_shared_piece(mmap_disk_io_constructor, dont_download, false);
}

TORRENT_TEST(wof_wanted_neighbor_mmap)
{
	test_redownload_shared_piece(mmap_disk_io_constructor, default_priority, false);
}

TORRENT_TEST(wof_corrupt_file_mmap)
{
	test_redownload_shared_piece(mmap_disk_io_constructor, default_priority, true);
}
#include "libtorrent/aux_/disable_warnings_pop.hpp"
#endif
#endif // TORRENT_WINDOWS

TORRENT_TEST(selective_recheck_missing_seed_file)
{
	char const* const dir = "tmp_selective_recheck";
	error_code ec;
	remove_all(dir, ec);
	create_directory(dir, ec);
	TEST_CHECK(!ec);

	std::string const file_path = combine_path(dir, "temporary");
	std::ofstream file(file_path.c_str(), std::ios::binary);
	TEST_CHECK(file.good());

	auto p = ::create_torrent(&file, "temporary", 16 * 1024, 4, false
		, create_torrent::v1_only);
	file.close();

	std::ifstream input(file_path.c_str(), std::ios::binary);
	std::vector<char> const original_data{
		std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	TEST_CHECK(!original_data.empty());
	input.close();

	settings_pack pack = settings();
	pack.set_str(settings_pack::listen_interfaces, test_listen_interface());
	pack.set_int(settings_pack::max_retry_port_bind, 10);
	pack.set_bool(settings_pack::enable_dht, false);
	pack.set_bool(settings_pack::enable_lsd, false);
	pack.set_bool(settings_pack::enable_upnp, false);
	pack.set_bool(settings_pack::enable_natpmp, false);
	lt::session ses(pack);

	p.save_path = dir;
	// Match qBittorrent's manual test: the completed torrent is paused.
	p.flags |= torrent_flags::paused;
	p.flags &= ~torrent_flags::auto_managed;
	p.flags |= torrent_flags::seed_mode;
	torrent_handle h = ses.add_torrent(std::move(p), ec);
	TEST_CHECK(!ec);
	TEST_CHECK(h.is_valid());
	TEST_CHECK(h.have_piece(0_piece));

	// Force the backing file to be opened first. On Windows an already-open
	// handle can remain readable after the path is moved/deleted, which used to
	// let selective recheck hash stale storage and incorrectly keep the piece.
	h.read_piece(0_piece);
	alert const* const a = wait_for_alert(ses, read_piece_alert::alert_type, "ses");
	TEST_CHECK(a);
	if (a)
	{
		read_piece_alert const* const rp = alert_cast<read_piece_alert>(a);
		TEST_CHECK(rp);
		if (rp) TEST_CHECK(!rp->error);
	}

	remove(file_path, ec);
	TEST_CHECK(!ec);

	std::atomic<int> progress_completed{-2};
	std::atomic<int> progress_total{-2};
	auto const on_progress = [&progress_completed, &progress_total](int const completed, int const total)
	{
		progress_completed.store(completed);
		progress_total.store(total);
	};

	h.recheck_files({0_file}, on_progress);

	bool invalidated = false;
	for (int i = 0; i < 100; ++i)
	{
		if (!h.have_piece(0_piece))
		{
			invalidated = true;
			break;
		}
		std::this_thread::sleep_for(50ms);
	}

	TEST_CHECK(invalidated);
	for (int i = 0; i < 100 && progress_completed.load() != progress_total.load(); ++i)
		std::this_thread::sleep_for(10ms);
	TEST_CHECK(progress_total.load() > 0);
	TEST_EQUAL(progress_completed.load(), progress_total.load());
	TEST_CHECK(h.is_valid());

	// Keep the file skipped while it is absent. This makes storage route it to
	// the part file, reproducing qBittorrent's unchecked-file case.
	h.file_priority(0_file, dont_download);
	h.flush_cache();
	alert const* const flushed = wait_for_alert(ses, cache_flushed_alert::alert_type, "ses");
	TEST_CHECK(flushed);
	TEST_EQUAL(h.file_priority(0_file), dont_download);

	// Restore the exact bytes under a different filename and remap the missing
	// torrent file to it. This matches qBittorrent's Content rename/remap flow:
	// the original path remains absent while the renamed target already exists.
	std::string const replacement_name = "replacement";
	std::string const replacement_path = combine_path(dir, replacement_name);
	std::ofstream restored(replacement_path.c_str(), std::ios::binary);
	TEST_CHECK(restored.good());
	restored.write(original_data.data(), static_cast<std::streamsize>(original_data.size()));
	restored.close();

	h.rename_file(0_file, replacement_name);
	alert const* const renamed = wait_for_alert(ses, file_renamed_alert::alert_type, "ses");
	TEST_CHECK(renamed);
	TEST_CHECK(!exists(file_path, ec));
	TEST_CHECK(!ec);
	TEST_CHECK(exists(replacement_path, ec));
	TEST_CHECK(!ec);
	TEST_EQUAL(h.file_priority(0_file), dont_download);

	progress_completed.store(-2);
	progress_total.store(-2);
	h.recheck_files({0_file}, on_progress);

	bool repromoted = false;
	for (int i = 0; i < 100; ++i)
	{
		if (h.have_piece(0_piece))
		{
			repromoted = true;
			break;
		}
		std::this_thread::sleep_for(50ms);
	}

	TEST_CHECK(repromoted);
	for (int i = 0; i < 100 && progress_completed.load() != progress_total.load(); ++i)
		std::this_thread::sleep_for(10ms);
	TEST_CHECK(progress_total.load() > 0);
	TEST_EQUAL(progress_completed.load(), progress_total.load());
	TEST_CHECK(h.is_valid());
	TEST_EQUAL(h.file_priority(0_file), dont_download);

	remove_all(dir, ec);
}

// A seeded file is deleted and then unselected before a selective recheck.
// Storage then reads that file from the part file, which has no data for it.
// The missing part-file piece must invalidate the piece, not error the torrent.
TORRENT_TEST(selective_recheck_missing_skipped_file)
{
	char const* const dir = "tmp_selective_recheck_skipped";
	error_code ec;
	remove_all(dir, ec);
	create_directory(dir, ec);
	TEST_CHECK(!ec);

	std::string const file_path = combine_path(dir, "temporary");
	std::ofstream file(file_path.c_str(), std::ios::binary);
	TEST_CHECK(file.good());

	auto p = ::create_torrent(&file, "temporary", 16 * 1024, 4, false
		, create_torrent::v1_only);
	file.close();

	settings_pack pack = settings();
	pack.set_str(settings_pack::listen_interfaces, test_listen_interface());
	pack.set_int(settings_pack::max_retry_port_bind, 10);
	pack.set_bool(settings_pack::enable_dht, false);
	pack.set_bool(settings_pack::enable_lsd, false);
	pack.set_bool(settings_pack::enable_upnp, false);
	pack.set_bool(settings_pack::enable_natpmp, false);
	lt::session ses(pack);

	p.save_path = dir;
	p.flags |= torrent_flags::paused;
	p.flags &= ~torrent_flags::auto_managed;
	p.flags |= torrent_flags::seed_mode;
	torrent_handle h = ses.add_torrent(std::move(p), ec);
	TEST_CHECK(!ec);
	TEST_CHECK(h.is_valid());
	TEST_CHECK(h.have_piece(0_piece));

	remove(file_path, ec);
	TEST_CHECK(!ec);

	h.file_priority(0_file, dont_download);
	h.flush_cache();
	alert const* const flushed = wait_for_alert(ses, cache_flushed_alert::alert_type, "ses");
	TEST_CHECK(flushed);
	TEST_EQUAL(h.file_priority(0_file), dont_download);

	std::atomic<int> progress_completed{-2};
	std::atomic<int> progress_total{-2};
	h.recheck_files({0_file}, [&](int const completed, int const total)
	{
		progress_completed.store(completed);
		progress_total.store(total);
	});

	for (int i = 0; i < 200
		&& (progress_total.load() <= 0 || progress_completed.load() != progress_total.load()); ++i)
		std::this_thread::sleep_for(10ms);

	TEST_CHECK(progress_total.load() > 0);
	TEST_EQUAL(progress_completed.load(), progress_total.load());
	TEST_CHECK(!h.have_piece(0_piece));

	torrent_status const st = h.status();
	TEST_CHECK(!st.errc);
	if (st.errc) std::printf("unexpected torrent error: %s\n", st.errc.message().c_str());

	remove_all(dir, ec);
}
