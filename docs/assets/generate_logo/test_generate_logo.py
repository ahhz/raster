import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import matplotlib.pyplot as plt
from matplotlib.path import Path as PolygonPath
import numpy as np
import pytest
from PIL import Image

import generate_logo as logo


@pytest.mark.parametrize(
    ("azimuth", "x_face", "y_face"),
    [(-135, "left", "right"), (-45, "right", "left"),
     (45, "left", "right"), (135, "right", "left")],
)
def test_visible_sides_and_colours_in_each_quadrant(azimuth, x_face, y_face):
    cfg = logo.LogoConfig(rows=1, columns=1, observer_azimuth=azimuth)
    fig, ax = plt.subplots()
    try:
        logo.draw_slab(ax, cfg, 0, ["#ed1c24"])
        observer, *_ = logo.camera_basis(cfg)
        x = 0.5 if observer[0] > 0 else -0.5
        y = 0.5 if observer[1] > 0 else -0.5
        world_faces = (
            ([[x, -0.5, 0], [x, 0.5, 0], [x, 0.5, -0.2], [x, -0.5, -0.2]], x_face),
            ([[-0.5, y, 0], [0.5, y, 0], [0.5, y, -0.2], [-0.5, y, -0.2]], y_face),
        )
        for points, side in world_faces:
            expected, _ = logo.project_points(np.array(points), cfg)
            matches = [
                patch for patch in ax.patches
                if all(any(np.allclose(vertex, candidate) for candidate in patch.get_xy()[:-1])
                       for vertex in expected)
            ]
            assert len(matches) == 1
            assert matches[0].get_facecolor()[:3] == pytest.approx(
                logo.side_colour("#ED1C24", side, cfg)
            )
    finally:
        plt.close(fig)


def test_horizontal_wordmark_fits_figure():
    fig = logo.make_figure(logo.LogoConfig(wordmark_layout="horizontal"))
    try:
        fig.canvas.draw()
        renderer = fig.canvas.get_renderer()
        for text in fig.texts:
            assert text.get_fontsize() == pytest.approx(logo.LogoConfig().wordmark_size * 2)
            bounds = text.get_window_extent(renderer)
            assert bounds.x0 >= fig.bbox.x0
            assert bounds.x1 <= fig.bbox.x1 + 1e-8
    finally:
        plt.close(fig)


def test_missing_wordmark_font_is_reported():
    with pytest.warns(UserWarning, match="Missing Logo Test Font"):
        with pytest.raises(ValueError, match="font"):
            logo.make_figure(logo.LogoConfig(wordmark_font="Missing Logo Test Font"))


def test_missing_bold_face_emits_warning(monkeypatch):
    properties = logo.font_manager.FontProperties(family="DejaVu Sans", weight="normal")
    regular = logo.font_manager.findfont(properties, fallback_to_default=False)
    monkeypatch.setattr(logo.font_manager, "findfont", lambda *args, **kwargs: regular)
    with pytest.warns(UserWarning, match="weight 'bold' is unavailable"):
        logo.check_wordmark_fonts(logo.LogoConfig(wordmark_font="DejaVu Sans"))


def test_wordmark_exports_inter_regular_and_bold(tmp_path, monkeypatch):
    monkeypatch.setattr(logo.shutil, "which", lambda _: None)
    for path in logo.export_logo_variants(tmp_path, ("vertical", "horizontal")):
        svg = path.read_text(encoding="utf-8")
        assert "Inter28pt-Regular-" in svg
        assert "Inter28pt-Bold-" in svg


@pytest.mark.parametrize("elevation", [18, 60, 85])
@pytest.mark.parametrize("azimuth", [-135, -45, 45, 135])
def test_upper_slab_covers_lower_slab(elevation, azimuth):
    fig = logo.make_figure(logo.LogoConfig(
        observer_elevation=elevation, observer_azimuth=azimuth, wordmark_layout="none",
    ))
    try:
        ax = fig.axes[0]
        lower, upper = ax.patches[:15], ax.patches[15:]
        overlap = next(
            patch.get_xy()[:-1].mean(axis=0)
            for patch in upper
            if any(PolygonPath(other.get_xy()).contains_point(patch.get_xy()[:-1].mean(axis=0))
                   for other in lower)
        )
        x, y = ax.transData.transform(overlap)
        fig.canvas.draw()
        row, col = int(fig.bbox.height - y), int(x)
        with_lower = np.asarray(fig.canvas.buffer_rgba())[row, col].copy()
        for patch in lower:
            patch.remove()
        fig.canvas.draw()
        without_lower = np.asarray(fig.canvas.buffer_rgba())[row, col].copy()
        assert with_lower[3] == 255
        np.testing.assert_array_equal(with_lower, without_lower)
    finally:
        plt.close(fig)


@pytest.mark.parametrize("changes", [
    {"tile_size": 0}, {"observer_elevation": 0}, {"observer_elevation": 90},
    {"observer_distance": 0}, {"focal_length": 0},
])
def test_degenerate_configuration_is_rejected(changes):
    with pytest.raises(ValueError, match="nondegenerate"):
        logo.make_figure(logo.LogoConfig(**changes))


def test_current_color_preserves_tile_fills_and_replaces_outlines(tmp_path, monkeypatch):
    monkeypatch.setattr(logo.shutil, "which", lambda _: None)
    paths = logo.export_logo_variants(tmp_path, ("no_text", "currentColor"))
    ns = {"svg": "http://www.w3.org/2000/svg"}
    icon = ET.parse(paths[0]).getroot()
    themed = ET.parse(paths[1]).getroot()
    assert themed.get("viewBox") == icon.get("viewBox")
    assert themed.find(".//svg:clipPath/svg:rect", ns) is not None
    faces = themed.findall(".//svg:path[@clip-path]", ns)
    original_faces = icon.findall(".//svg:path[@clip-path]", ns)
    assert len(faces) == 30
    assert len(original_faces) == len(faces)
    for face, original in zip(faces, original_faces):
        style = dict(item.strip().split(": ", 1) for item in face.get("style").split(";"))
        original_style = dict(item.strip().split(": ", 1) for item in original.get("style").split(";"))
        assert style["fill"] == original_style["fill"]
        assert face.get("d") == original.get("d")
        assert style["stroke"] == "currentColor"
    assert not themed.findall(".//svg:use", ns)


def test_cli_selects_output_directory_and_single_layout(tmp_path):
    script = Path(logo.__file__).resolve()
    subprocess.run(
        [sys.executable, str(script), "--out-dir", str(tmp_path), "--layout", "currentColor"],
        check=True, capture_output=True, text=True,
    )
    assert [path.name for path in tmp_path.glob("*.svg")] == ["pronto_raster_currentColor.svg"]


def test_png_export_fills_height_and_centres_on_transparent_canvas(tmp_path):
    [path] = logo.export_logo_variants(tmp_path, ("png",))
    assert path.name == "pronto_raster_no_text_740w.png"
    with Image.open(path) as image:
        assert image.mode == "RGBA"
        assert image.size == (740, 412)
        bounds = image.getchannel("A").getbbox()
        assert bounds is not None
        left, top, right, bottom = bounds
        assert top == 0 and bottom == 412
        assert abs(left - (740 - right)) <= 1
        assert left > 0
        assert image.getpixel((0, 0))[3] == 0
        assert image.getpixel((739, 411))[3] == 0


def test_cli_can_select_png(tmp_path):
    subprocess.run(
        [sys.executable, str(Path(logo.__file__).resolve()), "--out-dir", str(tmp_path),
         "--layout", "png"],
        check=True, capture_output=True, text=True,
    )
    assert [path.name for path in tmp_path.iterdir()] == ["pronto_raster_no_text_740w.png"]


def test_vertical_png_matches_svg_proportions(tmp_path, monkeypatch):
    monkeypatch.setattr(logo.shutil, "which", lambda _: None)
    svg, png = logo.export_logo_variants(tmp_path, ("vertical", "vertical_png"))
    viewbox = [float(value) for value in ET.parse(svg).getroot().get("viewBox").split()]
    with Image.open(png) as image:
        assert png.name == "pronto_raster_vertical_740w.png"
        assert image.mode == "RGBA"
        assert image.width == 740
        assert image.height == pytest.approx(740 * viewbox[3] / viewbox[2], abs=2)
        assert image.getpixel((0, 0))[3] == 0
        alpha = image.getchannel("A")
        assert alpha.crop((0, 0, image.width, image.height // 2)).getbbox()
        assert alpha.crop((0, image.height * 3 // 4, image.width, image.height)).getbbox()


def test_default_exports_include_png_and_svg_variants(tmp_path, monkeypatch):
    monkeypatch.setattr(logo.shutil, "which", lambda _: None)
    paths = logo.export_logo_variants(tmp_path)
    assert {path.name for path in paths} == {
        "pronto_raster_no_text.svg",
        "pronto_raster_vertical.svg",
        "pronto_raster_horizontal.svg",
        "pronto_raster_currentColor.svg",
        "pronto_raster_no_text_740w.png",
        "pronto_raster_vertical_740w.png",
    }


def test_svgo_must_produce_output(tmp_path, monkeypatch):
    svg = tmp_path / "logo.svg"
    svg.write_text("<svg/>", encoding="utf-8")
    monkeypatch.setattr(
        logo.subprocess, "run",
        lambda *args, **kwargs: subprocess.CompletedProcess(args, 0, "", ""),
    )
    with pytest.raises(RuntimeError, match="did not create"):
        logo.optimise_svg(svg, "svgo")
    assert svg.read_text(encoding="utf-8") == "<svg/>"
