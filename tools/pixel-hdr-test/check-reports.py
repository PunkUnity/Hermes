#!/usr/bin/env python3
"""Check the SDR, HDR10, and SDR reconnect reports from the Pixel test."""

import argparse
import re
from pathlib import Path


PIXEL_BUILD = "9a063da"


def check_report(path, hdr):
    report = path.read_text(encoding="utf-8-sig")
    parts = re.split(r"^== ([^\n]+)\n", report, flags=re.MULTILINE)
    sections = dict(zip(parts[1::2], parts[2::2]))

    def field(section, pattern, label):
        value = re.search(pattern, sections.get(section, ""), re.MULTILINE)
        if not value:
            raise ValueError(f"missing {label}")
        return value.group(1)

    version = field("Client", r"^ +version +(.+)$", "client build")
    if f"({PIXEL_BUILD})" not in version:
        raise ValueError(f"expected test build {PIXEL_BUILD}, found {version}")

    expected = str(hdr).lower()
    setting = field("Settings", r"^ +HDR +(true|false)$", "HDR setting")
    video = field("Negotiated", r"^ +video +(.+)$", "negotiated video")
    if setting != expected or f"ten_bit: {expected}" not in video or "codec: Hevc," not in video:
        raise ValueError(f"expected HDR {expected} and HEVC with ten_bit: {expected}")

    modes = re.findall(r"host HDR mode: (true|false)", sections.get("Events", ""))
    if not modes or modes[-1] != expected:
        raise ValueError(f"expected the host to report HDR {expected}")

    capture = field("Hermes stream", r"^ +capture +(display .+ via kms.*)$", "Hermes-KMS capture")
    if not re.search(r"\[HERMES-\d+\]", capture):
        raise ValueError("the stream did not capture a Hermes virtual display")

    field("Summary", r"^ +Result: (disconnected by the user)$", "normal disconnect")
    releases = re.findall(r"\| Direct release +([\d.]+) fps", sections.get("Statistics (per second)", ""))
    if len(releases) < 10 or not all(float(fps) > 0 for fps in releases[-3:]):
        raise ValueError("run the stream longer with motion through the final seconds")

    log = next((body for name, body in sections.items() if name.startswith("Log (")), "")
    colour = re.findall(
        r"MediaCodec output: [^\n]*standard Some\((\d+)\), transfer Some\((\d+)\) \(direct\)",
        log,
    )
    # Android uses 6 for BT.2020 and 6 for ST2084 (PQ).
    if colour and ((colour[-1] == ("6", "6")) != hdr):
        raise ValueError(f"the last decoded colour standard and transfer were {colour[-1]}")

    resolution = field("Settings", r"^ +resolution +(.+)$", "stream mode")
    return resolution, bool(colour)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reports", type=Path, nargs=3, metavar="REPORT",
                        help="SDR baseline, HDR10, and SDR reconnect, in that order")
    args = parser.parse_args()
    resolutions = []
    failed = False
    for name, hdr, path in zip(("SDR baseline", "HDR10", "SDR reconnect"), (False, True, False), args.reports):
        try:
            mode, pixel_colour = check_report(path, hdr)
        except (OSError, ValueError) as error:
            print(f"FAIL {name} — {error}")
            failed = True
        else:
            resolutions.append(mode)
            detail = "Pixel colour confirmed" if pixel_colour else "Pixel colour tags unavailable"
            print(f"PASS {name} — {mode}, host mode confirmed, {detail}")

    if len(set(resolutions)) > 1:
        print("FAIL Stream mode differed between runs.")
        failed = True
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
