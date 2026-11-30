// Copyright (c) 2012, Thomas Goyne <plorkyeran@aegisub.org>
//
// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
//
// Aegisub Project http://www.aegisub.org/

#pragma once

#include <libaegisub/scoped_ptr.h>
#include <libaegisub/fs_fwd.h>

#include <boost/filesystem/path.hpp>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include <dwrite.h>

class AssDialogue;
class AssFile;

namespace aegisub_qt {

using FontCollectorStatusCallback = std::function<void(std::string, int)>;

struct CollectionResult {
	std::vector<std::uint32_t> missing;
	std::vector<agi::fs::path> paths;
	bool fake_bold = false;
	bool fake_italic = false;
};

class GdiFontFileLister {
	agi::scoped_holder<HDC> dc_sh;
	agi::scoped_holder<IDWriteFactory*> dwrite_factory_sh;
	agi::scoped_holder<IDWriteFontCollection*> font_collection_sh;
	agi::scoped_holder<IDWriteGdiInterop*> gdi_interop_sh;

public:
	GdiFontFileLister();
	CollectionResult GetFontPaths(std::string const& facename, int bold, bool italic,
		std::vector<std::uint32_t> const& characters);
};

class FontCollector {
	struct StyleInfo {
		std::string facename;
		int bold;
		bool italic;
		bool operator<(StyleInfo const& rgt) const;
	};

	struct UsageData {
		std::vector<std::uint32_t> chars;
		bool drawing = false;
		std::vector<int> lines;
		std::vector<std::string> styles;
	};

	FontCollectorStatusCallback status_callback;
	GdiFontFileLister lister;
	std::map<StyleInfo, UsageData> used_styles;
	std::map<std::string, StyleInfo> styles;
	std::vector<agi::fs::path> results;
	int missing = 0;
	int missing_glyphs = 0;

	void ProcessDialogueLine(const AssDialogue *line, int index);
	void ProcessChunk(std::pair<StyleInfo, UsageData> const& style);
	void PrintUsage(UsageData const& data);

public:
	explicit FontCollector(FontCollectorStatusCallback status_callback);
	std::vector<agi::fs::path> GetFontPaths(const AssFile *file);
	int MissingCount() const { return missing; }
};

} // namespace aegisub_qt
