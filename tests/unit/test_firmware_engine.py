import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "firmware" / "components" / "nedorachio"
CPP = ROOT / "tests" / "cpp"


def test_firmware_engine(tmp_path):
    compiler = shutil.which("c++")
    if compiler is None:
        pytest.skip("no C++ compiler")
    exe = tmp_path / "engine_test"
    subprocess.run(
        [compiler, "-std=c++17", f"-I{CPP / 'stubs'}", f"-I{SRC}", str(CPP / "test_engine.cpp"),
         str(SRC / "engine.cpp"), str(SRC / "schedule.cpp"), str(SRC / "gates.cpp"), "-o", str(exe)],
        check=True,
    )
    result = subprocess.run([str(exe)], capture_output=True, text=True)
    assert result.returncode == 0, result.stdout
