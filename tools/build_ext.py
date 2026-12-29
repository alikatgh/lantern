#!/usr/bin/env python3
"""Compile a portable C/C++ Lantern/Wick 0.8 extension (.cpp/.c) into a
freestanding, App-Store-safe .wasm module for bundling inside .lant cartridges.

Usage:
  python3 tools/build_ext.py examples/cpp_ext/locomotion_ext.cpp -o ext/locomotion.wasm [--wasi-sdk /path/to/wasi-sdk]
"""
from __future__ import annotations
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

LANTERN_ROOT = Path(__file__).resolve().parent.parent
SDK_DIR = LANTERN_ROOT / "sdk"


def find_compiler(wasi_sdk: Path | None) -> tuple[str, list[str]]:
    if wasi_sdk:
        cc = wasi_sdk / "bin/clang++"
        if cc.is_file():
            return str(cc), ["--target=wasm32-unknown-unknown"]
    env_sdk = os.environ.get("WASI_SDK_PATH")
    if env_sdk:
        cc = Path(env_sdk) / "bin/clang++"
        if cc.is_file():
            return str(cc), ["--target=wasm32-unknown-unknown"]
    for cand in ("clang++", "/opt/homebrew/opt/llvm/bin/clang++"):
        if shutil.which(cand):
            return cand, ["--target=wasm32-unknown-unknown"]
    sys.exit("No wasm32-capable clang++ found. Pass --wasi-sdk or set WASI_SDK_PATH.")


def main() -> None:
    p = argparse.ArgumentParser(description="Build a C++ -> .wasm Wick 0.8 extension")
    p.add_argument("source", type=Path, help="Input .cpp or .c source file")
    p.add_argument("-o", "--output", type=Path, required=True, help="Output .wasm path")
    p.add_argument("--wasi-sdk", type=Path, default=None, help="Path to WASI SDK")
    args = p.parse_args()

    cc, target_flags = find_compiler(args.wasi_sdk)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        cc,
        *target_flags,
        "-std=c++20",
        "-O2",
        "-nostdlib",
        "-fno-exceptions",
        "-fno-rtti",
        f"-I{SDK_DIR}",
        "-Wl,--no-entry",
        "-Wl,--export-dynamic",
        "-Wl,--allow-undefined",
        "-Wl,--strip-all",
        str(args.source),
        "-o",
        str(args.output),
    ]
    subprocess.run(cmd, check=True)
    print(f"Built portable Wick 0.8 extension: {args.output} ({args.output.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
