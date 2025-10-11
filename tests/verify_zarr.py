#!/usr/bin/env python3
"""Verify Zarr v3 outputs produced by C++ and Fortran converters against the source NetCDF file."""

import json
import pathlib
import sys
import numpy as np
from netCDF4 import Dataset
import zarr


def verify_store(nc_path: pathlib.Path, zarr_path: pathlib.Path, label: str) -> None:
    print(f"\n=== Verifying {label}: {zarr_path} ===")

    root_meta_path = zarr_path / "zarr.json"
    assert root_meta_path.is_file(), f"Missing root zarr.json in {zarr_path}"
    root_meta = json.loads(root_meta_path.read_text(encoding="utf-8"))
    assert root_meta["zarr_format"] == 3, f"Expected zarr_format 3, got {root_meta['zarr_format']}"
    assert root_meta["node_type"] == "group", f"Expected group, got {root_meta['node_type']}"

    group = zarr.open_group(str(zarr_path), mode="r")

    with Dataset(str(nc_path), "r") as ds:
        # Check global attributes
        for attr in ds.ncattrs():
            expected_val = ds.getncattr(attr)
            assert attr in group.attrs, f"[{label}] Missing global attr '{attr}'"
            actual_val = group.attrs[attr]
            if isinstance(expected_val, (np.floating, float)):
                assert np.isclose(float(actual_val), float(expected_val)), (
                    f"[{label}] Global attr '{attr}' mismatch: {actual_val} vs {expected_val}"
                )
            elif isinstance(expected_val, (np.integer, int)):
                assert int(actual_val) == int(expected_val), (
                    f"[{label}] Global attr '{attr}' mismatch: {actual_val} vs {expected_val}"
                )
            else:
                assert str(actual_val) == str(expected_val), (
                    f"[{label}] Global attr '{attr}' mismatch: {actual_val!r} vs {expected_val!r}"
                )

        # Check every variable
        for var_name, nc_var in ds.variables.items():
            assert var_name in group, f"[{label}] Missing variable '{var_name}' in Zarr group"
            arr = group[var_name]
            arr_meta = json.loads((zarr_path / var_name / "zarr.json").read_text(encoding="utf-8"))

            assert arr_meta["zarr_format"] == 3
            assert arr_meta["node_type"] == "array"
            assert tuple(arr.shape) == tuple(nc_var.shape), (
                f"[{label}] Shape mismatch for '{var_name}': {arr.shape} vs {nc_var.shape}"
            )
            assert tuple(arr_meta.get("dimension_names", [])) == tuple(nc_var.dimensions), (
                f"[{label}] Dimension names mismatch for '{var_name}': "
                f"{arr_meta.get('dimension_names')} vs {nc_var.dimensions}"
            )

            expected = np.asarray(nc_var[...])
            actual = np.asarray(arr[...])
            assert actual.dtype == expected.dtype, (
                f"[{label}] Dtype mismatch for '{var_name}': {actual.dtype} vs {expected.dtype}"
            )
            assert np.array_equal(actual, expected, equal_nan=True), (
                f"[{label}] Data mismatch for '{var_name}'!\nExpected:\n{expected}\nActual:\n{actual}"
            )

            # Check variable attributes (excluding _FillValue, which is top-level fill_value in Zarr v3)
            for attr in nc_var.ncattrs():
                if attr == "_FillValue":
                    continue
                assert attr in arr.attrs, f"[{label}] Missing attr '{attr}' on '{var_name}'"
                assert str(arr.attrs[attr]) == str(nc_var.getncattr(attr)), (
                    f"[{label}] Attr '{attr}' mismatch on '{var_name}': "
                    f"{arr.attrs[attr]!r} vs {nc_var.getncattr(attr)!r}"
                )

            print(f"  [OK] {var_name}: shape={arr.shape}, dtype={arr.dtype}, dims={arr_meta['dimension_names']}")

    print(f"=== {label} PASSED ===")


def main() -> None:
    if len(sys.argv) < 3:
        print("Usage: verify_zarr.py <input.nc> <zarr_store_1> [<zarr_store_2> ...]")
        sys.exit(1)

    nc_path = pathlib.Path(sys.argv[1])
    for store_arg in sys.argv[2:]:
        store_path = pathlib.Path(store_arg)
        verify_store(nc_path, store_path, store_path.name)

    print("\nAll Zarr v3 verification checks passed!")


if __name__ == "__main__":
    main()
