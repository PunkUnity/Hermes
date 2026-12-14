#!/usr/bin/env python3
"""Run Vulkan capture and synthetic HEVC encode/decode checks on the host."""

import argparse
from datetime import datetime, timezone
from fractions import Fraction
import json
import os
from pathlib import Path
import platform
import re
import resource
import shutil
import subprocess
import time


def read(path):
    try:
        return Path(path).read_text().strip()
    except OSError:
        return None


def device_info(node):
    device = Path("/sys/class/drm") / node.name / "device"
    driver = device / "driver"
    return {
        "node": str(node),
        "driver": driver.resolve().name if driver.is_symlink() else None,
        **{name: read(device / name) for name in ("vendor", "device", "revision")},
    }


def run(directory, label, command):
    print(label, flush=True)
    command = [str(arg) for arg in command]
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    started = time.monotonic()
    utc = datetime.now(timezone.utc).isoformat()
    log = directory / f"{label}.log"
    with log.open("w+") as output:
        try:
            result = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=output,
                                    stderr=subprocess.STDOUT, timeout=120, check=False)
            exit_code = result.returncode
        except (OSError, subprocess.TimeoutExpired) as error:
            output.write(f"\n{error}\n")
            exit_code = None
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    return {
        "started_utc": utc, "command": command, "exit_code": exit_code, "log": log.name,
        "elapsed_s": round(time.monotonic() - started, 3),
        "cpu_user_s": round(after.ru_utime - before.ru_utime, 3),
        "cpu_system_s": round(after.ru_stime - before.ru_stime, 3),
    }


def inspect_stream(data, mode, width, height):
    stream = next(iter(data.get("streams", [])), {})
    frame = next(iter(data.get("frames", [])), {})
    hdr = mode == "pq"
    expected = {
        "codec_name": "hevc", "width": width, "height": height,
        "profile": "Main 10" if hdr else "Main",
        "pix_fmt": "yuv420p10le" if hdr else "yuv420p", "color_range": "tv",
        "color_space": "bt2020nc" if hdr else "bt709",
        "color_transfer": "smpte2084" if hdr else "bt709",
        "color_primaries": "bt2020" if hdr else "bt709",
    }
    mismatches = {key: {"actual": stream.get(key), "expected": value}
                  for key, value in expected.items() if stream.get(key) != value}
    side_data = {entry.get("side_data_type"): entry for entry in frame.get("side_data_list", [])}
    if hdr:
        mastering = side_data.get("Mastering display metadata", {})
        light = side_data.get("Content light level metadata", {})
        mastering_values = {
            "red_x": "0.708", "red_y": "0.292", "green_x": "0.170", "green_y": "0.797",
            "blue_x": "0.131", "blue_y": "0.046", "white_point_x": "0.3127", "white_point_y": "0.3290",
            "min_luminance": "0.0001", "max_luminance": "1000",
        }
        hdr_fields = {"max_cll": (light.get("max_content"), 1000), "max_fall": (light.get("max_average"), 400)}
        for field, value in mastering_values.items():
            try:
                actual = str(Fraction(mastering[field]))
            except (KeyError, ValueError, ZeroDivisionError):
                actual = None
            hdr_fields[f"mastering_{field}"] = (actual, str(Fraction(value)))
        mismatches.update({key: {"actual": actual, "expected": required}
                           for key, (actual, required) in hdr_fields.items() if actual != required})
    return {"stream": stream, "first_frame_side_data": side_data, "mismatches": mismatches}


def encode_case(args, case, bundle):
    mode, width, height, fps = case
    label = f"hevc-{width}x{height}-{fps}-{mode}"
    path = args.output / f"{label}.hevc"
    frames = fps * args.seconds
    encode = run(args.output, f"{label}-encode", [bundle / "check_encode_input", args.render_node,
                 "hevc_vulkan", mode, width, height, fps, frames, bundle, path])
    result = {"target_fps": fps, "submitted_frames": frames, "encode": encode, "passed": False}
    if encode["exit_code"] != 0:
        return result
    probe = run(args.output, f"{label}-headers", ["ffprobe", "-v", "error", "-f", "hevc",
                "-read_intervals", "%+#1", "-show_streams", "-show_frames", "-of", "json", path])
    result["headers"] = probe
    if probe["exit_code"] == 0:
        try:
            result["bitstream"] = inspect_stream(json.loads(read(args.output / probe["log"])), mode, width, height)
        except (TypeError, ValueError) as error:
            result["header_error"] = str(error)
    decode = run(args.output, f"{label}-decode", ["ffmpeg", "-nostdin", "-v", "error", "-xerror", "-f", "hevc",
                 "-hwaccel", "none", "-i", path, "-progress", "pipe:1", "-nostats", "-f", "null", "-"])
    result["decode"] = decode
    counts = re.findall(r"^frame=(\d+)\s*$", read(args.output / decode["log"]) or "", re.MULTILINE)
    result["decoded_frames"] = int(counts[-1]) if counts else None
    speed = re.search(r"(\d+(?:\.\d+)?) submissions/s", read(args.output / encode["log"]) or "")
    result["unpaced_encode_fps_including_write"] = float(speed[1]) if speed else None
    result["meets_unpaced_target"] = bool(speed and float(speed[1]) >= fps)
    result["bitstream_verified"] = (result.get("bitstream", {}).get("mismatches") == {}
                                    and decode["exit_code"] == 0 and result["decoded_frames"] == frames)
    result["passed"] = result["meets_unpaced_target"] and result["bitstream_verified"]
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--render-node", type=Path, required=True, help="encoder GPU DRM render node")
    parser.add_argument("--capture-node", type=Path, help="active Hermes-KMS DRM render node")
    parser.add_argument("--bundle", type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument("--output", type=Path, required=True, help="new directory for logs and probe bitstreams")
    parser.add_argument("--matrix", choices=("smoke", "full"), default="smoke")
    parser.add_argument("--seconds", type=int, choices=range(1, 16), default=3, metavar="1–15")
    args = parser.parse_args()

    args.output = args.output.resolve()
    bundle = args.bundle.resolve()
    for filename in ("check_scanout_import", "check_encode_input", "nv12-buffer.spv", "p010-buffer.spv"):
        if not (bundle / filename).is_file():
            parser.error(f"missing {bundle / filename}. Build the probe bundle first.")
    for command in ("ffmpeg", "ffprobe"):
        if not shutil.which(command):
            parser.error(f"missing {command}")
    try:
        os.umask(0o077)
        args.output.mkdir(parents=True)
    except OSError as error:
        parser.error(str(error))

    cpu = re.search(r"^model name\s*:\s*(.+)$", read("/proc/cpuinfo") or "", re.MULTILINE)
    report = {
        "scope": "Import checks and synthetic GPU HEVC encode plus software bitstream decode",
        "live_stream_tested": False, "kernel": platform.release(),
        "hermes_kms_module_version": read("/sys/module/hermes_kms/version"),
        "cpu": cpu[1] if cpu else platform.machine(), "logical_cpus": os.cpu_count(),
        "encoder_device": device_info(args.render_node), "revision": read(bundle / "SOURCE_COMMIT"),
        "import_checks": {}, "encode_cases": [],
    }
    report["ffmpeg_inspector"] = run(args.output, "ffprobe-version", ["ffprobe", "-version"])
    for layout in ("XR24", "XB24", "XR30", "XB30"):
        report["import_checks"][layout] = run(args.output, f"import-{layout}",
                                              [bundle / "check_scanout_import", args.render_node, layout])
    if args.capture_node:
        report["capture_device"] = device_info(args.capture_node)
        report["import_checks"]["live"] = run(args.output, "import-live",
            [bundle / "check_scanout_import", args.render_node, "--hermes-kms", args.capture_node])
    else:
        report["import_checks"]["live"] = {"status": "skipped", "reason": "no active capture node specified"}
    sizes = [(1920, 1080)] if args.matrix == "smoke" else [(1920, 1080), (2560, 1440), (3840, 2160)]
    rates = [60] if args.matrix == "smoke" else [60, 120]
    for width, height in sizes:
        for fps in rates:
            for mode in ("sdr", "pq"):
                report["encode_cases"].append(encode_case(args, (mode, width, height, fps), bundle))
    (args.output / "summary.json").write_text(json.dumps(report, indent=2) + "\n")
    print(args.output / "summary.json")
    print("Live Vulkan streaming requires a separate moving-content test.")
    failed_import = any("exit_code" in result and result["exit_code"] != 0
                        for result in report["import_checks"].values())
    return int(failed_import or not all(case["passed"] for case in report["encode_cases"]))


if __name__ == "__main__":
    raise SystemExit(main())
