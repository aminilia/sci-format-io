#!/usr/bin/env python3
"""Verify WMO GRIB2 files across compression templates (5.0 Simple, 5.40 JPEG2000, 5.41 PNG, 5.42 CCSDS).

Performs:
1. Full decoding via ECMWF `eccodes` Python API when available (supports Simple, CCSDS, PNG, JPEG2000),
   with a pure-Python fallback decoder for Template 5.0 Simple Packing.
2. External CLI validation via ECMWF `grib_ls` when installed.
3. Exact error metrics (Max Abs Error, RMSE) vs source NetCDF-4 and theoretical packing bound 0.5 * 2^E.
4. Optional cross-language SHA-256 byte-for-byte parity check between C++ and Fortran GRIB2 outputs.
"""

import hashlib
import math
import pathlib
import shutil
import struct
import subprocess
import sys
from typing import Dict, List, Tuple

import numpy as np
from netCDF4 import Dataset

try:
    import eccodes  # type: ignore
    HAS_ECCODES = True
except Exception:
    HAS_ECCODES = False


def decode_grib_signed16(u: int) -> int:
    return -(u & 0x7FFF) if (u & 0x8000) else u


def decode_grib_signed32(u: int) -> int:
    return -(u & 0x7FFFFFFF) if (u & 0x80000000) else u


def unpack_bits_be(data: bytes, n_vals: int, nbits: int) -> np.ndarray:
    if nbits == 0 or n_vals == 0:
        return np.zeros(n_vals, dtype=np.uint32)
    bits = np.unpackbits(np.frombuffer(data, dtype=np.uint8))[: n_vals * nbits]
    bits = bits.reshape(n_vals, nbits)
    weights = (1 << np.arange(nbits - 1, -1, -1, dtype=np.uint32))
    return (bits.astype(np.uint32) * weights).sum(axis=1)


def read_grib2_eccodes(path: pathlib.Path) -> List[Dict]:
    """Decode any WMO GRIB2 template (Simple, CCSDS, PNG, JPEG2000) via ECMWF ecCodes."""
    messages: List[Dict] = []
    with open(path, "rb") as f:
        while True:
            gid = eccodes.codes_grib_new_from_file(f)
            if gid is None:
                break
            try:
                ni = int(eccodes.codes_get(gid, "Ni"))
                nj = int(eccodes.codes_get(gid, "Nj"))
                bpv = int(eccodes.codes_get(gid, "bitsPerValue"))
                bin_scale = int(eccodes.codes_get(gid, "binaryScaleFactor"))
                packing = str(eccodes.codes_get(gid, "packingType"))
                has_bmap = int(eccodes.codes_get(gid, "bitmapPresent")) == 1
                missing_val = float(eccodes.codes_get(gid, "missingValue"))
                vals = np.asarray(eccodes.codes_get_values(gid), dtype=np.float64)
                if has_bmap:
                    vals = np.where(vals == missing_val, np.nan, vals)
                messages.append({
                    "ni": ni,
                    "nj": nj,
                    "bits_per_value": bpv,
                    "E": bin_scale,
                    "packing": packing,
                    "values": vals.reshape(nj, ni),
                })
            finally:
                eccodes.codes_release(gid)
    return messages


def read_grib2_pure_python(path: pathlib.Path) -> List[Dict]:
    """Pure-Python WMO GRIB2 reader for Template 5.0 Simple Packing."""
    raw = path.read_bytes()
    pos = 0
    total = len(raw)
    messages: List[Dict] = []

    while pos < total:
        assert raw[pos : pos + 4] == b"GRIB", f"Expected 'GRIB' magic at offset {pos}"
        assert raw[pos + 7] == 2, f"Expected GRIB edition 2, got {raw[pos + 7]}"
        msg_len = struct.unpack(">Q", raw[pos + 8 : pos + 16])[0]
        msg_end = pos + msg_len
        assert raw[msg_end - 4 : msg_end] == b"7777", f"Missing '7777' trailer at {msg_end - 4}"

        cur = pos + 16
        meta: Dict = {"packing": "grid_simple"}
        bitmap_indicator = 255
        bitmap_bytes = b""
        data_bytes = b""

        while cur < msg_end - 4:
            sec_len, sec_num = struct.unpack(">IB", raw[cur : cur + 5])
            sec = raw[cur : cur + sec_len]
            if sec_num == 3:
                ni, nj = struct.unpack(">II", sec[30:38])
                meta.update({"ni": ni, "nj": nj})
            elif sec_num == 5:
                n_valid = struct.unpack(">I", sec[5:9])[0]
                tmpl = struct.unpack(">H", sec[9:11])[0]
                if tmpl != 0:
                    raise RuntimeError(
                        f"GRIB2 Template 5.{tmpl} requires Python `eccodes` package for decoding"
                    )
                ref_val = struct.unpack(">f", sec[11:15])[0]
                bin_scale = decode_grib_signed16(struct.unpack(">H", sec[15:17])[0])
                dec_scale = decode_grib_signed16(struct.unpack(">H", sec[17:19])[0])
                bpv = sec[19]
                meta.update({"n_valid": n_valid, "ref_val": ref_val, "E": bin_scale, "D": dec_scale, "bits_per_value": bpv})
            elif sec_num == 6:
                bitmap_indicator = sec[5]
                if bitmap_indicator == 0:
                    bitmap_bytes = sec[6:]
            elif sec_num == 7:
                data_bytes = sec[5:]
            cur += sec_len

        npts = meta["ni"] * meta["nj"]
        n_valid = meta["n_valid"]
        bpv = meta["bits_per_value"]
        scale_2e = math.ldexp(1.0, meta["E"])
        scale_10d = 10.0 ** meta["D"]

        if bpv == 0:
            unpacked = np.full(n_valid, meta["ref_val"] / scale_10d, dtype=np.float64)
        else:
            q = unpack_bits_be(data_bytes, n_valid, bpv)
            unpacked = (meta["ref_val"] + q.astype(np.float64) * scale_2e) / scale_10d

        if bitmap_indicator == 255:
            field = unpacked.reshape(meta["nj"], meta["ni"])
        else:
            bmask = np.unpackbits(np.frombuffer(bitmap_bytes, dtype=np.uint8))[:npts].astype(bool)
            flat = np.full(npts, np.nan, dtype=np.float64)
            flat[bmask] = unpacked
            field = flat.reshape(meta["nj"], meta["ni"])

        meta["values"] = field
        messages.append(meta)
        pos = msg_end

    return messages


def read_grib2_messages(path: pathlib.Path) -> List[Dict]:
    if HAS_ECCODES:
        return read_grib2_eccodes(path)
    return read_grib2_pure_python(path)


def collect_expected_slices(nc_path: pathlib.Path) -> List[Tuple[str, int, np.ndarray]]:
    expected: List[Tuple[str, int, np.ndarray]] = []
    with Dataset(str(nc_path), "r") as ds:
        lat_var = ds.variables.get("lat") or ds.variables.get("latitude")
        lon_var = ds.variables.get("lon") or ds.variables.get("longitude")
        nj, ni = len(lat_var), len(lon_var)
        for vname, var in ds.variables.items():
            if var.ndim not in (2, 3):
                continue
            if var.shape[-2] != nj or var.shape[-1] != ni:
                continue
            raw_var = var[...]
            if np.ma.isMaskedArray(raw_var):
                arr = np.ma.array(raw_var, dtype=np.float64).filled(np.nan)
            else:
                arr = np.asarray(raw_var, dtype=np.float64)
            if var.ndim == 2:
                expected.append((vname, 0, arr))
            else:
                for t in range(var.shape[0]):
                    expected.append((vname, t, arr[t]))
    return expected


def verify_with_eccodes_cli(grib_path: pathlib.Path, expected_count: int) -> None:
    grib_ls = shutil.which("grib_ls")
    if not grib_ls:
        return
    res = subprocess.run(
        [grib_ls, "-p", "edition,packingType,Ni,Nj,bitsPerValue,stepRange,shortName", str(grib_path)],
        capture_output=True,
        text=True,
        check=True,
    )
    assert f"{expected_count} of {expected_count} messages" in res.stdout, (
        f"ecCodes grib_ls did not report {expected_count} messages:\n{res.stdout}"
    )


def verify_grib2_file(nc_path: pathlib.Path, grib_path: pathlib.Path) -> Tuple[float, float]:
    print(f"\n=== Verifying GRIB2: {grib_path.name} ({grib_path.stat().st_size:,} bytes) ===")
    expected = collect_expected_slices(nc_path)
    verify_with_eccodes_cli(grib_path, len(expected))
    messages = read_grib2_messages(grib_path)

    assert len(messages) == len(expected), (
        f"Message count mismatch: got {len(messages)}, expected {len(expected)}"
    )

    overall_max_err = 0.0
    sq_err_sum = 0.0
    valid_count = 0

    for idx, ((vname, t_idx, exp_arr), msg) in enumerate(zip(expected, messages)):
        act_arr = msg["values"]
        assert act_arr.shape == exp_arr.shape, f"Shape mismatch at msg {idx}: {act_arr.shape} vs {exp_arr.shape}"

        exp_nan = np.isnan(exp_arr)
        act_nan = np.isnan(act_arr)
        assert np.array_equal(exp_nan, act_nan), f"Missing-value bitmap mismatch at msg {idx} ({vname}[{t_idx}])"

        valid = ~exp_nan
        diff = np.abs(act_arr[valid] - exp_arr[valid])
        max_err = float(diff.max()) if diff.size > 0 else 0.0

        bound = 0.5 * math.ldexp(1.0, msg["E"]) + 1e-5 * max(1.0, float(np.nanmax(np.abs(exp_arr))))
        assert max_err <= bound, (
            f"Packing error exceeded bound at msg {idx} ({vname}[{t_idx}]): "
            f"max_err={max_err:.6g} > bound={bound:.6g} (packing={msg['packing']}, bpv={msg['bits_per_value']}, E={msg['E']})"
        )

        overall_max_err = max(overall_max_err, max_err)
        sq_err_sum += float(np.sum(diff ** 2))
        valid_count += int(diff.size)

    overall_rmse = math.sqrt(sq_err_sum / valid_count) if valid_count > 0 else 0.0
    packing_type = messages[0]["packing"] if messages else "unknown"
    print(
        f"  [OK] {len(messages)} messages decoded ({packing_type}) | "
        f"Max Abs Error = {overall_max_err:.6g} | RMSE = {overall_rmse:.6g}"
    )
    return overall_max_err, overall_rmse


def sha256_file(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> None:
    if len(sys.argv) < 3:
        print("Usage: verify_grib2.py <input.nc> <file1.grib2> [<file2.grib2> ...] [--check-parity]")
        sys.exit(1)

    args = sys.argv[1:]
    check_parity = "--check-parity" in args
    args = [a for a in args if a != "--check-parity"]

    nc_path = pathlib.Path(args[0])
    grib_paths = [pathlib.Path(a) for a in args[1:]]

    for gp in grib_paths:
        verify_grib2_file(nc_path, gp)

    if check_parity and len(grib_paths) >= 2:
        hashes = [sha256_file(p) for p in grib_paths]
        base = hashes[0]
        for p, h in zip(grib_paths[1:], hashes[1:]):
            assert h == base, (
                f"Byte-for-byte parity mismatch between {grib_paths[0].name} ({base[:12]}) "
                f"and {p.name} ({h[:12]})!"
            )
        print(f"\n[OK] Exact byte-for-byte SHA-256 parity across all {len(grib_paths)} GRIB2 files: {base[:16]}...")

    print("\nAll GRIB2 verification checks passed!")


if __name__ == "__main__":
    main()
