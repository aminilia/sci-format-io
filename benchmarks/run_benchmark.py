#!/usr/bin/env python3
"""End-to-end efficiency benchmark and verification suite comparing:
  - Raw Binary (baseline)
  - NetCDF-4 (HDF5, uncompressed & zlib-5)
  - Zarr v3 (standalone C++ raw, C++ gzip-5, Fortran raw)
  - GRIB2 Simple Packing (Template 5.0 — C++ & Fortran, 16-bit & 24-bit)
  - GRIB2 CCSDS / AEC Packing (Template 5.42 — C++ & Fortran, 16-bit)
  - GRIB2 PNG Packing (Template 5.41 — C++, 16-bit)
  - GRIB2 JPEG 2000 Packing (Template 5.40 — C++, 16-bit)
"""

import argparse
import hashlib
import math
import pathlib
import shutil
import subprocess
import sys
import time
from typing import Dict, List

import numpy as np
from netCDF4 import Dataset
import zarr

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tests"))
from verify_grib2 import HAS_ECCODES, read_grib2_messages, verify_with_eccodes_cli  # noqa: E402


def dir_size_bytes(path: pathlib.Path) -> int:
    if path.is_file():
        return path.stat().st_size
    return sum(f.stat().st_size for f in path.rglob("*") if f.is_file())


def generate_benchmark_nc(nc_path: pathlib.Path, nt: int, nlat: int, nlon: int, compress: bool = False) -> Dict[str, np.ndarray]:
    rng = np.random.default_rng(42)
    lat = np.linspace(-90.0, 90.0, nlat, dtype=np.float64)
    lon = np.linspace(0.0, 360.0 - 360.0 / nlon, nlon, dtype=np.float64)
    hours = np.arange(0, nt, dtype=np.int32)

    t_grid, y_grid, x_grid = np.meshgrid(
        np.arange(nt, dtype=np.float32),
        np.deg2rad(lat.astype(np.float32)),
        np.deg2rad(lon.astype(np.float32)),
        indexing="ij",
    )
    temp = (
        288.0
        - 35.0 * np.sin(y_grid) ** 2
        + 8.0 * np.cos(2.0 * x_grid + 0.15 * t_grid)
        + rng.normal(0.0, 0.25, size=(nt, nlat, nlon)).astype(np.float32)
    ).astype(np.float32)

    pres = (
        101325.0
        + 1200.0 * np.cos(y_grid.astype(np.float64)) * np.sin(x_grid.astype(np.float64) + 0.1 * t_grid.astype(np.float64))
        + rng.normal(0.0, 5.0, size=(nt, nlat, nlon))
    ).astype(np.float64)

    with Dataset(str(nc_path), "w", format="NETCDF4") as ds:
        ds.title = "sci-format-io Benchmark Dataset"
        ds.Conventions = "CF-1.8"
        ds.createDimension("time", nt)
        ds.createDimension("lat", nlat)
        ds.createDimension("lon", nlon)

        v_t = ds.createVariable("time", "i4", ("time",))
        v_t.units = "hours since 2026-01-01 00:00:00"
        v_t[:] = hours

        v_lat = ds.createVariable("lat", "f8", ("lat",))
        v_lat.units = "degrees_north"
        v_lat[:] = lat

        v_lon = ds.createVariable("lon", "f8", ("lon",))
        v_lon.units = "degrees_east"
        v_lon[:] = lon

        kw = {"zlib": True, "complevel": 5} if compress else {}
        v_temp = ds.createVariable("temperature", "f4", ("time", "lat", "lon"), **kw)
        v_temp.units = "K"
        v_temp[:] = temp

        v_pres = ds.createVariable("pressure", "f8", ("time", "lat", "lon"), **kw)
        v_pres.units = "Pa"
        v_pres[:] = pres

    return {"temperature": temp, "pressure": pres}


def run_timed_cmd(cmd: List[str]) -> float:
    t0 = time.perf_counter()
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    return (time.perf_counter() - t0) * 1000.0


def main() -> None:
    parser = argparse.ArgumentParser(description="Benchmark & verify NetCDF4, Zarr v3, GRIB2 codecs, and Raw Binary.")
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--work-dir", required=True)
    parser.add_argument("--nt", type=int, default=24)
    parser.add_argument("--nlat", type=int, default=181)
    parser.add_argument("--nlon", type=int, default=360)
    parser.add_argument("--chunk-size", type=int, default=64)
    parser.add_argument("--report", default="")
    args = parser.parse_args()

    build_dir = pathlib.Path(args.build_dir)
    work_dir = pathlib.Path(args.work_dir)
    work_dir.mkdir(parents=True, exist_ok=True)

    cpp_zarr = str(build_dir / "cpp" / "netcdf2zarr_cpp")
    f90_zarr = str(build_dir / "fortran" / "netcdf2zarr_f90")
    cpp_grib = str(build_dir / "cpp" / "netcdf2grib2_cpp")
    f90_grib = str(build_dir / "fortran" / "netcdf2grib2_f90")

    nc_raw_path = work_dir / "bench_raw.nc"
    nc_zlib_path = work_dir / "bench_zlib.nc"
    raw_temp_path = work_dir / "temperature.bin"
    raw_pres_path = work_dir / "pressure.bin"

    t0 = time.perf_counter()
    ref_data = generate_benchmark_nc(nc_raw_path, args.nt, args.nlat, args.nlon, compress=False)
    t_nc_raw_write = (time.perf_counter() - t0) * 1000.0

    t0 = time.perf_counter()
    generate_benchmark_nc(nc_zlib_path, args.nt, args.nlat, args.nlon, compress=True)
    t_nc_zlib_write = (time.perf_counter() - t0) * 1000.0

    raw_bytes = ref_data["temperature"].nbytes + ref_data["pressure"].nbytes
    raw_mb = raw_bytes / (1024.0 * 1024.0)

    t0 = time.perf_counter()
    ref_data["temperature"].tofile(raw_temp_path)
    ref_data["pressure"].tofile(raw_pres_path)
    t_bin_write = (time.perf_counter() - t0) * 1000.0

    zarr_cpp_raw_1t = work_dir / "out_cpp_raw_1t.zarr"
    zarr_cpp_raw_omp = work_dir / "out_cpp_raw_omp.zarr"
    zarr_cpp_gz_1t = work_dir / "out_cpp_gzip_1t.zarr"
    zarr_cpp_gz_omp = work_dir / "out_cpp_gzip_omp.zarr"
    zarr_f90_raw_1t = work_dir / "out_f90_raw_1t.zarr"
    zarr_f90_raw_omp = work_dir / "out_f90_raw_omp.zarr"
    for p in (zarr_cpp_raw_1t, zarr_cpp_raw_omp, zarr_cpp_gz_1t, zarr_cpp_gz_omp, zarr_f90_raw_1t, zarr_f90_raw_omp):
        if p.exists():
            shutil.rmtree(p)

    t_zarr_cpp_raw_1t = run_timed_cmd([cpp_zarr, str(nc_raw_path), str(zarr_cpp_raw_1t), "--chunk-size", str(args.chunk_size), "--threads", "1"])
    t_zarr_cpp_raw_omp = run_timed_cmd([cpp_zarr, str(nc_raw_path), str(zarr_cpp_raw_omp), "--chunk-size", str(args.chunk_size)])
    t_zarr_cpp_gz_1t = run_timed_cmd([cpp_zarr, str(nc_raw_path), str(zarr_cpp_gz_1t), "--chunk-size", str(args.chunk_size), "--gzip", "5", "--threads", "1"])
    t_zarr_cpp_gz_omp = run_timed_cmd([cpp_zarr, str(nc_raw_path), str(zarr_cpp_gz_omp), "--chunk-size", str(args.chunk_size), "--gzip", "5"])
    t_zarr_f90_raw_1t = run_timed_cmd([f90_zarr, str(nc_raw_path), str(zarr_f90_raw_1t), "--chunk-size", str(args.chunk_size), "--threads", "1"])
    t_zarr_f90_raw_omp = run_timed_cmd([f90_zarr, str(nc_raw_path), str(zarr_f90_raw_omp), "--chunk-size", str(args.chunk_size)])

    grib_runs = [
        ("GRIB2 Simple 16b — C++ (5.0)",    cpp_grib, work_dir / "grib_cpp_simple16.grib2", ["--bits", "16", "--packing", "simple"]),
        ("GRIB2 Simple 16b — Fortran (5.0)", f90_grib, work_dir / "grib_f90_simple16.grib2", ["--bits", "16", "--packing", "simple"]),
        ("GRIB2 Simple 24b — C++ (5.0)",    cpp_grib, work_dir / "grib_cpp_simple24.grib2", ["--bits", "24", "--packing", "simple"]),
        ("GRIB2 Simple 24b — Fortran (5.0)", f90_grib, work_dir / "grib_f90_simple24.grib2", ["--bits", "24", "--packing", "simple"]),
        ("GRIB2 CCSDS/AEC 16b — C++ (5.42)", cpp_grib, work_dir / "grib_cpp_ccsds16.grib2",  ["--bits", "16", "--packing", "ccsds"]),
        ("GRIB2 CCSDS/AEC 16b — Fortran (5.42)", f90_grib, work_dir / "grib_f90_ccsds16.grib2", ["--bits", "16", "--packing", "ccsds"]),
        ("GRIB2 PNG 16b — C++ (5.41)",       cpp_grib, work_dir / "grib_cpp_png16.grib2",    ["--bits", "16", "--packing", "png"]),
        ("GRIB2 JPEG2000 16b — C++ (5.40)",  cpp_grib, work_dir / "grib_cpp_j2k16.grib2",    ["--bits", "16", "--packing", "jpeg2000"]),
    ]
    grib_write_times: Dict[str, float] = {}
    for label, exe, out_p, extra in grib_runs:
        grib_write_times[label] = run_timed_cmd([exe, str(nc_raw_path), str(out_p), *extra])

    mid_t = args.nt // 2
    mid_y = args.nlat // 2
    mid_x = args.nlon // 2
    rows: List[Dict] = []

    def add_row(name: str, write_ms: float, size_b: int, seq_read_ms: float, slice_2d_ms: float, ts_1d_ms: float, max_err: float, rmse: float, status: str) -> None:
        size_mb = size_b / (1024.0 * 1024.0)
        ratio = raw_bytes / size_b if size_b > 0 else 0.0
        w_mbps = raw_mb / (write_ms / 1000.0) if write_ms > 0 else 0.0
        r_mbps = raw_mb / (seq_read_ms / 1000.0) if seq_read_ms > 0 else 0.0
        rows.append({
            "name": name, "write_ms": write_ms, "w_mbps": w_mbps, "size_mb": size_mb,
            "ratio": ratio, "seq_read_ms": seq_read_ms, "r_mbps": r_mbps,
            "slice_2d_ms": slice_2d_ms, "ts_1d_ms": ts_1d_ms,
            "max_err": max_err, "rmse": rmse, "status": status,
        })

    # Raw Binary
    t0 = time.perf_counter()
    b_temp = np.fromfile(raw_temp_path, dtype=np.float32).reshape(args.nt, args.nlat, args.nlon)
    b_pres = np.fromfile(raw_pres_path, dtype=np.float64).reshape(args.nt, args.nlat, args.nlon)
    t_bin_r = (time.perf_counter() - t0) * 1000.0
    t0 = time.perf_counter()
    mm_t = np.memmap(raw_temp_path, dtype=np.float32, mode="r", shape=(args.nt, args.nlat, args.nlon))
    _ = np.array(mm_t[mid_t, :, :])
    t_bin_2d = (time.perf_counter() - t0) * 1000.0
    t0 = time.perf_counter()
    _ = np.array(mm_t[:, mid_y, mid_x])
    t_bin_1d = (time.perf_counter() - t0) * 1000.0
    del mm_t
    assert np.array_equal(b_temp, ref_data["temperature"]) and np.array_equal(b_pres, ref_data["pressure"])
    add_row("Raw Binary (baseline)", t_bin_write, raw_bytes, t_bin_r, t_bin_2d, t_bin_1d, 0.0, 0.0, "PASS (exact)")

    # NetCDF-4
    for label, ncp, w_ms in [("NetCDF4 (uncompressed)", nc_raw_path, t_nc_raw_write), ("NetCDF4 (zlib-5)", nc_zlib_path, t_nc_zlib_write)]:
        t0 = time.perf_counter()
        with Dataset(str(ncp), "r") as ds:
            nt_arr = np.asarray(ds.variables["temperature"][...])
            np_arr = np.asarray(ds.variables["pressure"][...])
        r_ms = (time.perf_counter() - t0) * 1000.0
        t0 = time.perf_counter()
        with Dataset(str(ncp), "r") as ds:
            _ = np.asarray(ds.variables["temperature"][mid_t, :, :])
        s2d_ms = (time.perf_counter() - t0) * 1000.0
        t0 = time.perf_counter()
        with Dataset(str(ncp), "r") as ds:
            _ = np.asarray(ds.variables["temperature"][:, mid_y, mid_x])
        s1d_ms = (time.perf_counter() - t0) * 1000.0
        assert np.array_equal(nt_arr, ref_data["temperature"]) and np.array_equal(np_arr, ref_data["pressure"])
        add_row(label, w_ms, dir_size_bytes(ncp), r_ms, s2d_ms, s1d_ms, 0.0, 0.0, "PASS (exact)")

    # Zarr v3
    for label, zp, w_ms in [
        ("Zarr v3 — C++ (raw, 1T)", zarr_cpp_raw_1t, t_zarr_cpp_raw_1t),
        ("Zarr v3 — C++ (raw, OpenMP)", zarr_cpp_raw_omp, t_zarr_cpp_raw_omp),
        ("Zarr v3 — C++ (gzip-5, 1T)", zarr_cpp_gz_1t, t_zarr_cpp_gz_1t),
        ("Zarr v3 — C++ (gzip-5, OpenMP)", zarr_cpp_gz_omp, t_zarr_cpp_gz_omp),
        ("Zarr v3 — Fortran (raw, 1T)", zarr_f90_raw_1t, t_zarr_f90_raw_1t),
        ("Zarr v3 — Fortran (raw, OpenMP)", zarr_f90_raw_omp, t_zarr_f90_raw_omp),
    ]:
        t0 = time.perf_counter()
        g = zarr.open_group(str(zp), mode="r")
        zt = np.asarray(g["temperature"][...])
        zp_arr = np.asarray(g["pressure"][...])
        r_ms = (time.perf_counter() - t0) * 1000.0
        t0 = time.perf_counter()
        g = zarr.open_group(str(zp), mode="r")
        _ = np.asarray(g["temperature"][mid_t, :, :])
        s2d_ms = (time.perf_counter() - t0) * 1000.0
        t0 = time.perf_counter()
        g = zarr.open_group(str(zp), mode="r")
        _ = np.asarray(g["temperature"][:, mid_y, mid_x])
        s1d_ms = (time.perf_counter() - t0) * 1000.0
        assert np.array_equal(zt, ref_data["temperature"]) and np.array_equal(zp_arr, ref_data["pressure"])
        add_row(label, w_ms, dir_size_bytes(zp), r_ms, s2d_ms, s1d_ms, 0.0, 0.0, "PASS (exact)")

    # GRIB2 codecs (decoded via ECMWF ecCodes)
    assert HAS_ECCODES, "Python `eccodes` package is required to benchmark CCSDS/PNG/JPEG2000 GRIB2 codecs"
    import eccodes  # type: ignore

    for label, _exe, gp, _extra in grib_runs:
        verify_with_eccodes_cli(gp, 2 * args.nt)

        t0 = time.perf_counter()
        msgs = read_grib2_messages(gp)
        r_ms = (time.perf_counter() - t0) * 1000.0

        # Single 2-D slice read (scan message headers to mid_t, decode only that 1 message)
        t0 = time.perf_counter()
        with open(gp, "rb") as f:
            for idx in range(mid_t + 1):
                gid = eccodes.codes_grib_new_from_file(f)
                if idx == mid_t:
                    _ = eccodes.codes_get_values(gid)
                eccodes.codes_release(gid)
        s2d_ms = (time.perf_counter() - t0) * 1000.0

        # 1-D time series across all nt temperature messages (must decode all nt messages)
        t0 = time.perf_counter()
        ts = np.empty(args.nt, dtype=np.float64)
        with open(gp, "rb") as f:
            for idx in range(args.nt):
                gid = eccodes.codes_grib_new_from_file(f)
                vals = eccodes.codes_get_values(gid)
                ts[idx] = vals[mid_y * args.nlon + mid_x]
                eccodes.codes_release(gid)
        s1d_ms = (time.perf_counter() - t0) * 1000.0

        temp_rec = np.stack([msgs[t]["values"] for t in range(args.nt)], axis=0)
        pres_rec = np.stack([msgs[args.nt + t]["values"] for t in range(args.nt)], axis=0)
        diff_t = np.abs(temp_rec - ref_data["temperature"].astype(np.float64))
        diff_p = np.abs(pres_rec - ref_data["pressure"])
        max_err = max(float(diff_t.max()), float(diff_p.max()))
        rmse = math.sqrt(float(np.mean(diff_t ** 2) + np.mean(diff_p ** 2)) / 2.0)
        add_row(label, grib_write_times[label], dir_size_bytes(gp), r_ms, s2d_ms, s1d_ms, max_err, rmse, "PASS (ecCodes)")

    # Cross-language SHA-256 parity checks
    h_s16_cpp = hashlib.sha256((work_dir / "grib_cpp_simple16.grib2").read_bytes()).hexdigest()
    h_s16_f90 = hashlib.sha256((work_dir / "grib_f90_simple16.grib2").read_bytes()).hexdigest()
    h_s24_cpp = hashlib.sha256((work_dir / "grib_cpp_simple24.grib2").read_bytes()).hexdigest()
    h_s24_f90 = hashlib.sha256((work_dir / "grib_f90_simple24.grib2").read_bytes()).hexdigest()
    h_ccsds_cpp = hashlib.sha256((work_dir / "grib_cpp_ccsds16.grib2").read_bytes()).hexdigest()
    h_ccsds_f90 = hashlib.sha256((work_dir / "grib_f90_ccsds16.grib2").read_bytes()).hexdigest()
    assert h_s16_cpp == h_s16_f90, "C++ vs Fortran GRIB2 Simple 16-bit mismatch!"
    assert h_s24_cpp == h_s24_f90, "C++ vs Fortran GRIB2 Simple 24-bit mismatch!"
    assert h_ccsds_cpp == h_ccsds_f90, "C++ vs Fortran GRIB2 CCSDS 16-bit mismatch!"

    cpp_chunk_files = [p for p in sorted((zarr_cpp_raw_omp / "temperature" / "c").rglob("*")) if p.is_file()]
    for cf in cpp_chunk_files:
        rel = cf.relative_to(zarr_cpp_raw_omp)
        assert cf.read_bytes() == (zarr_cpp_raw_1t / rel).read_bytes(), f"Zarr C++ 1T vs OpenMP mismatch: {rel}"
        assert cf.read_bytes() == (zarr_f90_raw_omp / rel).read_bytes(), f"Zarr C++ vs Fortran OpenMP mismatch: {rel}"
        assert cf.read_bytes() == (zarr_f90_raw_1t / rel).read_bytes(), f"Zarr C++ vs Fortran 1T mismatch: {rel}"

    lines = [
        "### Benchmark Configuration",
        f"- Grid: `time={args.nt}`, `lat={args.nlat}`, `lon={args.nlon}` (`{args.nt * args.nlat * args.nlon:,}` points/variable)",
        f"- Variables: `temperature` (`float32`), `pressure` (`float64`) — **{raw_mb:.2f} MB** uncompressed payload",
        f"- Zarr v3 chunk size: `{args.chunk_size}` along each axis; GRIB2 decoded via **ECMWF ecCodes**",
        "",
        "| Format / Implementation | Write (ms) | Write (MB/s) | Size (MB) | Ratio | Full Read (ms) | 2-D Slice (ms) | 1-D Time-Series (ms) | Max Abs Err | RMSE | Validation |",
        "| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :--- |",
    ]
    for r in rows:
        lines.append(
            f"| {r['name']} | {r['write_ms']:.1f} | {r['w_mbps']:.1f} | {r['size_mb']:.2f} | "
            f"{r['ratio']:.2f}x | {r['seq_read_ms']:.1f} | {r['slice_2d_ms']:.2f} | "
            f"{r['ts_1d_ms']:.2f} | {r['max_err']:.2e} | {r['rmse']:.2e} | {r['status']} |"
        )
    lines.extend([
        "",
        "### Cross-Language Binary Parity",
        f"- **Zarr v3 chunks (C++ vs Fortran)**: `PASS` — 100% byte-for-byte identical across all `{len(cpp_chunk_files)}` `temperature` chunks.",
        f"- **GRIB2 Simple 16-bit (C++ vs Fortran)**: `PASS` — identical SHA-256 (`{h_s16_cpp[:16]}...`).",
        f"- **GRIB2 Simple 24-bit (C++ vs Fortran)**: `PASS` — identical SHA-256 (`{h_s24_cpp[:16]}...`).",
        f"- **GRIB2 CCSDS/AEC 16-bit (C++ vs Fortran)**: `PASS` — identical SHA-256 (`{h_ccsds_cpp[:16]}...`).",
    ])

    report_text = "\n".join(lines) + "\n"
    print("\n" + report_text)

    if args.report:
        pathlib.Path(args.report).write_text(report_text, encoding="utf-8")
        print(f"Saved benchmark report to: {args.report}")


if __name__ == "__main__":
    main()
