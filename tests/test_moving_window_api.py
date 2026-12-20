import os
import struct
from collections import Counter
from pathlib import Path

import numpy as np
import pytest

import pronto_raster as pr


def _read_tiff_tags(path):
    data = path.read_bytes()
    byte_order = "<" if data[:2] == b"II" else ">"
    ifd_offset = struct.unpack_from(byte_order + "I", data, 4)[0]
    entry_count = struct.unpack_from(byte_order + "H", data, ifd_offset)[0]
    type_sizes = {1: 1, 2: 1, 3: 2, 4: 4, 5: 8, 12: 8}
    tags = {}
    for index in range(entry_count):
        entry_offset = ifd_offset + 2 + index * 12
        tag, field_type, count, value_offset = struct.unpack_from(
            byte_order + "HHII", data, entry_offset
        )
        byte_count = count * type_sizes[field_type]
        value_bytes = (
            data[entry_offset + 8 : entry_offset + 8 + byte_count]
            if byte_count <= 4
            else data[value_offset : value_offset + byte_count]
        )
        tags[tag] = (field_type, count, value_bytes)
    return byte_order, tags


def _read_float64_tiff(path):
    byte_order, tags = _read_tiff_tags(path)
    data = path.read_bytes()

    def values(tag):
        field_type, count, raw = tags[tag]
        code = {3: "H", 4: "I"}[field_type]
        return struct.unpack(byte_order + str(count) + code, raw)

    assert values(259) == (1,)
    rows, cols = values(257)[0], values(256)[0]
    contents = b"".join(
        data[offset : offset + count]
        for offset, count in zip(values(273), values(279))
    )
    return np.array(struct.unpack(byte_order + str(rows * cols) + "d", contents)).reshape(rows, cols)


def _replace_float64_tiff_values(path, array):
    byte_order, tags = _read_tiff_tags(path)
    def values(tag):
        field_type, count, raw = tags[tag]
        return struct.unpack(byte_order + str(count) + {3: "H", 4: "I"}[field_type], raw)
    data = bytearray(path.read_bytes())
    pixels = np.asarray(array, dtype=np.dtype(byte_order + "f8")).tobytes()
    position = 0
    for offset, count in zip(values(273), values(279)):
        data[offset : offset + count] = pixels[position : position + count]
        position += count
    assert position == len(pixels)
    path.write_bytes(data)


def _write_unreferenced_tiff(path, array, nodata=None):
    rows, cols = array.shape
    dtype = np.dtype(array.dtype).newbyteorder("<")
    if dtype.kind not in "iuf":
        raise ValueError("test GeoTIFF helper supports integer and floating-point arrays")
    sample_format = {"u": 1, "i": 2, "f": 3}[dtype.kind]
    nodata_bytes = None if nodata is None else str(nodata).encode("ascii")
    entries = [
        (256, 4, cols), (257, 4, rows), (258, 3, dtype.itemsize * 8), (259, 3, 1),
        (262, 3, 1), (273, 4, 0), (277, 3, 1), (278, 4, rows),
        (279, 4, rows * cols * dtype.itemsize), (284, 3, 1),
        (339, 3, sample_format),
    ]
    if nodata_bytes is not None:
        entries.append((42113, 2, len(nodata_bytes)))
    pixel_offset = 8 + 2 + len(entries) * 12 + 4
    nodata_offset = pixel_offset + rows * cols * dtype.itemsize
    data = bytearray(b"II" + struct.pack("<HIH", 42, 8, len(entries)))
    for tag, field_type, value in entries:
        count = 1
        if tag == 273:
            value = pixel_offset
        elif tag == 42113:
            count = len(nodata_bytes)
            value = (
                nodata_offset if count > 4
                else int.from_bytes(nodata_bytes.ljust(4, b"\0"), "little")
            )
        data.extend(struct.pack("<HHII", tag, field_type, count, value))
    data.extend(struct.pack("<I", 0))
    data.extend(np.asarray(array, dtype=dtype).tobytes())
    if nodata_bytes is not None:
        data.extend(nodata_bytes)
    path.write_bytes(data)


def test_window_and_metric_configuration_validation():
    with pytest.raises(ValueError):
        pr.Square(0)
    for width in (2, 2.5, float("nan"), float("inf")):
        with pytest.raises(ValueError, match="odd integer"):
            pr.Square(width)
    for radius in (float("nan"), float("inf")):
        with pytest.raises(ValueError, match="finite"):
            pr.Circle(radius)
    with pytest.raises(ValueError):
        pr.Circle(1, unit="invalid")
    with pytest.raises(ValueError, match="pixel units"):
        pr.Square(5, unit="map")
    with pytest.raises(ValueError, match="pixel units"):
        pr.Circle(5, unit="map")
    with pytest.raises(ValueError):
        pr.MeanPatchSize(weighted="invalid")
    with pytest.raises(ValueError, match="pixel units"):
        pr.MeanPatchSize(unit="hectares")
    with pytest.raises(ValueError, match="pixel units"):
        pr.MeanPatchSize(unit="map")
    assert pr._coerce_metric("shdi") == pr.ShannonDiversity()
    assert pr._coerce_metric("area_am").weighted == "area"
    with pytest.raises(ValueError, match="too many cells"):
        pr.moving_window(np.ones((1, 1)), pr.Circle(1e100), "shdi")


def test_shannon_square_partial_and_strict():
    values = np.array([[1, 1, 1], [1, np.nan, 1], [1, 1, 1]])

    partial = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        "shdi",
        edge_mode="partial",
    )
    strict = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        "shdi",
        edge_mode="strict",
    )

    assert np.isclose(partial[1, 1], 0.0)
    assert strict[1, 1] == -9999.0
    assert np.isclose(partial[1, 1], 0.0)


def test_circle_window_and_metric_object():
    values = np.array([[1, 1, 1], [1, 2, 1], [1, 1, 1]])
    result = pr.moving_window(
        values,
        pr.Circle(1, unit="pixels"),
        pr.ShannonDiversity(),
        edge_mode="strict",
    )
    assert np.isclose(result[1, 1], -(4 / 5) * np.log(4 / 5) - (1 / 5) * np.log(1 / 5))


def test_interspersion_checkerboard():
    values = np.array([[1, 2, 1], [2, 3, 2], [1, 2, 1]])
    result = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        "intersp",
    )
    assert np.isfinite(result).all()
    assert np.all((result >= 0.0) & (result <= 1.0))
    expected = (
        (2 / 3) * np.log(2 / 3) + (1 / 3) * np.log(1 / 3)
    ) / -np.log(3)
    assert np.isclose(result[1, 1], expected)


@pytest.mark.parametrize("radius", [1, 2])
@pytest.mark.parametrize("edge_mode", ["strict", "partial"])
def test_circle_interspersion_matches_window_edges(radius, edge_mode):
    values = np.array(
        [[1, 1, 2, 2, 2, 3], [1, 1, 2, 3, 3, 3], [3, 3, 3, 2, 2, 1],
         [3, 3, 3, 1, 1, 1], [1, 2, 3, 1, 2, 3], [1, 2, 3, 1, 2, 3]],
        dtype=float,
    )
    values[2, 3] = np.nan
    expected = np.full(values.shape, -9999.0)
    for row in range(values.shape[0]):
        for col in range(values.shape[1]):
            footprint = {
                (row + dr, col + dc)
                for dr in range(-radius, radius + 1)
                for dc in range(-radius, radius + 1)
                if dr * dr + dc * dc <= radius * radius
            }
            valid = {
                (r, c) for r, c in footprint
                if 0 <= r < values.shape[0] and 0 <= c < values.shape[1]
                and np.isfinite(values[r, c])
            }
            if not valid or (edge_mode == "strict" and valid != footprint):
                continue
            edges = Counter()
            for r, c in valid:
                for next_r, next_c in ((r + 1, c), (r, c + 1)):
                    if (next_r, next_c) in valid and values[r, c] != values[next_r, next_c]:
                        edges[tuple(sorted((values[r, c], values[next_r, next_c])))] += 1
            classes = {value for pair in edges for value in pair}
            if len(classes) >= 3:
                total = sum(edges.values())
                entropy = -sum((count / total) * np.log(count / total) for count in edges.values())
                expected[row, col] = entropy / np.log(len(classes) * (len(classes) - 1) / 2)

    actual = pr.moving_window(values, pr.Circle(radius), "intersp", edge_mode=edge_mode)
    np.testing.assert_allclose(actual, expected, rtol=1e-12, atol=1e-12)


@pytest.mark.parametrize("connectivity", [4, 8])
def test_large_circle_patch_metrics_use_whole_source_patches(connectivity):
    values = np.ones((64, 64), dtype=np.int32)
    values[:, 16:] = 2
    row, col, radius = 32, 32, 25
    rows, cols = np.indices(values.shape)
    footprint = (rows - row) ** 2 + (cols - col) ** 2 <= radius**2
    first_count = np.count_nonzero(footprint & (values == 1))
    expected_area_weighted = (
        first_count * (64 * 16)
        + (np.count_nonzero(footprint) - first_count) * (64 * 48)
    ) / np.count_nonzero(footprint)

    patch = pr.moving_window(
        values, pr.Circle(radius),
        pr.MeanPatchSize(weighted="patch", connectivity=connectivity),
        edge_mode="strict",
    )
    area = pr.moving_window(
        values, pr.Circle(radius),
        pr.MeanPatchSize(weighted="area", connectivity=connectivity),
        edge_mode="strict",
    )
    assert patch[row, col] == (64 * 16 + 64 * 48) / 2
    assert np.isclose(area[row, col], expected_area_weighted)
    assert patch[0, 0] == -9999
    assert area[0, 0] == -9999


@pytest.mark.parametrize(("metric", "radius"), [("intersp", 1), ("area_mn", 25)])
def test_circle_file_backed_matches_array(tmp_path, metric, radius):
    values = np.ones((64, 64), dtype=np.int16)
    values[:, 16:] = 2
    values[16:32, 24:40] = 3
    path = tmp_path / "circular.tif"
    _write_unreferenced_tiff(path, values, nodata=0)

    file_result = pr.moving_window(path, pr.Circle(radius), metric, edge_mode="strict")
    array_result = pr.moving_window(values, pr.Circle(radius), metric, edge_mode="strict")
    np.testing.assert_allclose(file_result, array_result, rtol=1e-12, atol=1e-12)


def test_area_mn_and_area_am():
    values = np.array([[1, 1, 2], [1, 1, 2], [1, 2, 2]])

    area_mn = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        pr.MeanPatchSize(weighted="patch", connectivity=4),
    )
    area_am = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        pr.MeanPatchSize(weighted="area", connectivity=4),
    )

    assert np.isclose(area_mn[1, 1], 4.5)
    assert np.isclose(area_am[1, 1], 41 / 9)


@pytest.mark.parametrize(
    ("input_kind", "window", "metric"),
    [("array", pr.Square(1), "area_mn"), ("file", pr.Circle(1), "area_am")],
)
def test_patch_count_limit_raises_for_array_and_file(
    tmp_path, monkeypatch, input_kind, window, metric
):
    scratch = tmp_path / "scratch"
    scratch.mkdir()
    for variable in ("TEMP", "TMP", "TMPDIR"):
        monkeypatch.setenv(variable, str(scratch))
    rows = np.arange(1001, dtype=np.int32)[:, None]
    cols = np.arange(1000, dtype=np.int32)[None, :]
    values = (rows + cols) % 2
    source = values
    if input_kind == "file":
        source = tmp_path / "fragmented.tif"
        _write_unreferenced_tiff(source, values)

    with pytest.raises(ValueError, match=r"1,000,000 patches.*source_bounds"):
        pr.moving_window(source, window, metric)
    assert not list(scratch.iterdir())


def test_mean_patch_connectivity_changes_patch_sizes():
    values = np.array([[1, 2, 1], [2, 1, 2], [1, 2, 1]])
    rook = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        pr.MeanPatchSize(connectivity=4),
    )
    queen = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        pr.MeanPatchSize(connectivity=8),
    )
    assert np.isclose(rook[1, 1], 1.0)
    assert np.isclose(queen[1, 1], 4.5)


def test_target_bounds_valid_and_pixel_bounds():
    values = np.arange(25, dtype=np.int32).reshape(5, 5)
    result = pr.moving_window(
        values,
        pr.Square(3, unit="pixels"),
        "shdi",
        source_bounds=(1, 1, 4, 4),
        target_bounds="valid",
        edge_mode="strict",
    )
    assert result[2, 2] >= 0.0
    assert np.count_nonzero(result != -9999.0) == 1


def test_source_and_target_bounds_clip_output_independently():
    values = np.ones((5, 5), dtype=np.int16)
    result = pr.moving_window(
        values,
        pr.Square(1),
        "shdi",
        source_bounds=(1, 1, 4, 4),
        target_bounds=(2, 2, 4, 4),
    )
    expected = np.full((5, 5), -9999.0)
    expected[2:4, 2:4] = 0.0
    assert np.array_equal(result, expected)


@pytest.mark.parametrize("dtype", [
    np.int8, np.int16, np.int32, np.int64, np.uint8, np.uint16, np.uint32,
    np.uint64, np.float32, np.float64,
])
def test_integer_input_types(dtype):
    values = np.array([[1, 2], [2, 1]], dtype=dtype)
    result = pr.moving_window(values, pr.Square(1), "shdi")
    assert np.array_equal(result, np.zeros(values.shape))


def test_float16_input_and_invalid_class_values():
    values = np.array([[1, 2], [2, np.nan]], dtype=np.float16)
    result = pr.moving_window(values, pr.Square(1), "shdi")
    np.testing.assert_array_equal(result, [[0, 0], [0, -9999]])
    with pytest.raises(ValueError, match="Int32 class"):
        pr.moving_window(np.array([[1.5]], dtype=np.float16), pr.Square(1), "shdi")


def test_invalid_bounds_are_rejected_for_arrays_and_files(tmp_path):
    values = np.ones((3, 3), dtype=np.int16)
    for bounds in ((0, 0, 1), (2, 0, 1, 2), (0, 0, float("nan"), 2)):
        with pytest.raises(ValueError, match="bounds"):
            pr.moving_window(values, pr.Square(1), "shdi", source_bounds=bounds)

    source = tmp_path / "bounds.tif"
    _write_unreferenced_tiff(source, values)
    with pytest.raises(ValueError, match="bounds"):
        pr.moving_window(source, pr.Square(1), "shdi", source_bounds=(0, 1))
    with pytest.raises(ValueError, match="ordered"):
        pr.moving_window(source, pr.Square(1), "shdi",
                         target_bounds=(3, 0, 2, 3))


def test_file_backed_int64_and_invalid_class_values(tmp_path):
    valid = tmp_path / "int64.tif"
    _write_unreferenced_tiff(valid, np.array([[1, 2]], dtype=np.int64))
    result = pr.moving_window(valid, pr.Square(1), "shdi")
    np.testing.assert_array_equal(result, [[0.0, 0.0]])

    overflow = tmp_path / "overflow.tif"
    _write_unreferenced_tiff(
        overflow, np.array([[np.iinfo(np.int32).max + 1]], dtype=np.int64)
    )
    with pytest.raises(ValueError, match="Int32 class"):
        pr.moving_window(overflow, pr.Square(1), "shdi")

    fractional = tmp_path / "fractional.tif"
    _write_unreferenced_tiff(fractional, np.array([[1.5]], dtype=np.float64))
    with pytest.raises(ValueError, match="Int32 class"):
        pr.moving_window(fractional, pr.Square(1), "shdi")


def test_file_backed_fractional_nodata_matches_array_input(tmp_path):
    xr = pytest.importorskip("xarray")
    values = np.array([[3.5, 1.0]], dtype=np.float64)
    source = tmp_path / "fractional-nodata.tif"
    _write_unreferenced_tiff(source, values, nodata=3.5)
    expected = pr.moving_window(
        xr.DataArray(values, attrs={"nodata": 3.5}), pr.Square(1), "shdi"
    )
    actual = pr.moving_window(source, pr.Square(1), "shdi")
    np.testing.assert_array_equal(actual, expected)

    nan_values = np.array([[np.nan, 1.0]], dtype=np.float64)
    nan_source = tmp_path / "nan.tif"
    _write_unreferenced_tiff(nan_source, nan_values)
    expected = pr.moving_window(nan_values, pr.Square(1), "shdi")
    actual = pr.moving_window(nan_source, pr.Square(1), "shdi")
    np.testing.assert_array_equal(actual, expected)


@pytest.mark.parametrize("dtype", ["<f2", ">f2"])
def test_float16_special_values(dtype):
    values = np.array([[-65504, -1, -0.0, 0, 1, 65504, np.nan]], dtype=dtype)
    result = pr.moving_window(values, pr.Circle(1), "shdi")
    expected = pr.moving_window(values.astype(np.float64), pr.Circle(1), "shdi")
    np.testing.assert_allclose(result, expected)
    xr = pytest.importorskip("xarray")
    for index in (0, 1, 4, 5):
        source = xr.DataArray(values, attrs={"nodata": float(values[0, index])})
        actual = np.asarray(pr.moving_window(source, pr.Square(1), "shdi"))
        expected = np.zeros(values.shape)
        expected[0, index] = expected[0, 6] = -9999
        np.testing.assert_array_equal(actual, expected)
    for value in (np.nextafter(np.float16(0), np.float16(1)), np.inf, -np.inf):
        with pytest.raises(ValueError, match="Int32 class"):
            pr.moving_window(np.array([[value]], dtype=dtype), pr.Square(1), "shdi")


@pytest.mark.parametrize("dtype", [">i2", ">i4", ">i8", ">f2", ">f4", ">f8"])
def test_non_native_byte_order_input(dtype):
    values = np.array([[1, 2, 1], [2, 3, 2], [1, 2, 1]], dtype=dtype)[:, ::-1]
    actual = pr.moving_window(values, pr.Circle(1), "shdi")
    expected = pr.moving_window(values.astype(np.float64), pr.Circle(1), "shdi")
    np.testing.assert_allclose(actual, expected)


def test_repeated_memory_raster_reads():
    values = np.ones((3, 3), dtype=np.int64)
    results = [pr.moving_window(values, pr.Circle(1), "shdi") for _ in range(100)]
    for result in results:
        np.testing.assert_array_equal(result, np.zeros_like(values))


def test_zero_stride_broadcast_input_is_rejected():
    values = np.broadcast_to(np.array([1, 2, 3]), (3, 3))
    with pytest.raises(ValueError, match="zero strides"):
        pr.moving_window(values, pr.Circle(1), "shdi")


def test_patch_metrics_ignore_internal_nodata():
    values = np.array([[1, 1, 1], [1, np.nan, 2], [2, 2, 2]])
    area_mn = pr.moving_window(
        values, pr.Square(3), pr.MeanPatchSize(weighted="patch")
    )
    area_am = pr.moving_window(
        values, pr.Square(3), pr.MeanPatchSize(weighted="area")
    )
    assert np.isclose(area_mn[1, 1], 4.0)
    assert np.isclose(area_am[1, 1], 4.0)


def test_file_backed_geotiff_read_write_and_nodata(tmp_path):
    source = tmp_path / "source.tif"
    output = tmp_path / "result.tif"
    proj_database = Path(os.environ["PROJ_DATA"]) / "proj.db"
    pr._pronto_core._verify_runtime(str(source), str(proj_database))

    result = pr.moving_window(
        source, pr.Square(3), "shdi", edge_mode="strict", out_path=output
    )
    assert result.shape == (1, 1)
    assert result[0, 0] == -9999.0

    reopened = pr.moving_window(output, pr.Square(1), "shdi")
    assert reopened.shape == (1, 1)
    assert reopened[0, 0] == -9999.0
    byte_order, tags = _read_tiff_tags(output)
    assert struct.unpack(byte_order + "H", tags[256][2])[0] == 1
    assert struct.unpack(byte_order + "H", tags[257][2])[0] == 1
    assert struct.unpack(byte_order + "ddd", tags[33550][2]) == (
        30.0, 30.0, 0.0
    )
    assert struct.unpack(byte_order + "dddddd", tags[33922][2]) == (
        0.0, 0.0, 0.0, 500000.0, 200000.0, 0.0
    )
    metadata = tags[42112][2].decode("ascii")
    assert "<Item name=\"DESCRIPTION\"" in metadata
    assert ">shdi</Item>" in metadata
    assert tags[42113][2].rstrip(b"\0") == b"-9999"
    geokeys = struct.unpack(byte_order + f"{tags[34735][1]}H", tags[34735][2])
    key_count = geokeys[3]
    projected_crs = [
        geokeys[4 + index * 4 + 3]
        for index in range(key_count)
        if geokeys[4 + index * 4] == 3072
        and geokeys[4 + index * 4 + 1] == 0
    ]
    assert projected_crs == [27700]


def test_xarray_binding_preserves_dims_and_names_metric():
    xr = pytest.importorskip("xarray")
    values = xr.DataArray(
        np.array([[1, 1, 2], [1, 2, 2], [2, 2, 2]], dtype=np.int16),
        dims=("y", "x"),
        coords={"y": [2, 1, 0], "x": [0, 1, 2]},
        name="landcover",
    )
    result = pr.moving_window(
        values,
        pr.Square(1, unit="pixels"),
        pr.ShannonDiversity(name="local_shdi"),
    )
    assert result.dims == ("y", "x")
    assert result.name == "local_shdi"
    assert result.coords["x"].values.tolist() == [0, 1, 2]


def test_default_xarray_output_uses_output_nodata_metadata():
    xr = pytest.importorskip("xarray")
    values = xr.DataArray(
        np.array([[1, 1]], dtype=np.int16),
        attrs={"nodata": 0, "_FillValue": 0},
    )
    result = pr.moving_window(values, pr.Square(1), "shdi")
    np.testing.assert_array_equal(result.values, [[0.0, 0.0]])
    assert result.attrs["nodata"] == result.attrs["_FillValue"] == -9999


def test_explicit_array_outputs_and_strided_input():
    xr = pytest.importorskip("xarray")
    values = (np.arange(64, dtype=np.int64).reshape(8, 8) % 3)[::-1, ::2]
    expected = pr.moving_window(values.copy(), pr.Circle(1), "shdi")
    actual = pr.moving_window(values, pr.Circle(1), "shdi", output="xarray")
    assert isinstance(actual, xr.DataArray)
    assert actual.dims == ("y", "x")
    assert actual.name == "shdi"
    np.testing.assert_allclose(actual.values, expected)

    source = xr.DataArray(values, dims=("northing", "easting"),
                          attrs={"nodata": -1, "_FillValue": -1})
    result = pr.moving_window(source, pr.Circle(1), "shdi", output="numpy")
    assert isinstance(result, np.ndarray)
    np.testing.assert_allclose(result, expected)
    result = pr.moving_window(source, pr.Circle(1), "shdi", output="xarray")
    assert result.dims == source.dims
    assert result.attrs["nodata"] == result.attrs["_FillValue"] == -9999


@pytest.mark.parametrize("window", [pr.Square(3), pr.Circle(1)])
@pytest.mark.parametrize("metric", ["shdi", "intersp", "area_mn", "area_am"])
def test_streamed_geotiff_matches_array_and_uses_model(tmp_path, window, metric):
    xr = pytest.importorskip("xarray")
    values = np.array([
        [1, 1, 2, 2, 3, 3],
        [1, 1, 2, 3, 3, 3],
        [3, 3, 3, 2, 2, 1],
        [3, 3, 3, 1, 1, 1],
        [1, 2, 3, 1, 2, 3],
    ], dtype=np.int16)
    transform = (500000, 30, 0, 200000, 0, -30)
    reference = xr.DataArray(values, dims=("y", "x"),
                             attrs={"geo_transform": transform, "crs": "EPSG:27700"})
    model = tmp_path / "model.tif"
    assert pr.moving_window(reference, pr.Square(1), "shdi",
                            output="geotiff", out_path=model) == model
    _replace_float64_tiff_values(model, values)

    expected = pr.moving_window(values, window, metric, edge_mode="partial",
                                source_bounds=(1, 1, 6, 5),
                                target_bounds=(2, 1, 5, 4))
    source_bounds = (500030, 199850, 500180, 199970)
    target_bounds = (500060, 199880, 500150, 199970)
    path = tmp_path / "result.tif"
    result = pr.moving_window(values, window, metric, edge_mode="partial",
                              source_bounds=source_bounds,
                              target_bounds=target_bounds,
                              output="geotiff", out_path=path, model=model)
    assert result == path
    np.testing.assert_allclose(_read_float64_tiff(path), expected)
    rows, cols, geotransform, crs = pr._pronto_core._raster_metadata(str(path))
    assert (rows, cols) == values.shape
    assert tuple(geotransform) == transform
    assert "27700" in crs
    assert _read_tiff_tags(path)[1][42113][2].rstrip(b"\0") == b"-9999"
    file_path = tmp_path / "file-result.tif"
    pr.moving_window(model, window, metric, edge_mode="partial",
                     source_bounds=source_bounds, target_bounds=target_bounds,
                     output="geotiff", out_path=file_path)
    np.testing.assert_allclose(_read_float64_tiff(file_path), expected)


def test_file_outputs_keep_georeferencing_and_legacy_behavior(tmp_path):
    source = tmp_path / "source.tif"
    proj_database = Path(os.environ["PROJ_DATA"]) / "proj.db"
    pr._pronto_core._verify_runtime(str(source), str(proj_database))
    path = tmp_path / "output.tif"
    assert pr.moving_window(source, pr.Square(1), "shdi",
                            output="geotiff", out_path=path) == path
    np.testing.assert_array_equal(_read_float64_tiff(path), [[0.0]])
    assert pr._pronto_core._raster_metadata(str(path)) == pr._pronto_core._raster_metadata(str(source))
    xarray_result = pr.moving_window(source, pr.Square(1), "shdi", output="xarray")
    assert xarray_result.attrs["geo_transform"] == (500000, 30, 0, 200000, 0, -30)
    assert "27700" in xarray_result.attrs["crs"]
    np.testing.assert_array_equal(xarray_result.values, [[0.0]])

    legacy = pr.moving_window(source, pr.Square(1), "shdi", out_path=path)
    np.testing.assert_array_equal(legacy, [[0.0]])
    np.testing.assert_array_equal(_read_float64_tiff(path), legacy)


def test_geotiff_output_validation(tmp_path):
    source = tmp_path / "model.tif"
    proj_database = Path(os.environ["PROJ_DATA"]) / "proj.db"
    pr._pronto_core._verify_runtime(str(source), str(proj_database))
    values = np.ones((2, 2), dtype=np.int16)
    path = tmp_path / "output.tif"
    with pytest.raises(ValueError, match="requires out_path"):
        pr.moving_window(values, pr.Square(1), "shdi", output="geotiff")
    with pytest.raises(ValueError, match="georeferenced input or model"):
        pr.moving_window(values, pr.Square(1), "shdi", output="geotiff", out_path=path)
    with pytest.raises(ValueError, match="model dimensions"):
        pr.moving_window(values, pr.Square(1), "shdi", output="geotiff",
                         out_path=path, model=source)
    with pytest.raises(ValueError, match="must differ"):
        pr.moving_window(source, pr.Square(1), "shdi", output="geotiff", out_path=source)
    with pytest.raises(ValueError, match="output must"):
        pr.moving_window(values, pr.Square(1), "shdi", output="invalid")


def test_asymmetric_valid_target_bounds():
    values = np.ones((9, 9), dtype=np.int16)
    result = pr.moving_window(values, pr.Square(3), "shdi",
                              source_bounds=(1, 2, 5, 7), target_bounds="valid",
                              edge_mode="strict")
    expected = np.full(values.shape, -9999.0)
    expected[3:6, 2:4] = 0.0
    np.testing.assert_array_equal(result, expected)


def test_file_valid_target_bounds_use_pixel_radius(tmp_path):
    xr = pytest.importorskip("xarray")
    values = np.ones((9, 9), dtype=np.int16)
    source = xr.DataArray(values, dims=("y", "x"),
                          attrs={"geo_transform": (100, 30, 0, 1000, 0, -20),
                                 "crs": "EPSG:27700"})
    path = tmp_path / "source.tif"
    pr.moving_window(source, pr.Square(1), "shdi", output="geotiff", out_path=path)
    _replace_float64_tiff_values(path, values)
    result = pr.moving_window(path, pr.Square(3), "shdi",
                              source_bounds=(130, 860, 250, 960),
                              target_bounds="valid", edge_mode="strict")
    expected = np.full(values.shape, -9999.0)
    expected[3:6, 2:4] = 0.0
    np.testing.assert_array_equal(result, expected)


def test_unreferenced_file_uses_model_and_map_bounds(tmp_path):
    xr = pytest.importorskip("xarray")
    values = np.ones((5, 6), dtype=np.int16)
    source = tmp_path / "source.tif"
    _write_unreferenced_tiff(source, values)
    model_data = xr.DataArray(values, dims=("y", "x"),
                              attrs={"geo_transform": (100, 30, 0, 1000, 0, -20),
                                     "crs": "EPSG:27700"})
    model = tmp_path / "model.tif"
    pr.moving_window(model_data, pr.Square(1), "shdi", output="geotiff", out_path=model)
    path = tmp_path / "result.tif"
    pr.moving_window(source, pr.Square(1), "shdi", output="geotiff", out_path=path,
                     model=model, source_bounds=(130, 920, 250, 980))
    expected = np.full(values.shape, -9999.0)
    expected[1:4, 1:5] = 0.0
    np.testing.assert_array_equal(_read_float64_tiff(path), expected)
    assert pr._pronto_core._raster_metadata(str(path)) == pr._pronto_core._raster_metadata(str(model))
    with pytest.raises(ValueError, match="model must"):
        pr.moving_window(values, pr.Square(1), "shdi", output="geotiff",
                         out_path=path, model=source)


def test_unreferenced_array_uses_model_for_map_bounds(tmp_path):
    xr = pytest.importorskip("xarray")
    values = np.ones((5, 6), dtype=np.int16)
    reference = xr.DataArray(
        values, dims=("y", "x"),
        attrs={"geo_transform": (100, 10, 0, 200, 0, -10), "crs": "EPSG:27700"},
    )
    model = tmp_path / "model.tif"
    output = tmp_path / "output.tif"
    pr.moving_window(reference, pr.Square(1), "shdi", output="geotiff", out_path=model)
    bounds = (110, 160, 140, 190)
    expected = pr.moving_window(reference, pr.Square(1), "shdi", source_bounds=bounds)
    pr.moving_window(values, pr.Square(1), "shdi", source_bounds=bounds,
                     output="geotiff", out_path=output, model=model)
    np.testing.assert_array_equal(_read_float64_tiff(output), expected)


def test_rotated_geotransform_is_rejected():
    xr = pytest.importorskip("xarray")
    values = xr.DataArray(np.ones((2, 2)), attrs={
        "geo_transform": (100, 10, 1, 200, 0, -10),
        "crs": "EPSG:27700",
    })
    with pytest.raises(ValueError, match="non-rotated"):
        pr.moving_window(values, pr.Square(1), "shdi")


def test_contagion_is_not_silently_dispatched_as_interspersion():
    with pytest.raises(NotImplementedError, match="Contagion"):
        pr.moving_window(
            np.ones((3, 3), dtype=np.int32),
            pr.Square(1, unit="pixels"),
            "contag",
        )
