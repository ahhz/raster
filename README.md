# Pronto Raster library
 <table style="width:100%">
  <tr>
    <td><img src="./docs/assets/logo.svg" width="350"> </td>
    <td>The Pronto Raster Library is a C++ library to work with raster data. The core idea of the library is to make raster data accessible following the Range concept, making it possible to work with them using standard and modern C++ idioms. The library makes it straightforward to implement Map Algebra operations, including Moving Window analysis.</td>
  </tr>
</table> 

The library requires the following:
- C++20 (especially for the Range and Iterator libraries)
- GDAL (for accessing GIS raster data)

See the [full documentation](./docs/raster.md) for details. Or try the new [website](http://ahhz.github.io/raster/) (still maturing)

## Python package development

The Python package is built with CMake, vcpkg, nanobind, and scikit-build-core.
The native extension currently provides the packaging foundation; the Python
moving-window API is being implemented in subsequent Release 0.1 steps.
The wheel build tests an installed wheel by writing and reading a compressed
GeoTIFF and looking up an EPSG coordinate system using the bundled PROJ database.
If `PROJ_DATA` is already set, the package uses its search paths instead of
overriding them with the bundled database.

Install CMake 3.26 or newer, a C++20 compiler, Python 3.12+, and vcpkg.
Bootstrap vcpkg once with `bootstrap-vcpkg.bat` if `vcpkg.exe` is not already
present. Set
`VCPKG_ROOT` to the vcpkg checkout directory (the directory containing
`vcpkg.exe` and `scripts\buildsystems\vcpkg.cmake`); bootstrapping does not set
this environment variable automatically.

The project uses vcpkg manifest mode: `vcpkg.json` at the repository root
declares the dependencies, and CMake invokes vcpkg through its toolchain file.
You do not need to run `vcpkg install` separately. For example, in PowerShell:

```powershell
$env:VCPKG_ROOT = "C:\path\to\vcpkg"
$env:VCPKG_DEFAULT_TRIPLET = "x64-windows-static-md"
$env:CMAKE_GENERATOR_PLATFORM = "x64"
python -m pip install -e .
```

For a non-isolated editable install in VS Code, first install the build
requirements into the selected Python environment, then run:

```powershell
python -m pip install scikit-build-core nanobind
python -m pip install --no-build-isolation -ve .
```

Prefer a PowerPoint introduction? Check  out the FOSS4G UK 2018 presentation on [Slideshare](https://www.slideshare.net/AlexHagenZanker/pronto-raster-v3)

This library was previously called Blink Raster, but it is now renamed to avoid any confusion with the Chromium Blink library. 
   
