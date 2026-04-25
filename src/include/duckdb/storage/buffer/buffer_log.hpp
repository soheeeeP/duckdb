//===----------------------------------------------------------------------===//
//                         DuckDB
//
// duckdb/storage/buffer/buffer_log.hpp
//
//
//===----------------------------------------------------------------------===//

#pragma once

#include "duckdb/common/enum_util.hpp"
#include "duckdb/common/file_buffer.hpp"
#include "duckdb/common/typedefs.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>

#ifndef DUCKDB_NO_THREADS
#include <thread>
#endif

namespace duckdb {

inline std::atomic<FILE *> &BufLogFileAtomic() {
	static std::atomic<FILE *> log_file {nullptr};
	return log_file;
}

inline FILE *BufLogFile() {
	return BufLogFileAtomic().load(std::memory_order_relaxed);
}

inline void SetBufLogFile(const char *path) {
	FILE *new_file = (path && path[0] != '\0') ? std::fopen(path, "a") : nullptr;
	FILE *old_file = BufLogFileAtomic().exchange(new_file, std::memory_order_relaxed);
	if (old_file) {
		std::fclose(old_file);
	}
}

#define BUF_LOG(fmt, ...)                                                                                              \
	do {                                                                                                               \
		FILE *_buf_log_f = duckdb::BufLogFile();                                                                       \
		if (_buf_log_f) {                                                                                              \
			fprintf(_buf_log_f, fmt, ##__VA_ARGS__);                                                                   \
			fflush(_buf_log_f);                                                                                        \
		}                                                                                                              \
	} while (0)

inline uint64_t BufLogTimestamp() {
	static auto start = std::chrono::steady_clock::now();
	auto now = std::chrono::steady_clock::now();
	return static_cast<uint64_t>(
	    std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count());
}

inline uint64_t BufLogThreadId() {
#ifndef DUCKDB_NO_THREADS
	return static_cast<uint64_t>(std::hash<std::thread::id> {}(std::this_thread::get_id()));
#else
	return 0;
#endif
}

inline const char *FileBufferTypeToString(FileBufferType type) {
	return EnumUtil::ToChars<FileBufferType>(type);
}

} // namespace duckdb
