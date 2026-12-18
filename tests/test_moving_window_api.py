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


def test_window_and_metric_configuration_validation():
    with pytest.raises(ValueError):
        pr.Square(0)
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
    rasterio = pytest.importorskip("rasterio")
    values = np.ones((64, 64), dtype=np.int16)
    values[:, 16:] = 2
    values[16:32, 24:40] = 3
    path = tmp_path / "circular.tif"
    with rasterio.open(
        path, "w", driver="GTiff", width=64, height=64, count=1,
        dtype=values.dtype, nodata=0,
        transform=rasterio.Affine(1, 0, 10, 0, -1, 10),
    ) as output:
        output.write(values, 1)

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


@pytest.mark.parametrize("dtype", [np.int8, np.uint16, np.int32])
def test_integer_input_types(dtype):
    values = np.array([[1, 2], [2, 1]], dtype=dtype)
    result = pr.moving_window(values, pr.Square(1), "shdi")
    assert np.array_equal(result, np.zeros(values.shape))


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


def test_contagion_is_not_silently_dispatched_as_interspersion():
    with pytest.raises(NotImplementedError, match="Contagion"):
        pr.moving_window(
            np.ones((3, 3), dtype=np.int32),
            pr.Square(1, unit="pixels"),
            "contag",
        )
