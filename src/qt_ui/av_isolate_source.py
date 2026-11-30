"""Build Qt variants of shared AV sources without importing wx UI utilities."""

import sys
from pathlib import Path


source, output = map(Path, sys.argv[1:])
lines = source.read_text(encoding="utf-8").splitlines(keepends=True)
include = '#include "utils.h"\n'
if lines.count(include) != 1:
    raise SystemExit(f'{source}: expected exactly one {include.strip()}')
lines[lines.index(include)] = '#include "av_core_util.h"\n'
# ffmpegsource_common.h uses std::string without including its declaration.
preamble = '#include <string>\n' if source.name == 'video_provider_ffmpegsource.cpp' else ''
output.write_text(preamble + f'#line 1 "{source.as_posix()}"\n' + ''.join(lines), encoding="utf-8")
