#pragma once

#include <libaegisub/fs_fwd.h>

#include <string>
#include <vector>

class AssFile;

namespace agi {
class BackgroundRunner;
}

namespace aegisub_qt {

struct MkvSubtitleTrack {
    int id = -1;
    std::string codec;
    std::string language;
    std::string name;
    std::string label;
};

bool HasMkvSubtitles(agi::fs::path const &filename);

std::vector<MkvSubtitleTrack> ProbeMkvSubtitleTracks(agi::fs::path const &filename,
                                                     std::string *error = nullptr);

bool ReadMkvSubtitles(agi::fs::path const &filename,
                      AssFile *target,
                      int trackId = -1,
                      agi::BackgroundRunner *br = nullptr,
                      std::string *error = nullptr);

} // namespace aegisub_qt
