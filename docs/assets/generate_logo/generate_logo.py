"""Generate transparent Pronto Raster SVG and PNG logos.

Run ``python generate_logo.py`` to write all variants to ``svg``. Use
``--out-dir`` to choose a directory and ``--layout`` to select one variant.
Use ``--layout png`` to export only the 740x412 no-text PNG.
Use ``--layout vertical_png`` to export only the 740-pixel-wide logo PNG.
Requires numpy and matplotlib. SVGO is used when available on PATH.
The vertical and horizontal wordmarks require the Inter 28pt font.
Missing font weights emit a warning; a missing font family stops the export.

The currentColor SVG keeps the tile colours and inherits its outline colour.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field, replace
from io import BytesIO
import os
from pathlib import Path
from typing import Sequence
import shutil
import subprocess
import tempfile
import warnings
import xml.etree.ElementTree as ET

import matplotlib as mpl
mpl.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from matplotlib import font_manager
from matplotlib.patches import Polygon

RGB = tuple[float, float, float]
DEFAULT_LAYOUTS = ("no_text", "vertical", "horizontal", "currentColor", "png", "vertical_png")


def hex_to_rgb(value: str) -> RGB:
    value = value.lstrip("#")
    if len(value) != 6:
        raise ValueError(f"Expected #RRGGBB, got {value!r}")
    return tuple(int(value[i:i + 2], 16) / 255 for i in (0, 2, 4))


@dataclass
class LogoConfig:
    width: int = 1000
    height: int = 760
    dpi: int = 160
    rows: int = 3
    columns: int = 3
    tile_size: float = 1.0
    slab_thickness: float = 0.20
    slab_gap: float = 0.80
    observer_azimuth: float = -44.0
    observer_elevation: float = 18.0
    observer_distance: float = 7.50
    focal_length: float = 10.0

    red_top_colour: str = "#ED1C24"
    red_left_colour: str = "#F68B8E"
    red_right_colour: str = "#C74A50"
    blue_top_colour: str = "#00A2E8"
    blue_left_colour: str = "#80D4F7"
    blue_right_colour: str = "#4EA5CE"
    green_top_colour: str = "#22B14C"
    green_left_colour: str = "#9DE07A"
    green_right_colour: str = "#52A66B"
    yellow_top_colour: str = "#FFF200"
    yellow_left_colour: str = "#FFF999"
    yellow_right_colour: str = "#D6C85A"
    white_top_colour: str = "#FFFFFF"
    white_left_colour: str = "#F1F5F9"
    white_right_colour: str = "#CBD5E1"
    edge_colour: str = "#050505"
    edge_width: float = 1.0
    edge_joinstyle: str = "bevel"
    edge_capstyle: str = "butt"
    tile_colours_top: Sequence[str] = field(default_factory=lambda: [
        "#00A2E8", "#FFFFFF", "#FFFFFF",
        "#FFFFFF", "#ED1C24", "#FFF200",
        "#22B14C", "#FFFFFF", "#00A2E8",
    ])
    tile_colours_bottom: Sequence[str] = field(default_factory=lambda: [
        "#FFFFFF", "#FFFFFF", "#22B14C",
        "#00A2E8", "#ED1C24", "#FFFFFF",
        "#FFFFFF", "#22B14C", "#FFF200",
    ])
    wordmark: str = "pronto | raster"
    wordmark_colour: str = "#111111"
    wordmark_font: str = "Inter 28pt"
    wordmark_size: float = 52.0
    wordmark_weight_regular: str = "normal"
    wordmark_weight_bold: str = "bold"
    wordmark_y: float = 0.035
    wordmark_lowering: float = 0.30
    wordmark_spacing: float = 0.0
    wordmark_layout: str = "vertical"
    horizontal_wordmark_x: float = 0.95


def side_colour(colour: str, face: str, cfg: LogoConfig) -> RGB:
    key = colour.lstrip("#").upper()
    palette = {
        cfg.red_top_colour.lstrip("#").upper(): (cfg.red_left_colour, cfg.red_right_colour),
        cfg.blue_top_colour.lstrip("#").upper(): (cfg.blue_left_colour, cfg.blue_right_colour),
        cfg.green_top_colour.lstrip("#").upper(): (cfg.green_left_colour, cfg.green_right_colour),
        cfg.yellow_top_colour.lstrip("#").upper(): (cfg.yellow_left_colour, cfg.yellow_right_colour),
        cfg.white_top_colour.lstrip("#").upper(): (cfg.white_left_colour, cfg.white_right_colour),
    }
    sides = palette.get(key)
    if sides is None:
        return hex_to_rgb(colour)
    return hex_to_rgb(sides[0] if face == "left" else sides[1])


def camera_basis(cfg: LogoConfig):
    az = np.deg2rad(cfg.observer_azimuth)
    el = np.deg2rad(cfg.observer_elevation)
    observer = cfg.observer_distance * np.array([
        np.cos(el) * np.cos(az),
        np.cos(el) * np.sin(az),
        np.sin(el),
    ])
    forward = -observer / np.linalg.norm(observer)
    right = np.cross(forward, np.array([0.0, 0.0, 1.0]))
    right /= np.linalg.norm(right)
    up = np.cross(right, forward)
    return observer, right, up, forward


def project_points(points: np.ndarray, cfg: LogoConfig) -> tuple[np.ndarray, np.ndarray]:
    observer, right, up, forward = camera_basis(cfg)
    relative = np.asarray(points, dtype=float) - observer
    camera_x = relative @ right
    camera_y = relative @ up
    depth = relative @ forward
    if np.any(depth <= 0):
        raise ValueError("The observer is too close or below the slabs.")
    scale = cfg.focal_length / depth
    return np.column_stack((camera_x * scale, camera_y * scale)), depth


def draw_slab(ax, cfg: LogoConfig, z: float, colours: Sequence[str]):
    centre_x = cfg.columns * cfg.tile_size / 2
    centre_y = cfg.rows * cfg.tile_size / 2
    x0, x1 = -centre_x, centre_x
    y0, y1 = -centre_y, centre_y
    z0 = z - cfg.slab_thickness
    faces = []

    def add_face(world_polygon, face_colour):
        projected, depths = project_points(np.asarray(world_polygon, dtype=float), cfg)
        faces.append((float(np.mean(depths)), projected, face_colour))

    for row in range(cfg.rows):
        for col in range(cfg.columns):
            x = col * cfg.tile_size - centre_x
            y = (cfg.rows - 1 - row) * cfg.tile_size - centre_y
            add_face([
                [x, y, z], [x + cfg.tile_size, y, z],
                [x + cfg.tile_size, y + cfg.tile_size, z],
                [x, y + cfg.tile_size, z],
            ], hex_to_rgb(colours[row * cfg.columns + col]))

    observer, _, _, _ = camera_basis(cfg)
    y_side = "left" if observer[0] * observer[1] < 0 else "right"
    x_side = "right" if y_side == "left" else "left"
    if observer[1] <= 0:
        for col in range(cfg.columns):
            xa = x0 + col * cfg.tile_size
            xb = xa + cfg.tile_size
            colour = colours[(cfg.rows - 1) * cfg.columns + col]
            add_face(
                [[xa, y0, z], [xb, y0, z], [xb, y0, z0], [xa, y0, z0]],
                side_colour(colour, y_side, cfg),
            )
    else:
        for col in range(cfg.columns):
            xa = x0 + col * cfg.tile_size
            xb = xa + cfg.tile_size
            add_face(
                [[xb, y1, z], [xa, y1, z], [xa, y1, z0], [xb, y1, z0]],
                side_colour(colours[col], y_side, cfg),
            )

    if observer[0] <= 0:
        for row in range(cfg.rows):
            ya = y0 + row * cfg.tile_size
            yb = ya + cfg.tile_size
            colour = colours[(cfg.rows - 1 - row) * cfg.columns]
            add_face(
                [[x0, yb, z], [x0, ya, z], [x0, ya, z0], [x0, yb, z0]],
                side_colour(colour, x_side, cfg),
            )
    else:
        for row in range(cfg.rows):
            ya = y0 + row * cfg.tile_size
            yb = ya + cfg.tile_size
            colour = colours[(cfg.rows - 1 - row) * cfg.columns + cfg.columns - 1]
            add_face(
                [[x1, ya, z], [x1, yb, z], [x1, yb, z0], [x1, ya, z0]],
                side_colour(colour, x_side, cfg),
            )

    for _, polygon, face_colour in sorted(faces, key=lambda item: item[0], reverse=True):
        ax.add_patch(Polygon(
            polygon, closed=True, facecolor=face_colour,
            edgecolor=cfg.edge_colour, linewidth=cfg.edge_width,
            joinstyle=cfg.edge_joinstyle, capstyle=cfg.edge_capstyle,
        ))


def check_wordmark_fonts(cfg: LogoConfig) -> None:
    if cfg.wordmark_font == "Inter 28pt" and os.environ.get("LOCALAPPDATA"):
        font_dir = Path(os.environ["LOCALAPPDATA"]) / "Microsoft" / "Windows" / "Fonts"
        for name in ("Inter_28pt-Regular.ttf", "Inter_28pt-Bold.ttf"):
            font_path = font_dir / name
            if font_path.is_file():
                font_manager.fontManager.addfont(font_path)

    for weight in (cfg.wordmark_weight_regular, cfg.wordmark_weight_bold):
        properties = font_manager.FontProperties(family=cfg.wordmark_font, weight=weight)
        try:
            path = font_manager.findfont(properties, fallback_to_default=False)
        except ValueError:
            warnings.warn(f"Font family {cfg.wordmark_font!r} is unavailable.", stacklevel=2)
            raise
        selected = font_manager.ttfFontProperty(font_manager.get_font(path))
        requested_weight = font_manager.weight_dict.get(weight, weight)
        selected_weight = font_manager.weight_dict.get(selected.weight, selected.weight)
        if selected_weight != requested_weight:
            warnings.warn(
                f"Font {cfg.wordmark_font!r} weight {weight!r} is unavailable; "
                f"using {Path(path).name} (weight {selected_weight}).",
                stacklevel=2,
            )


def make_figure(cfg: LogoConfig):
    n = cfg.rows * cfg.columns
    if len(cfg.tile_colours_top) != n or len(cfg.tile_colours_bottom) != n:
        raise ValueError("Each colour list must contain rows * columns colours")
    if (cfg.rows <= 0 or cfg.columns <= 0 or cfg.tile_size <= 0
            or cfg.slab_thickness <= 0 or cfg.slab_gap < 0
            or cfg.width <= 0 or cfg.height <= 0 or cfg.dpi <= 0
            or cfg.observer_distance <= 0 or cfg.focal_length <= 0
            or not 0 < cfg.observer_elevation < 90):
        raise ValueError("Logo dimensions and camera settings must describe a nondegenerate view from above")
    if cfg.wordmark and cfg.wordmark_layout != "none":
        check_wordmark_fonts(cfg)

    slab_separation = cfg.slab_gap + cfg.slab_thickness
    bottom_z = -slab_separation / 2
    top_z = slab_separation / 2

    fig = plt.figure(figsize=(cfg.width / cfg.dpi, cfg.height / cfg.dpi), dpi=cfg.dpi)
    fig.patch.set_facecolor("none")
    ax = fig.add_axes([0, 0, 1, 1])
    ax.set_facecolor("none")
    ax.set_aspect("equal")
    ax.axis("off")

    draw_slab(ax, cfg, bottom_z, cfg.tile_colours_bottom)
    draw_slab(ax, cfg, top_z, cfg.tile_colours_top)

    width = cfg.columns * cfg.tile_size
    depth = cfg.rows * cfg.tile_size
    bounds = np.array([
        [x, y, z]
        for z in (bottom_z - cfg.slab_thickness, top_z)
        for x in (-width / 2, width / 2)
        for y in (-depth / 2, depth / 2)
    ])
    projected, _ = project_points(bounds, cfg)
    xmin, ymin = projected.min(axis=0)
    xmax, ymax = projected.max(axis=0)
    ax.set_xlim(xmin - 0.08 * (xmax - xmin), xmax + 0.08 * (xmax - xmin))
    ax.set_ylim(ymin - 0.10 * (ymax - ymin), ymax + 0.10 * (ymax - ymin))

    if cfg.wordmark and cfg.wordmark_layout != "none":
        regular_text, separator, bold_text = "pronto", " | ", "raster"
        if "|" in cfg.wordmark:
            left, right = cfg.wordmark.split("|", 1)
            regular_text, bold_text = left.rstrip(), right.strip()
        else:
            regular_text, separator, bold_text = cfg.wordmark, "", ""
        wordmark_size = cfg.wordmark_size * 2 if cfg.wordmark_layout == "horizontal" else cfg.wordmark_size
        common = dict(
            color=cfg.wordmark_colour, fontsize=wordmark_size,
            fontfamily=cfg.wordmark_font, transform=fig.transFigure,
            va="bottom", clip_on=False,
        )
        if cfg.wordmark_layout == "horizontal":
            y = 0.50 - cfg.wordmark_lowering / max(1.0, ymax - ymin)
        else:
            y = cfg.wordmark_y - cfg.wordmark_lowering / (ymax - ymin)
        artists = (
            fig.text(0, y, regular_text, fontweight=cfg.wordmark_weight_regular, **common),
            fig.text(0, y, separator, fontweight=cfg.wordmark_weight_regular, **common),
            fig.text(0, y, bold_text, fontweight=cfg.wordmark_weight_bold, **common),
        )
        fig.canvas.draw()
        renderer = fig.canvas.get_renderer()
        widths = [artist.get_window_extent(renderer).width for artist in artists]
        spacing_px = cfg.wordmark_spacing * fig.dpi / 72.0
        fig_width_px = fig.get_figwidth() * fig.dpi
        if cfg.wordmark_layout == "horizontal":
            x = cfg.horizontal_wordmark_x * fig_width_px
            required_width = x + sum(widths) + 2 * spacing_px
            if required_width > fig_width_px:
                ax.set_position([0, 0, fig_width_px / required_width, 1])
                fig.set_size_inches(required_width / fig.dpi, fig.get_figheight())
                fig_width_px = required_width
        else:
            x = (fig_width_px - sum(widths) - 2 * spacing_px) / 2.0
        for artist, item_width in zip(artists, widths):
            artist.set_position((x / fig_width_px, y))
            x += item_width + spacing_px
    return fig


def optimise_svg(path: Path, executable: str) -> None:
    with tempfile.TemporaryDirectory(prefix="svgo-", dir=path.parent) as temp_dir:
        optimised = Path(temp_dir) / path.name
        result = subprocess.run(
            [executable, str(path), "--output", str(optimised), "--pretty", "--multipass"],
            capture_output=True, text=True,
        )
        if result.returncode != 0:
            raise RuntimeError(f"svgo failed: {result.stderr.strip()}")
        if not optimised.is_file():
            raise RuntimeError(f"svgo did not create its output: {optimised}")
        optimised.replace(path)


def make_current_color_svg(path: Path, face_count: int) -> None:
    svg_namespace = "http://www.w3.org/2000/svg"
    ET.register_namespace("", svg_namespace)
    tree = ET.parse(path)
    paths = tree.findall(f".//{{{svg_namespace}}}path[@clip-path]")
    if len(paths) != face_count:
        raise RuntimeError("Unexpected SVG artwork; cannot create currentColor logo")
    for element in paths:
        style = dict(
            item.split(":", 1) for item in element.get("style", "").split(";") if ":" in item
        )
        style = {key.strip(): value.strip() for key, value in style.items()}
        if "stroke" not in style and "stroke" not in element.attrib:
            raise RuntimeError("Unexpected SVG artwork; tile outline is missing")
        style["stroke"] = "currentColor"
        element.set("style", "; ".join(f"{key}: {value}" for key, value in style.items()))
        element.attrib.pop("stroke", None)
    tree.write(path, encoding="utf-8", xml_declaration=True)


def export_no_text_png(path: Path, cfg: LogoConfig) -> None:
    from PIL import Image

    fig = make_figure(replace(cfg, wordmark_layout="none"))
    try:
        fig.canvas.draw()
        image = Image.fromarray(np.asarray(fig.canvas.buffer_rgba()))
        bounds = image.getchannel("A").getbbox()
        if bounds is None:
            raise RuntimeError("Cannot export an empty logo")
        image = image.crop(bounds)
        width = round(image.width * 412 / image.height)
        if width > 740:
            raise ValueError("The logo is too wide to fit a 740x412 canvas at full height")
        image = image.resize((width, 412), Image.Resampling.LANCZOS)
        canvas = Image.new("RGBA", (740, 412), (0, 0, 0, 0))
        canvas.paste(image, ((740 - width) // 2, 0))
        canvas.save(path)
    finally:
        plt.close(fig)


def export_vertical_png(path: Path, cfg: LogoConfig) -> None:
    from PIL import Image

    fig = make_figure(replace(cfg, wordmark_layout="vertical"))
    try:
        with BytesIO() as buffer:
            fig.savefig(buffer, format="png", facecolor="none", transparent=True,
                        bbox_inches="tight", pad_inches=0)
            buffer.seek(0)
            with Image.open(buffer) as image:
                height = round(image.height * 740 / image.width)
                image.resize((740, height), Image.Resampling.LANCZOS).save(path)
    finally:
        plt.close(fig)


def export_logo_variants(
    output_dir: Path = Path("svg"),
    layouts: Sequence[str] = DEFAULT_LAYOUTS,
) -> list[Path]:
    output_dir.mkdir(parents=True, exist_ok=True)
    cfg = LogoConfig()
    valid_layouts = set(DEFAULT_LAYOUTS)
    if any(layout not in valid_layouts for layout in layouts):
        raise ValueError(f"Layouts must be chosen from {sorted(valid_layouts)}")
    svgo = shutil.which("svgo")
    if svgo is None and any(layout not in ("png", "vertical_png") for layout in layouts):
        print("SVGO not found; exporting unoptimised SVGs.")
    outputs = []
    with mpl.rc_context({"svg.fonttype": "path"}):
        for name in layouts:
            if name == "png":
                path = output_dir / "pronto_raster_no_text_740w.png"
                export_no_text_png(path, cfg)
                outputs.append(path)
                continue
            if name == "vertical_png":
                path = output_dir / "pronto_raster_vertical_740w.png"
                export_vertical_png(path, cfg)
                outputs.append(path)
                continue
            layout = "none" if name in ("no_text", "currentColor") else name
            path = output_dir / f"pronto_raster_{name}.svg"
            fig = make_figure(replace(cfg, wordmark_layout=layout))
            try:
                face_count = len(fig.axes[0].patches)
                fig.savefig(path, format="svg", facecolor="none", transparent=True,
                            bbox_inches="tight", pad_inches=0)
            finally:
                plt.close(fig)
            if name == "currentColor":
                make_current_color_svg(path, face_count)
            if svgo:
                optimise_svg(path, svgo)
            outputs.append(path)
    return outputs


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, default=Path("svg"))
    parser.add_argument(
        "--layout", choices=("all", *DEFAULT_LAYOUTS),
        default="all",
    )
    args = parser.parse_args()
    layouts = DEFAULT_LAYOUTS if args.layout == "all" else (args.layout,)
    for output in export_logo_variants(args.out_dir, layouts):
        print(output)
