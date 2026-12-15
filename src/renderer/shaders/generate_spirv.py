#!/usr/bin/env python3
"""Regenerate the preview shader header with glslangValidator and spirv-val."""

from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory


def main() -> None:
    source = Path(__file__).resolve().parent
    header = [
        "// Generated with generate_spirv.py from the adjacent GLSL files.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace snes2dhd::renderer::shaders {",
        "",
    ]
    with TemporaryDirectory() as temporary:
        bytecode = Path(temporary) / "shader.spv"
        for name, filename in (
            ("SceneVertex", "preview_scene.vert"),
            ("SceneFragment", "preview_scene.frag"),
            ("BloomFragment", "preview_bloom.frag"),
            ("PostVertex", "preview_post.vert"),
            ("PostFragment", "preview_post.frag"),
        ):
            subprocess.run(
                ["glslangValidator", "-V", "--target-env", "vulkan1.0", "-Os", "-g0", "-o", bytecode, source / filename],
                check=True,
            )
            subprocess.run(["spirv-val", "--target-env", "vulkan1.0", bytecode], check=True)
            code = bytecode.read_bytes()
            words = struct.unpack(f"<{len(code) // 4}I", code)
            header.append(f"inline constexpr std::uint32_t {name}[] = {{")
            for i in range(0, len(words), 8):
                header.append("  " + ", ".join(f"0x{word:08x}u" for word in words[i : i + 8]) + ",")
            header.extend(("};", ""))
    header.extend(("}  // namespace snes2dhd::renderer::shaders", ""))
    (source / "preview_spirv.hpp").write_text("\n".join(header), encoding="ascii")


if __name__ == "__main__":
    main()
