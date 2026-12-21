import argparse
from email.parser import BytesParser
import json
from pathlib import Path
import re
from urllib.error import HTTPError
from urllib.request import urlopen
import zipfile


ROOT = Path(__file__).resolve().parents[2]
TAG = re.compile(r"v((?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:(?:a|b|rc)(?:0|[1-9]\d*))?)")


def release_version(tag):
    match = TAG.fullmatch(tag)
    if not match:
        raise ValueError(f"release tag must be a version such as v0.4.2 or v0.5.0rc1: {tag!r}")
    return match.group(1)


def check_native_versions(version):
    numeric = re.match(r"\d+\.\d+\.\d+", version).group()
    manifest = json.loads((ROOT / "vcpkg.json").read_text(encoding="utf-8"))
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"^project\(pronto VERSION ([\d.]+) LANGUAGES CXX\)", cmake, re.MULTILINE)
    if manifest["version"] != numeric or not match or match.group(1) != numeric:
        raise ValueError(f"CMake and vcpkg versions must both be {numeric}")


def check_wheels(directory, version):
    wheels = list(directory.iterdir())
    prefix = f"pronto_raster-{version}-cp312-abi3-"
    platforms = set()
    for wheel in wheels:
        name = wheel.name
        if not wheel.is_file() or not name.startswith(prefix) or not name.endswith(".whl"):
            raise ValueError(f"unexpected release artifact: {name}")
        platform = name[len(prefix):-4]
        if platform == "win_amd64":
            target = "windows"
        elif platform.startswith("manylinux") and platform.endswith("_x86_64"):
            target = "linux"
        elif platform.startswith("macosx_") and platform.endswith("_arm64"):
            target = "macos"
        else:
            raise ValueError(f"unsupported release wheel: {name}")
        if target in platforms:
            raise ValueError(f"multiple wheels for {target}")
        platforms.add(target)
        with zipfile.ZipFile(wheel) as archive:
            metadata = [entry for entry in archive.namelist() if entry.endswith(".dist-info/METADATA")]
            if len(metadata) != 1:
                raise ValueError(f"expected one METADATA file in {name}")
            parsed = BytesParser().parsebytes(archive.read(metadata[0]))
            if parsed["Name"] != "pronto-raster" or parsed["Version"] != version:
                raise ValueError(f"package metadata does not match release in {name}")
    if platforms != {"windows", "linux", "macos"}:
        raise ValueError(f"expected one wheel for each platform, found {sorted(platforms)}")


def check_unpublished(version):
    try:
        with urlopen(f"https://pypi.org/pypi/pronto-raster/{version}/json", timeout=30):
            raise ValueError(f"PyPI already contains version {version}")
    except HTTPError as error:
        if error.code != 404:
            raise


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("tag")
    parser.add_argument("--version")
    parser.add_argument("--wheels", type=Path)
    parser.add_argument("--check-pypi", action="store_true")
    args = parser.parse_args()
    version = release_version(args.tag)
    if args.version is not None and args.version != version:
        raise ValueError(f"derived version {args.version!r} does not match tag {args.tag!r}")
    check_native_versions(version)
    if args.wheels is not None:
        check_wheels(args.wheels, version)
    if args.check_pypi:
        check_unpublished(version)
    print(f"Verified release {args.tag}")


if __name__ == "__main__":
    main()
