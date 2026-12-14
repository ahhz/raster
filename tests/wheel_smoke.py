import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

os.environ.pop("PROJ_DATA", None)
os.environ.pop("PROJ_LIB", None)
os.environ["PROJ_NETWORK"] = "OFF"

import pronto_raster

proj_data = Path(os.environ["PROJ_DATA"])
assert (proj_data / "proj.db").is_file()
assert os.environ["PROJ_LIB"] == str(proj_data)

with TemporaryDirectory() as directory:
    temporary = Path(directory)
    pronto_raster._pronto_core._verify_runtime(
        str(temporary / "smoke.tif"), str(proj_data / "proj.db")
    )

    override = temporary / "custom proj"
    override.mkdir()
    shutil.copyfile(proj_data / "proj.db", override / "proj.db")
    environment = os.environ.copy()
    environment["PROJ_DATA"] = str(override)
    subprocess.run(
        [
            sys.executable,
            "-c",
            "import sys; from pronto_raster import _pronto_core; "
            "_pronto_core._verify_runtime(sys.argv[1], sys.argv[2])",
            str(temporary / "override.tif"),
            str(override / "proj.db"),
        ],
        env=environment,
        check=True,
    )
