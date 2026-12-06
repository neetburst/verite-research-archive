import argparse
import os
from pathlib import Path
import re
import subprocess

here = Path(__file__).resolve().parent
p = argparse.ArgumentParser(description="Build a Win9x OpenGL upload trace DLL from the exports of a supplied MiniGL.")
p.add_argument("minigl", type=Path, help="caller-supplied 32-bit Rendition MiniGL DLL")
p.add_argument("output", type=Path)
p.add_argument("--prefix", default="i686-w64-mingw32-", help="cross-tool name prefix, empty for an i686 MinGW shell")
p.add_argument("--tools", type=Path, help="optional directory containing i686 MinGW gcc, objdump and dlltool")
args = p.parse_args()
work = args.output.resolve()
work.mkdir(exist_ok=True, parents=True)
tool_dir = args.tools.resolve() if args.tools else None
environment = os.environ.copy()
if tool_dir:
    environment["PATH"] = str(tool_dir) + os.pathsep + environment.get("PATH", "")


def run(exe, *parameters, **kw):
    name = args.prefix + exe
    command = str(tool_dir / name) if tool_dir else name
    return subprocess.run([command, *map(str, parameters)], check=True, env=environment, **kw)


dump = run("objdump", "-p", args.minigl, capture_output=True, text=True).stdout
exports = re.findall(r"^\s*\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-f]+\s+(\w+)\s*$", dump, re.M)
if len(exports) < 300:
    raise SystemExit(f"Only {len(exports)} exports detected")
wrapped = {
    "glBindTexture": "trace_bind@8", "glPixelStorei": "trace_store@8",
    "glTexImage2D": "trace_image@36", "glTexSubImage2D": "trace_subimage@36",
    "glBlendFunc": "trace_blend@8", "wglSwapBuffers": "trace_swap@4", "SwapBuffers": "trace_gdi_swap@4",
    "wglGetProcAddress": "trace_proc@4",
}
if not wrapped.keys() <= set(exports):
    raise SystemExit(f"Missing exports: {wrapped.keys() - set(exports)}")
(work / "real.def").write_text('LIBRARY "2kmin.dll"\nEXPORTS\n' + "\n".join(exports) + "\n")
run("dlltool", "-d", work / "real.def", "-l", work / "real.a")
asm = [".text"]
defs = ["LIBRARY gltrace.dll", "EXPORTS"]
for name in exports:
    if name in wrapped:
        defs.append(f'  {name}="{wrapped[name]}"')
        continue
    asm.extend([f".globl _trace_{name}", f"_trace_{name}:", f"    jmp *__imp__{name}"])
    defs.append(f"  {name}=trace_{name}")
(work / "thunks.s").write_text("\n".join(asm) + "\n")
(work / "trace.def").write_text("\n".join(defs) + "\n")
run("gcc", "-Os", "-Wall", "-march=i486", "-fno-builtin", "-fno-stack-protector",
    "-fno-asynchronous-unwind-tables", "-DWINVER=0x0400", "-fno-ident", "-shared", "-nostdlib",
    "-Wl,-e,_DllMain@12,--major-os-version,4,--minor-os-version,0,--major-subsystem-version,4,--minor-subsystem-version,0",
    "-o", work / "GLTRACE.DLL", here / "minigl-upload-probe.c", work / "thunks.s",
    work / "trace.def", work / "real.a", "-lkernel32")
print(work / "GLTRACE.DLL")
