import importlib
from pathlib import Path

import numpy as np
import pytest

pytest.importorskip("rasterio")
pytest.importorskip("matplotlib")


def test_circle_reference_footprint_and_nodata(monkeypatch):
    monkeypatch.syspath_prepend(str(Path(__file__).resolve().parents[1] / "benchmarks"))
    benchmark = importlib.import_module("compare_landscapemetrics")
    values = np.array(
        [[1, 1, 2, 2, 2], [1, 2, 1, 2, 2], [1, 1, 2, 2, 2],
         [3, 3, 3, 3, 3], [3, 3, 3, 3, 3]]
    )
    result = benchmark.circular_shannon_reference(values, None, 3)
    expected = -(4 / 5) * np.log(4 / 5) - (1 / 5) * np.log(1 / 5)
    assert np.isclose(result[1, 1], expected)
    assert result[0, 0] == -9999

    values[0, 1] = 0
    result = benchmark.circular_shannon_reference(values, 0, 3)
    assert result[1, 1] == -9999
    assert result[1, 3] != -9999
