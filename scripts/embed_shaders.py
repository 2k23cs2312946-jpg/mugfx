#!/usr/bin/env python3
"""Compile Slang/GLSL shaders (or pack .spv) into a C header of ShaderBlob entries.

Usage examples:
  python3 scripts/embed_shaders.py -o build/gen/shaders_toon.h --prefix SH \
      --depfile build/gen/shaders_toon.d shaders/scene.slang shaders/sky.slang
  python3 scripts/embed_shaders.py -o src/internal/mui_shaders_spv.h --prefix MUI \
      --target-env vulkan1.1 shaders/ui.vert shaders/ui.frag
"""

import argparse
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

SLANG_STAGE_MAP = {
    "vertex": ("VERTEX", "vertex"),
    "fragment": ("FRAGMENT", "fragment"),
    "pixel": ("FRAGMENT", "fragment"),
    "compute": ("COMPUTE", "compute"),
    "amplification": ("TASK", "amplification"),
    "task": ("TASK", "amplification"),
    "mesh": ("MESH", "mesh"),
}

GLSL_EXT_STAGE = {
    ".vert": ("VERTEX", "VERT"),
    ".frag": ("FRAGMENT", "FRAG"),
    ".comp": ("COMPUTE", "COMP"),
}

# Matches [shader("stage")] optionally followed by [attr(...)] and a C-like function signature.
SLANG_ENTRY_RE = re.compile(
    r'\[\s*shader\s*\(\s*"([a-zA-Z_]+)"\s*\)\s*\]'
    r'(?:\s*\[[^\]]*\])*'
    r'\s*[A-Za-z_][A-Za-z0-9_<>,\s\*]*?\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(',
    re.MULTILINE,
)

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)


def sanitize_ident(text: str) -> str:
    return re.sub(r"[^A-Za-z0-9_]+", "_", text).strip("_").upper()


def strip_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.DOTALL)
    src = re.sub(r"//[^\n]*", "", src)
    return src


def collect_includes(path: pathlib.Path, seen: set[pathlib.Path]) -> None:
    resolved = path.resolve()
    if resolved in seen or not resolved.is_file():
        return
    seen.add(resolved)
    text = resolved.read_text(encoding="utf-8", errors="ignore")
    for inc in INCLUDE_RE.findall(text):
        cand = resolved.parent / inc
        if cand.is_file():
            collect_includes(cand, seen)


def compile_slang(src: pathlib.Path, entry: str, stage: str, tmp_dir: pathlib.Path, opt: str, extra_flags: list[str]) -> bytes:
    compiler = os.environ.get("SLANGC", "slangc")
    out_spv = tmp_dir / f"{src.stem}.{entry}.spv"
    cmd = [
        compiler,
        str(src),
        "-target", "spirv",
        "-entry", entry,
        "-stage", stage,
        f"-{opt}",
        "-matrix-layout-column-major",
        "-fvk-use-entrypoint-name",
        *extra_flags,
        "-o", str(out_spv),
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(f"embed_shaders: failed: {' '.join(cmd)}\n")
        if proc.stdout:
            sys.stderr.write(proc.stdout)
        if proc.stderr:
            sys.stderr.write(proc.stderr)
        sys.exit(proc.returncode)
    if proc.stderr:
        sys.stderr.write(proc.stderr)
    return out_spv.read_bytes()


def compile_glsl(src: pathlib.Path, tmp_dir: pathlib.Path, target_env: str) -> bytes:
    out_spv = tmp_dir / f"{src.name}.spv"
    cmd = ["glslangValidator", "-V", "--target-env", target_env, "-o", str(out_spv), str(src)]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(f"embed_shaders: failed: {' '.join(cmd)}\n")
        if proc.stdout:
            sys.stderr.write(proc.stdout)
        if proc.stderr:
            sys.stderr.write(proc.stderr)
        sys.exit(proc.returncode)
    return out_spv.read_bytes()


def emit_u32_array(sym: str, data: bytes) -> str:
    if len(data) < 20 or (len(data) & 3) != 0:
        raise ValueError(f"{sym}: invalid SPIR-V size {len(data)}")
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic != 0x07230203:
        raise ValueError(f"{sym}: bad SPIR-V magic 0x{magic:08x}")
    words = struct.unpack(f"<{len(data) // 4}I", data)
    lines = [f"static const uint32_t {sym}_SPV[] = {{"]
    for i in range(0, len(words), 8):
        chunk = ", ".join(f"0x{w:08x}u" for w in words[i : i + 8])
        lines.append(f"    {chunk},")
    lines.append("};")
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description="Compile/pack Vulkan shaders into a C header of ShaderBlob entries.")
    ap.add_argument("-o", "--output", required=True, help="Output C header path")
    ap.add_argument("--prefix", default="SH", help="Identifier prefix (default: SH)")
    ap.add_argument("--guard", default="", help="Include guard macro (auto-derived from output name if omitted)")
    ap.add_argument("--depfile", default="", help="Optional Make .d dependency file path")
    ap.add_argument("--opt", default="O2", help="Slang optimization level without leading '-' (default: O2)")
    ap.add_argument("--target-env", default="vulkan1.1", help="glslangValidator --target-env (default: vulkan1.1)")
    ap.add_argument("--slang-flag", action="append", default=[], help="Extra flag passed to slangc")
    ap.add_argument("--entry", action="append", default=[], help="Explicit entry as stage:name (for single .slang or .spv input)")
    ap.add_argument("--base-dir", default="", help="Format source_path relative to this directory")
    ap.add_argument("--keep-spv-dir", default="", help="Optional directory to also write raw .spv files into")
    ap.add_argument("inputs", nargs="+", help="Shader source files (.slang, .vert, .frag, .comp, .spv)")
    args = ap.parse_args()

    out_path = pathlib.Path(args.output)
    prefix = sanitize_ident(args.prefix)
    guard = sanitize_ident(args.guard) if args.guard else f"MUGFX_GEN_{sanitize_ident(out_path.name)}"
    base_dir = pathlib.Path(args.base_dir).resolve() if args.base_dir else None

    if args.entry and len(args.inputs) != 1:
        ap.error("--entry can only be used with a single input file")

    keep_dir = pathlib.Path(args.keep_spv_dir) if args.keep_spv_dir else None
    if keep_dir:
        keep_dir.mkdir(parents=True, exist_ok=True)

    deps: set[pathlib.Path] = set()
    entries_out: list[tuple[str, str, str, str, bytes]] = []  # (sym, stage_enum, entry, source_path, spv)

    with tempfile.TemporaryDirectory(prefix="mugfx_sh_") as td:
        tmp_dir = pathlib.Path(td)
        for raw_in in args.inputs:
            src = pathlib.Path(raw_in)
            if not src.is_file():
                sys.stderr.write(f"embed_shaders: missing input: {src}\n")
                return 1
            collect_includes(src, deps)

            rel_src = src.resolve().relative_to(base_dir).as_posix() if (base_dir and src.resolve().is_relative_to(base_dir)) else raw_in
            ext = src.suffix.lower()

            if ext == ".slang":
                if args.entry:
                    pairs = []
                    for spec in args.entry:
                        if ":" not in spec:
                            ap.error(f"invalid --entry '{spec}', expected stage:name")
                        st, nm = spec.split(":", 1)
                        pairs.append((st.lower(), nm))
                else:
                    cleaned = strip_comments(src.read_text(encoding="utf-8"))
                    pairs = [(m.group(1).lower(), m.group(2)) for m in SLANG_ENTRY_RE.finditer(cleaned)]
                    if not pairs:
                        sys.stderr.write(f"embed_shaders: no [shader(\"...\")] entry points found in {src}\n")
                        return 1

                for st_raw, entry_name in pairs:
                    if st_raw not in SLANG_STAGE_MAP:
                        sys.stderr.write(f"embed_shaders: unsupported Slang stage '{st_raw}' in {src}:{entry_name}\n")
                        return 1
                    stage_enum, slang_stage = SLANG_STAGE_MAP[st_raw]
                    spv = compile_slang(src, entry_name, slang_stage, tmp_dir, args.opt, args.slang_flag)
                    if keep_dir:
                        (keep_dir / f"{src.stem}.{entry_name}.spv").write_bytes(spv)
                    sym = f"{prefix}_{sanitize_ident(src.stem)}_{sanitize_ident(entry_name)}"
                    entries_out.append((sym, stage_enum, entry_name, rel_src, spv))

            elif ext in GLSL_EXT_STAGE:
                stage_enum, stage_short = GLSL_EXT_STAGE[ext]
                spv = compile_glsl(src, tmp_dir, args.target_env)
                if keep_dir:
                    (keep_dir / f"{src.name}.spv").write_bytes(spv)
                sym = f"{prefix}_{sanitize_ident(src.stem)}_{stage_short}"
                entries_out.append((sym, stage_enum, "main", rel_src, spv))

            elif ext == ".spv":
                if len(args.entry) != 1 or ":" not in args.entry[0]:
                    ap.error(".spv input requires --entry stage:name")
                st_raw, entry_name = args.entry[0].split(":", 1)
                if st_raw.lower() not in SLANG_STAGE_MAP:
                    sys.stderr.write(f"embed_shaders: unsupported stage '{st_raw}'\n")
                    return 1
                stage_enum, _ = SLANG_STAGE_MAP[st_raw.lower()]
                sym = f"{prefix}_{sanitize_ident(src.stem)}_{sanitize_ident(entry_name)}"
                entries_out.append((sym, stage_enum, entry_name, "", src.read_bytes()))

            else:
                sys.stderr.write(f"embed_shaders: unsupported shader extension '{ext}' ({src})\n")
                return 1

    # Check for identifier collisions early.
    seen_syms: set[str] = set()
    for sym, *_ in entries_out:
        if sym in seen_syms:
            sys.stderr.write(f"embed_shaders: duplicate symbol '{sym}'\n")
            return 1
        seen_syms.add(sym)

    parts = [
        "/* Generated by scripts/embed_shaders.py — do not edit by hand. */",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
    ]
    for sym, stage_enum, entry_name, rel_src, spv in entries_out:
        parts.append(emit_u32_array(sym, spv))
        src_literal = f'"{rel_src}"' if rel_src else "NULL"
        parts.append(
            f"#ifdef MU_SHADER_BLOB_DEFINED\n"
            f"static const ShaderBlob {sym} = {{\n"
            f"    .code        = {{ {sym}_SPV, (uint32_t)sizeof({sym}_SPV) }},\n"
            f"    .entry       = \"{entry_name}\",\n"
            f"    .stage       = STAGE_{stage_enum},\n"
            f"    .source_path = {src_literal},\n"
            f"}};\n"
            f"#endif"
        )
        parts.append("")
    parts.append(f"#endif /* {guard} */")
    content = "\n".join(parts) + "\n"

    out_path.parent.mkdir(parents=True, exist_ok=True)
    if not out_path.is_file() or out_path.read_text(encoding="utf-8") != content:
        out_path.write_text(content, encoding="utf-8")

    if args.depfile:
        dep_path = pathlib.Path(args.depfile)
        dep_path.parent.mkdir(parents=True, exist_ok=True)
        cwd = pathlib.Path.cwd().resolve()
        dep_strs = []
        for d in sorted(deps):
            try:
                dep_strs.append(d.relative_to(cwd).as_posix())
            except ValueError:
                dep_strs.append(d.as_posix())
        dep_text = f"{out_path.as_posix()}: {' '.join(dep_strs)}\n"
        for ds in dep_strs:
            dep_text += f"{ds}:\n"
        dep_path.write_text(dep_text, encoding="utf-8")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
