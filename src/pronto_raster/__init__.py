import os
from pathlib import Path
from dataclasses import dataclass
import math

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

if os.name == "nt":
    for package_dir in _package_dirs:
        repository_root = package_dir.parent.parent if package_dir.name == "pronto_raster" else package_dir
        if repository_root.is_dir():
            for dll_dir in repository_root.glob(".skbuild/*/vcpkg_installed/x64-windows/bin"):
                if dll_dir.is_dir():
                    os.add_dll_directory(str(dll_dir))
                    os.environ["PATH"] = str(dll_dir) + os.pathsep + os.environ.get("PATH", "")

from . import _pronto_core

if os.environ["PROJ_DATA"]:
    _pronto_core._configure_proj_data(os.environ["PROJ_DATA"].split(os.pathsep))


@dataclass(frozen=True)
class Square:
    width: float
    unit: str = "pixels"

    def __post_init__(self):
        if self.width <= 0:
            raise ValueError("Square.width must be positive")
        if self.unit != "pixels":
            raise ValueError("only pixel units are currently supported")


@dataclass(frozen=True)
class Circle:
    radius: float
    unit: str = "pixels"

    def __post_init__(self):
        if self.radius <= 0:
            raise ValueError("Circle.radius must be positive")
        if self.unit != "pixels":
            raise ValueError("only pixel units are currently supported")


@dataclass(frozen=True)
class ShannonDiversity:
    name: str = "shdi"


@dataclass(frozen=True)
class Interspersion:
    name: str = "intersp"


@dataclass(frozen=True)
class Contagion:
    name: str = "contag"


@dataclass(frozen=True)
class MeanPatchSize:
    weighted: str = "patch"
    connectivity: int = 4
    unit: str = "pixels"
    name: str | None = None

    def __post_init__(self):
        if self.weighted not in ("patch", "area"):
            raise ValueError("weighted must be 'patch' or 'area'")
        if self.connectivity not in (4, 8):
            raise ValueError("connectivity must be 4 or 8")
        if self.unit != "pixels":
            raise ValueError("only pixel units are currently supported")
        if self.name is not None and not isinstance(self.name, str):
            raise ValueError("name must be a string or None")

    @property
    def metric_name(self) -> str:
        if self.name:
            return self.name
        return "area_am" if self.weighted == "area" else "area_mn"


def _coerce_metric(metric):
    if isinstance(metric, (ShannonDiversity, Interspersion, Contagion, MeanPatchSize)):
        return metric
    if isinstance(metric, str):
        shorthand = {
            "shdi": ShannonDiversity(),
            "intersp": Interspersion(),
            "contag": Contagion(),
            "area_mn": MeanPatchSize(weighted="patch"),
            "area_am": MeanPatchSize(weighted="area"),
        }
        try:
            return shorthand[metric.lower()]
        except KeyError as exc:
            raise ValueError(f"unknown metric shorthand: {metric}") from exc
    raise TypeError("metric must be a metric object or supported string shorthand")


def _metric_native_name(metric) -> str:
    if isinstance(metric, ShannonDiversity):
        return "shdi"
    if isinstance(metric, Interspersion):
        return "intersp"
    if isinstance(metric, Contagion):
        raise NotImplementedError("Contagion is not implemented by the current C++ indicators")
    if isinstance(metric, MeanPatchSize):
        return "area_am" if metric.weighted == "area" else "area_mn"
    raise TypeError("unsupported metric")


def _metric_output_name(metric) -> str:
    if isinstance(metric, ShannonDiversity):
        return metric.name
    if isinstance(metric, Interspersion):
        return metric.name
    if isinstance(metric, Contagion):
        return metric.name
    if isinstance(metric, MeanPatchSize):
        return metric.metric_name
    raise TypeError("unsupported metric")


def _window_radius_pixels(window, geotransform=None) -> float:
    if isinstance(window, Square):
        return (window.width - 1.0) / 2.0
    if isinstance(window, Circle):
        return window.radius
    raise TypeError("window must be Square or Circle")


def _pixel_area_scale(metric, geotransform=None) -> float:
    return 1.0


def _bounds_as_pixels(bounds, geotransform, rows, cols):
    if bounds is None:
        return []
    if isinstance(bounds, str):
        raise ValueError("target_bounds='valid' must be resolved before the native call")
    values = tuple(bounds)
    if len(values) != 4:
        raise ValueError("bounds must contain (xmin, ymin, xmax, ymax)")
    if geotransform is None:
        xmin, ymin, xmax, ymax = values
        return [
            max(0, int(math.floor(ymin))),
            max(0, int(math.floor(xmin))),
            min(rows, int(math.ceil(ymax))),
            min(cols, int(math.ceil(xmax))),
        ]
    origin_x = geotransform[0]
    pixel_width = geotransform[1]
    origin_y = geotransform[3]
    pixel_height = geotransform[5]
    xmin, ymin, xmax, ymax = values
    col0 = int(math.floor((xmin - origin_x) / pixel_width))
    col1 = int(math.ceil((xmax - origin_x) / pixel_width))
    row0 = int(math.floor((ymax - origin_y) / pixel_height))
    row1 = int(math.ceil((ymin - origin_y) / pixel_height))
    return [
        max(0, min(rows, row0)),
        max(0, min(cols, col0)),
        max(0, min(rows, row1)),
        max(0, min(cols, col1)),
    ]


def moving_window(
    raster,
    window,
    metric,
    *,
    source_bounds=None,
    target_bounds=None,
    edge_mode="partial",
    out_path=None,
):
    if edge_mode not in ("strict", "partial"):
        raise ValueError("edge_mode must be 'strict' or 'partial'")
    if isinstance(raster, (str, Path)):
        return _moving_window_file(
            raster,
            window,
            metric,
            source_bounds=source_bounds,
            target_bounds=target_bounds,
            edge_mode=edge_mode,
            out_path=out_path,
        )

    try:
        import numpy as np
    except ImportError as exc:
        raise ImportError("NumPy is required for in-memory moving-window analysis") from exc

    geotransform = None
    nodata = None
    xarray_dims = None
    xarray_coords = None
    xarray_name = None

    if raster.__class__.__module__.startswith("xarray"):
        geotransform = raster.attrs.get("geo_transform")
        nodata = raster.attrs.get("nodata")
        if nodata is None:
            nodata = raster.attrs.get("_FillValue")
        xarray_dims = raster.dims
        xarray_coords = raster.coords
        xarray_name = raster.name
        values = np.asarray(raster.values)
    else:
        values = np.asarray(raster)

    if values.ndim != 2:
        raise ValueError("raster must be a two-dimensional array")
    if not np.issubdtype(values.dtype, np.number) and values.dtype != np.bool_:
        raise TypeError("raster dtype must be numeric")

    rows, cols = values.shape
    if geotransform is None:
        geotransform = raster.attrs.get("transform") if hasattr(raster, "attrs") else None
        if geotransform is not None:
            try:
                geotransform = tuple(float(v) for v in geotransform)
            except (TypeError, ValueError):
                geotransform = None
    if target_bounds == "valid":
        if source_bounds is None:
            raise ValueError("target_bounds='valid' requires source_bounds")
        source_pixels = _bounds_as_pixels(source_bounds, geotransform, rows, cols)
        radius = max(0, int(math.floor(_window_radius_pixels(window, geotransform))))
        target_bounds = [
            source_pixels[0] + radius,
            source_pixels[1] + radius,
            source_pixels[2] - radius,
            source_pixels[3] - radius,
        ]
        target_bounds_were_pixels = True
    else:
        target_bounds_were_pixels = False

    metric = _coerce_metric(metric)
    native_metric = _metric_native_name(metric)
    radius = _window_radius_pixels(window, geotransform)
    shape_name = "circle" if isinstance(window, Circle) else "square"
    if shape_name == "square":
        native_radius = max(0.0, (window.width if window.unit == "pixels" else
                                  window.width / abs(float(geotransform[1]))) - 1.0) / 2.0
    else:
        native_radius = radius
    connectivity = metric.connectivity if isinstance(metric, MeanPatchSize) else 4
    area_scale = _pixel_area_scale(metric, geotransform)
    source_pixels = _bounds_as_pixels(source_bounds, geotransform, rows, cols) if source_bounds is not None else []
    if target_bounds is None:
        target_pixels = []
    elif target_bounds_were_pixels:
        target_pixels = [
            max(0, int(target_bounds[1])),
            max(0, int(target_bounds[0])),
            min(rows, int(target_bounds[3])),
            min(cols, int(target_bounds[2])),
        ]
    else:
        target_pixels = _bounds_as_pixels(target_bounds, geotransform, rows, cols)

    values = np.ascontiguousarray(values, dtype=np.float64)
    if np.issubdtype(values.dtype, np.floating) and nodata is None:
        nan_mask = np.isnan(values)
        if np.any(nan_mask):
            nodata = float("nan")
    native_nodata = None if nodata is None else float(nodata)

    output = _pronto_core._moving_window_array(
        values,
        native_metric,
        shape_name,
        native_radius,
        connectivity,
        edge_mode,
        source_pixels,
        target_pixels,
        native_nodata,
        area_scale,
    )

    if out_path is not None:
        raise NotImplementedError("File output for in-memory rasters is not implemented yet")

    if xarray_dims is not None:
        try:
            import xarray as xr
            return xr.DataArray(
                output,
                dims=xarray_dims,
                coords=xarray_coords,
                name=_metric_output_name(metric),
                attrs=dict(raster.attrs),
            )
        except ImportError:
            pass

    return output


def _moving_window_file(raster, window, metric, *, source_bounds,
                        target_bounds, edge_mode, out_path):
    if window.unit == "map":
        raise NotImplementedError("Map-unit windows for file rasters require geotransform metadata")
    metric = _coerce_metric(metric)
    native_metric = _metric_native_name(metric)
    shape_name = "circle" if isinstance(window, Circle) else "square"
    window_size = (
        float(window.radius)
        if isinstance(window, Circle)
        else max(0.0, (float(window.width) - 1.0) / 2.0)
    )
    connectivity = metric.connectivity if isinstance(metric, MeanPatchSize) else 4
    area_scale = 1.0
    source_vector = list(source_bounds) if source_bounds is not None and target_bounds != "valid" else []
    target_vector = list(target_bounds) if target_bounds is not None and target_bounds != "valid" else []
    if target_bounds == "valid":
        if source_bounds is None:
            raise ValueError("target_bounds='valid' requires source_bounds")
        xmin, ymin, xmax, ymax = source_bounds
        radius_map = window_size
        target_vector = [xmin + radius_map, ymin + radius_map,
                         xmax - radius_map, ymax - radius_map]
    result = _pronto_core._moving_window_file(
        str(raster),
        "" if out_path is None else str(out_path),
        native_metric,
        shape_name,
        window_size,
        connectivity,
        edge_mode,
        source_vector,
        target_vector,
        None,
        area_scale,
    )
    return result


__all__ = [
    "_pronto_core",
    "Square",
    "Circle",
    "ShannonDiversity",
    "Interspersion",
    "Contagion",
    "MeanPatchSize",
    "moving_window",
]
