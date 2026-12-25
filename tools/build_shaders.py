"""build_shaders.py <glslang.exe>: compiles src/shaders into src/shaders/compiled.h, which is kept in Git so that a build needs no shader compiler."""
import pathlib
import struct
import subprocess
import sys
import tempfile

folder = pathlib.Path(__file__).resolve().parent.parent / "src" / "shaders"
out = ["#pragma once", "// Made by tools/build_shaders.py. Do not edit.",
       "// The grain and the sharpening in kGrade follow work by David Hoskins and by Advanced Micro Devices, both MIT licence. See THIRD_PARTY_NOTICES.md.",
       "#include <cstdint>", "", "namespace dolly::shaders {"]
for name in ("screen.vert", "smooth.frag", "shade.frag", "world.frag", "lens.frag", "fill.frag", "rays.frag", "glow.frag", "grade.frag"):
    with tempfile.TemporaryDirectory() as temp:
        made = pathlib.Path(temp) / "made"
        subprocess.run([sys.argv[1], "-V", "--target-env", "vulkan1.2", "-g0", "-Os", "-o", str(made), str(folder / name)], check=True, stdout=subprocess.DEVNULL)
        data = made.read_bytes()
    words = struct.unpack(f"<{len(data) // 4}I", data)
    out.append(f"inline constexpr std::uint32_t k{name.split('.')[0].capitalize()}[] = {{")
    out += ["    " + ", ".join(f"0x{w:x}" for w in words[i:i + 16]) + "," for i in range(0, len(words), 16)]
    out.append("};")
out += ["}  // namespace dolly::shaders", ""]
(folder / "compiled.h").write_text("\n".join(out), newline="\n")
