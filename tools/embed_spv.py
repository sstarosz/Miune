#!/usr/bin/env python3
"""Compiles the Vulkan backend's GLSL shaders and embeds the SPIR-V as C++ headers.

Usage (from the repo root; needs glslangValidator from the Vulkan SDK on PATH):
    python tools/embed_spv.py

Writes src/backend/vulkan/shaders/*.spv.h. Re-run after editing a shader.
"""
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHADERS = os.path.join(ROOT, "src", "backend", "vulkan", "shaders")

# (symbol name, source file, extra glslang args, output header)
TARGETS = [
    ("miune2dVert", "miune2d.vert", [], "miune2d.vert.spv.h"),
    ("miuneMeshVert", "miune_mesh.vert", [], "miune_mesh.vert.spv.h"),
    ("miune2dFrag", "miune2d.frag", [], "miune2d.frag.spv.h"),
    ("miune2dFragDual", "miune2d.frag", ["-DMIUNE_DUAL_SOURCE"], "miune2d.frag.dual.spv.h"),
]


def embed(name: str, spirv: bytes, out_path: str) -> None:
    lines = [
        f"// Generated from {name} by tools/embed_spv.py - do not edit.",
        "#pragma once",
        "#include <cstdint>",
        "namespace miune { inline namespace v1 { namespace vkdetail {",
        f"inline constexpr std::uint32_t {name}Spv[] = {{",
    ]
    for i in range(0, len(spirv), 32):
        words = []
        for w in range(i, min(i + 32, len(spirv)), 4):
            words.append("0x%08xu" % struct.unpack("<I", spirv[w:w + 4].ljust(4, b"\0"))[0])
        lines.append("    " + ", ".join(words) + ",")
    lines += ["};", f"inline constexpr std::size_t {name}SpvSize = sizeof({name}Spv);", "} } }"]
    with open(out_path, "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def main() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        for name, src, args, out in TARGETS:
            spv = os.path.join(tmp, name + ".spv")
            cmd = ["glslangValidator", "-V", *args, "-o", spv, os.path.join(SHADERS, src)]
            if subprocess.call(cmd) != 0:
                print(f"failed: {' '.join(cmd)}", file=sys.stderr)
                return 1
            with open(spv, "rb") as f:
                embed(name, f.read(), os.path.join(SHADERS, out))
            print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
