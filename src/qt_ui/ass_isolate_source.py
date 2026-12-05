"""Generate wx-free Qt inputs from the shared ASS model sources."""

import re
import sys
from pathlib import Path


source, output = map(Path, sys.argv[1:])
text = source.read_text(encoding="utf-8")
supported = {"ass_file.cpp", "ass_dialogue.cpp", "ass_override.cpp", "ass_style.cpp", "font_file_lister_gdi.cpp", "resolution_resampler.cpp"}
if source.name not in supported:
    raise SystemExit(f"{source}: unsupported Qt source")


def replace_once(old, new):
    global text
    if text.count(old) != 1:
        raise SystemExit(f"{source}: expected exactly one {old.strip()}")
    text = text.replace(old, new)


if source.name == "font_file_lister_gdi.cpp":
    replace_once('#include "font_file_lister.h"\n',
                 '#include "font_file_lister_qt.h"\n#include <libaegisub/exception.h>\n')
    replace_once("GdiFontFileLister::GdiFontFileLister(FontCollectorStatusCallback &)",
                 "GdiFontFileLister::GdiFontFileLister()")
    replace_once('std::vector<int> const& characters', 'std::vector<std::uint32_t> const& characters')
    for old, new in [('for (int character : characters)', 'for (auto character : characters)'),
                     ('ret.missing += character;', 'ret.missing.push_back(character);')]:
        if text.count(old) != 2:
            raise SystemExit(f"{source}: expected two occurrences of {old}")
        text = text.replace(old, new)
    replace_once('/// @brief Normalize the case', 'namespace aegisub_qt {\n\n/// @brief Normalize the case')
    text += '\n} // namespace aegisub_qt\n'
elif source.name == "ass_file.cpp":
    replace_once('#include "async_video_provider.h"\n', "")
    replace_once('#include "project.h"\n', "")
    replace_once('#include "include/aegisub/context.h"\n', "")
    context_method = re.compile(r"^void AssFile::GetEffectiveLayoutResolution\(agi::Context \*c, int &lw, int &lh\) const \{\n.*?^\}\n", re.MULTILINE | re.DOTALL)
    text, count = context_method.subn("", text)
    if count != 1:
        raise SystemExit(f"{source}: expected one context-dependent resolution overload")
elif source.name == "resolution_resampler.cpp":
    replace_once('#include "utils.h"\n', '#include "ass_core_util.h"\n')
    replace_once('#include <wx/intl.h>\n', '#include "commit_bridge.h"\n')
    replace_once(
        'ass->Commit(_("resolution resampling"), AssFile::COMMIT_SCRIPTINFO | AssFile::COMMIT_DIAG_FULL);',
        'aegisub_qt::commit(ass, "resolution resampling", AssFile::COMMIT_SCRIPTINFO | AssFile::COMMIT_STYLES | AssFile::COMMIT_DIAG_FULL);',
    )
else:
    replace_once('#include "utils.h"\n', '#include "ass_core_util.h"\n')
if source.name == "ass_style.cpp":
    replace_once("#include <wx/intl.h>\n", "\n")
    encodings = re.compile(r"^void AssStyle::GetEncodings\(wxArrayString &encodingStrings\) \{\n(?:\t[^\n]*\n|\n)*^\}\n", re.MULTILINE)
    text, count = encodings.subn(lambda match: "\n" * match[0].count("\n"), text)
    if count != 1:
        raise SystemExit(f"{source}: expected one wx-only AssStyle::GetEncodings definition")

output.write_text(f'#line 1 "{source.as_posix()}"\n' + text, encoding="utf-8")
