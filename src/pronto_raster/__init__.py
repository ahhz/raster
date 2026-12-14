import os
from pathlib import Path

_package_dirs = [Path(__file__).parent, *(Path(path) for path in __path__)]
_proj_data = next(
    (
        package_dir / "share" / "proj"
        for package_dir in _package_dirs
        if (package_dir / "share" / "proj" / "proj.db").is_file()
    ),
    None,
)
if _proj_data is None:
    raise FileNotFoundError("Could not find the bundled PROJ database (proj.db).")

os.environ.setdefault("PROJ_DATA", str(_proj_data))
os.environ.setdefault("PROJ_LIB", str(_proj_data))

from . import _pronto_core

__all__ = ["_pronto_core"]
