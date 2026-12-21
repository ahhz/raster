# Pronto Raster

Pronto Raster calculates moving-window landscape metrics for categorical
rasters. It accepts NumPy arrays, xarray DataArrays, and GeoTIFF files.
File-backed inputs and GeoTIFF outputs are streamed; NumPy and xarray outputs
materialize the result in memory. Patch metrics label the whole source domain
and have limits on patch count and the flood-fill queue.

## Installation

```bash
pip install pronto-raster
```

Python 3.12 or newer is required. Wheels are available for Windows x86-64,
Linux x86-64, and macOS ARM64.

## Example

```python
import numpy as np
import pronto_raster as pr

landcover = np.array([[1, 1, 2], [1, 2, 2], [2, 2, 1]], dtype=np.int32)
diversity = pr.moving_window(landcover, pr.Square(3), pr.ShannonDiversity())
```

Use `Square(width)` or `Circle(radius)` for the window. Supported metrics are
Shannon diversity (`"shdi"`), interspersion (`"intersp"`), and mean patch size
(`"area_mn"` or `"area_am"`). Window and patch-size units are pixels.

For file-backed processing, pass a GeoTIFF path. Set `output="geotiff"` and
`out_path` to write the result; GeoTIFF output requires spatial metadata from
the input or a same-sized georeferenced `model`. The default output is a NumPy
array, or an xarray DataArray for an xarray input. `source_bounds`,
`target_bounds`, and `edge_mode` control the input domain and edge handling.

See the [repository](https://github.com/ahhz/raster) for documentation and
examples. Contagion and map-unit windows are not currently implemented.
