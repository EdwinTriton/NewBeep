"""Run on Windows with python -X utf8 tests/check_cascades.py."""
from pathlib import Path
import importlib.util
import os
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
guides = Path(os.getenv("BB10_GUIDES", root.parent / "bb10-skills"))
host = Path(os.getenv("QNX_HOST", "C:/bbndk_api/host_10_3_1_12/win32/x86"))
target = Path(os.getenv("QNX_TARGET", "C:/bbndk_api/target_10_3_1_995/qnx6"))
files = sorted((root / "assets").glob("*.qml"))
assert files, "Missing QML files"
(root / "build").mkdir(exist_ok=True)
result = subprocess.run([host / "usr/bin/lupdate.exe", *files, "-ts", root / "build/check.ts"],
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
print(result.stdout)
if result.returncode or "error:" in result.stdout.lower():
    sys.exit("Qt 4 parser failed")
checker = guides / "skills/bb10-build-deploy/scripts/check-qml-handlers.py"
spec = importlib.util.spec_from_file_location("bb10_handlers", checker)
lint = importlib.util.module_from_spec(spec)
spec.loader.exec_module(lint)
lint.ROOT = str(root)
lint.IMPORTS = (target / "armle-v7/usr/lib/qt4/imports/bb").as_posix()
lint.COMPS, lint.EXPORTS = lint.load_types()
lint.EXTRA["NativeVideoPlayer"] = {"signals": {"positionMsChanged"}, "props": {"positionMs": ""}}
lint.DOCS = {p.stem: lint.Doc(str(p)) for p in files}
lint.main()
