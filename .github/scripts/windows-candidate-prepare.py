"""Run upstream preparation with candidate-specific Windows disk limits."""

import os
from pathlib import Path
import sys


if os.environ.get("RUNNER_ENVIRONMENT") != "github-hosted" or os.environ.get("Platform") != "x64":
    raise SystemExit("Run this preparation only in GitHub's hosted Windows x64 native tools environment.")

here = Path(__file__).resolve()
upstream = here.parents[2] / "Telegram/build/prepare/prepare.py"
code = upstream.read_text(encoding="utf-8")


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise SystemExit(f"Unexpected upstream preparation recipe near: {old.splitlines()[0]}")
    return text.replace(old, new, 1)


qt_start = code.index("stage('qt_' + qt,")
qt_end = code.index("stage('tg_owt',", qt_start)
qt = code[qt_start:qt_end]
qt = replace_once(qt, "    SET CONFIGURATIONS=-debug\n    SET ASSERTS=\nrelease:\n    SET CONFIGURATIONS=-debug-and-release",
                  "    SET CONFIGURATIONS=-release\n    SET ASSERTS=")
qt = replace_once(qt, "        -force-debug-info ^\n", "        -no-pch ^\n")
qt = replace_once(qt, "        -D JPEG_FOUND=1 ^\n", "        -D CMAKE_DISABLE_PRECOMPILE_HEADERS=ON ^\n        -D JPEG_FOUND=1 ^\n")
qt = replace_once(qt, "    cmake --build . --config Debug\n    cmake --install . --config Debug\n"
                  "    cmake --build .\n    cmake --install .",
                  "    cmake --build . --config Release\n    cmake --install . --config Release")
code = code[:qt_start] + qt + code[qt_end:]

code = replace_once(code, "        clearCacheKey(stage)\n", """\
        subprocess.run(['pwsh', '-NoProfile', '-File', _candidateSpace,
                        'BeforeStage', stage['name']], check=True)
        clearCacheKey(stage)
""")
code = replace_once(code, "        writeCacheKey(stage)\n", """\
        writeCacheKey(stage)
        subprocess.run(['pwsh', '-NoProfile', '-File', _candidateSpace,
                        'CompletedStage', stage['name']], check=True)
""")

sys.argv = [str(upstream), "silent"]
sys.path.insert(0, str(upstream.parent))
exec(compile(code, str(upstream), "exec"), {
    "__file__": str(upstream),
    "__name__": "__main__",
    "_candidateSpace": str(here.with_name("windows-candidate-space.ps1")),
})
