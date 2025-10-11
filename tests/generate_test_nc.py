#!/usr/bin/env python3
"""Generate a comprehensive NetCDF-4 test file covering 0-D, 1-D, 2-D, and 3-D arrays."""

import sys
import numpy as np
from netCDF4 import Dataset


def main() -> None:
    out_path = sys.argv[1] if len(sys.argv) > 1 else "sample.nc"

    with Dataset(out_path, "w", format="NETCDF4") as ds:
        ds.title = "NetCDF-to-Zarr v3 Test Dataset"
        ds.Conventions = "CF-1.8"
        ds.version = np.int32(1)
        ds.scale_info = np.float64(2.5)

        ds.createDimension("time", 5)
        ds.createDimension("lat", 7)
        ds.createDimension("lon", 11)

        # 0-D scalar
        scalar = ds.createVariable("reference_temp", "f8", ())
        scalar.units = "K"
        scalar.long_name = "Reference Temperature"
        scalar[...] = 273.15

        # 1-D coordinates
        v_time = ds.createVariable("time", "i4", ("time",))
        v_time.units = "hours since 2026-01-01 00:00:00"
        v_time[:] = np.arange(0, 5 * 6, 6, dtype=np.int32)

        v_lat = ds.createVariable("lat", "f4", ("lat",))
        v_lat.units = "degrees_north"
        v_lat[:] = np.linspace(-30.0, 30.0, 7, dtype=np.float32)

        v_lon = ds.createVariable("lon", "f8", ("lon",))
        v_lon.units = "degrees_east"
        v_lon[:] = np.linspace(-100.0, -50.0, 11, dtype=np.float64)

        # 2-D integer mask (non-divisible dimensions)
        v_mask = ds.createVariable("land_mask", "i2", ("lat", "lon"), fill_value=np.int16(-1))
        v_mask.long_name = "Land-Sea Mask"
        mask_data = (np.arange(7 * 11, dtype=np.int16).reshape(7, 11) % 3) - 1
        v_mask[:, :] = mask_data

        # 3-D float32 temperature with custom _FillValue
        v_temp = ds.createVariable(
            "temperature",
            "f4",
            ("time", "lat", "lon"),
            fill_value=np.float32(-9999.0),
        )
        v_temp.units = "degC"
        v_temp.long_name = "Surface Air Temperature"
        t, y, x = np.meshgrid(
            np.arange(5, dtype=np.float32),
            np.arange(7, dtype=np.float32),
            np.arange(11, dtype=np.float32),
            indexing="ij",
        )
        v_temp[:, :, :] = 15.0 + 2.5 * t - 0.5 * y + 0.25 * x

        # 3-D float64 pressure
        v_pres = ds.createVariable("pressure", "f8", ("time", "lat", "lon"))
        v_pres.units = "Pa"
        v_pres[:, :, :] = 101325.0 + 100.0 * t.astype(np.float64) + 10.0 * y + x

    print(f"Generated test NetCDF file: {out_path}")


if __name__ == "__main__":
    main()
