# Pronto Raster library
 <table style="width:100%">
  <tr>
    <td><img src="https://github.com/ahhz/raster/blob/master/docs/assets/pronto_raster_vertical.svg" width="600"> </td>
    <td>The Pronto Raster Library is a C++ library to work with raster data. The core idea of the library is to make raster data accessible following the Range concept, making it possible to work with them using standard and modern C++ idioms. The library makes it straightforward to implement Map Algebra operations, including Moving Window analysis. The library also offers Python bindings for  moving windows based landscape metrics. 
  </tr>
</table> 

The library requires the following:
- C++20 (especially for the Range and Iterator libraries)
- GDAL (for accessing GIS raster data)

## C++ iterator over buffered raster data

The pinnacle class in the library is the buffered_raster_view. This class implements the Raster concept so it has standard and a function to access sub-rasters. This class can give access to a file on disk (through GDAL under the hood) but also works as type erasing wrapper around (lazilly computed) results from raster operations. has iterator and 
Buffered views default to read-only, multi-pass iteration. Constructor tags
select access and iteration while deducing the pixel type:

## Moving windows based landscape metrics

Moving windows based landscape metrics were the motivating use case for this library. Metrics are calculated using a dynamic updating procedure. As the window moves over the map, incoming pixels, edges and patches are accounted for whilst outgoing elements are discounted. 

This approach makes the methods much more performant than existing approaches (e.g. moving window analysis in FRAGSTATS or the landscapemetrics R library). These existing approaches recalculate the landscape metric for every window, leading to a typical complexity of O(MN) where M is the number of pixels in the raster layers and N is the number of pixels in the window. 

The complexity in Pronto Raster is O(M) for square windows, and O(M sqrt(N)) for circular windows. 

Currently only the following metrics are implemented, more to follow soon:
* Mean patch size (a patch based metric)
* Interspersion  (an edge based metric)
* Shannon diversity (a pixel based metric). 

Prefer a PowerPoint introduction? Check  out the FOSS4G UK 2018 presentation on [Slideshare](https://www.slideshare.net/AlexHagenZanker/pronto-raster-v3)

Reference: Hagen-Zanker, A. (2016). A computational framework for generalized moving windows and its application to landscape pattern analysis. International Journal of Applied Earth Observation and Geoinformation, 44, 205-216. doi:10.1016/j.jag.2015.09.010 [link](https://openresearch.surrey.ac.uk/esploro/outputs/99510943802346)

## Python package development

The Python package is built with CMake, vcpkg, nanobind, and scikit-build-core.
Its PyPI description is maintained separately in [README-PYPI.md](README-PYPI.md).
The Python package provides frozen `Square` / `Circle` window objects,
`ShannonDiversity`, `Interspersion`, and `MeanPatchSize` metrics, plus
`pr.moving_window()` for NumPy, xarray, and GDAL raster inputs. .

`moving_window` computes eagerly. By default it returns a NumPy array, or an
xarray DataArray for an xarray input. Choose an output explicitly when needed:

```python
import pronto_raster as pr

array = pr.moving_window("landcover.tif", pr.Circle(5), "shdi", output="numpy")
data_array = pr.moving_window("landcover.tif", pr.Square(11), "intersp", output="xarray")
path = pr.moving_window(
    "landcover.tif", pr.Circle(5), "area_mn",
    output="geotiff", out_path="mean_patch.tif",
)
```

GeoTIFF output is single-band, uses `-9999` as NoData, and returns a `Path`.
It inherits the input's geotransform and CRS. For an input without both, supply
`model="reference.tif"`: the model must have both spatial properties and the
same dimensions as the input. Its georeferencing also determines how bounds
are interpreted. For xarray inputs, spatial metadata is read from the
`geo_transform` (or `transform`) attribute as six GDAL-order coefficients
and the `crs` attribute as a GDAL-recognized CRS string. Bounds are
`(xmin, ymin, xmax, ymax)` in map coordinates when a geotransform is present,
or pixel coordinates otherwise. Only north-up, non-rotated rasters are supported.

### Notebook demonstration

The [moving-window notebook](examples/moving_window_demo.ipynb) maps a small
ESA WorldCover crop, illustrates bounds and window footprints, and compares
three metrics across window sizes and shapes. It includes a recorded
`landscapemetrics` benchmark and instructions for an optional live rerun.

### Publishing a Python release

1. Update the native version in `CMakeLists.txt` and `vcpkg.json`, and commit
   the changes. Python package versions are derived from Git tags.
2. Create and publish a GitHub release from the intended commit with a tag
   such as `v0.4.2` (or `v0.5.0rc1` for a prerelease).
3. The wheel workflow checks the tag and native versions, builds and tests all
   three platform wheels, verifies their metadata, and publishes them to PyPI
   using the `pypi` Trusted Publisher environment. If any build or check fails,
   no publishing job runs; the GitHub release itself remains published.

The PyPI project must trust `ahhz/raster`, workflow `wheels.yml`, and the
`pypi` environment. The workflow rejects already-published versions; PyPI does
not allow existing distribution files to be replaced. If an upload partially
fails, inspect PyPI before completing it manually or releasing a new version.

