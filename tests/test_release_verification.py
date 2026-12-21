import importlib.util
from pathlib import Path
from urllib.error import HTTPError
import zipfile

import pytest


_script = Path(__file__).resolve().parents[1] / ".github" / "scripts" / "verify_release.py"
_spec = importlib.util.spec_from_file_location("verify_release", _script)
assert _spec is not None and _spec.loader is not None
verify_release = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(verify_release)


def _wheel(directory, platform, version="0.4.2", metadata_version=None):
    path = directory / f"pronto_raster-{version}-cp312-abi3-{platform}.whl"
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr(
            "pronto_raster-0.4.2.dist-info/METADATA",
            f"Name: pronto-raster\nVersion: {metadata_version or version}\n",
        )


def test_release_tags_and_native_versions(tmp_path, monkeypatch):
    assert verify_release.release_version("v0.4.2") == "0.4.2"
    assert verify_release.release_version("v0.5.0rc1") == "0.5.0rc1"
    for tag in ("0.4.2", "v01.4.2", "v0.4.2+local", "v0.4"):
        with pytest.raises(ValueError):
            verify_release.release_version(tag)
    (tmp_path / "vcpkg.json").write_text('{"version": "0.4.2"}', encoding="utf-8")
    (tmp_path / "CMakeLists.txt").write_text(
        "project(pronto VERSION 0.4.2 LANGUAGES CXX)\n", encoding="utf-8"
    )
    monkeypatch.setattr(verify_release, "ROOT", tmp_path)
    verify_release.check_native_versions("0.4.2")
    with pytest.raises(ValueError, match="CMake and vcpkg"):
        verify_release.check_native_versions("0.5.0")


def test_release_wheels_require_all_platforms_and_matching_metadata(tmp_path):
    _wheel(tmp_path, "win_amd64")
    _wheel(tmp_path, "manylinux_2_28_x86_64")
    with pytest.raises(ValueError, match="each platform"):
        verify_release.check_wheels(tmp_path, "0.4.2")
    _wheel(tmp_path, "macosx_11_0_arm64")
    verify_release.check_wheels(tmp_path, "0.4.2")
    _wheel(tmp_path, "win_amd64", metadata_version="0.4.1")
    with pytest.raises(ValueError, match="metadata"):
        verify_release.check_wheels(tmp_path, "0.4.2")


def test_pypi_preflight_rejects_existing_versions_and_surfaces_errors(monkeypatch):
    def missing(url, timeout):
        raise HTTPError(url, 404, "Not Found", None, None)

    monkeypatch.setattr(verify_release, "urlopen", missing)
    verify_release.check_unpublished("0.4.2")

    def unavailable(url, timeout):
        raise HTTPError(url, 503, "Unavailable", None, None)

    monkeypatch.setattr(verify_release, "urlopen", unavailable)
    with pytest.raises(HTTPError, match="503"):
        verify_release.check_unpublished("0.4.2")

    class Existing:
        def __enter__(self):
            return self

        def __exit__(self, *args):
            return False

    monkeypatch.setattr(verify_release, "urlopen", lambda url, timeout: Existing())
    with pytest.raises(ValueError, match="already contains"):
        verify_release.check_unpublished("0.4.2")
