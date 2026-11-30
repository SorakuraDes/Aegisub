#pragma once

#include <libaegisub/fs_fwd.h>

#include <cstdint>
#include <string>

// The AV subset of src/utils.h. Keep the clamp semantics and cache cleanup
// signature in sync with that header; the implementation remains in utils.cpp.
template<typename T> inline T mid(T a, T b, T c) {
	return a > b ? a : (b > c ? c : b);
}

void CleanCache(agi::fs::path const& directory, std::string const& file_type,
                uint64_t max_size, uint64_t max_files);
