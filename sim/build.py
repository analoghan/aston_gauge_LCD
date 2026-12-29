#!/usr/bin/env python3
"""Builds the gauge preview: the sketch's own code compiled to WebAssembly (Emscripten), for the AstoCAN Config
app's gauge preview page.

    python3 sim/build.py [--app PATH]     build once (needs emcc: brew install emscripten)
    python3 sim/build.py --watch          edit without the gauge: opens the preview in the browser and rebuilds
                                          whenever a sketch file is saved; the page reloads itself, or shows
                                          the compiler's errors
    python3 sim/build.py --out DIR        build once into DIR (the AstoCAN Config firmware editor does this)

The firmware files are used unchanged: the sketch (.ino), Screens.cpp, the fonts and the images are copied
into sim/.build/src next to the stand-ins in sim/hw (display, CAN, I/O expander, NVS, FreeRTOS, CanConf), with
the function prototypes the Arduino IDE would add. LVGL and lv_conf.h come from the Arduino libraries folder,
as for the gauge. Output: sim/.build/gaugesim.js + gaugesim.wasm, copied to the app's
app/astocan/web/static/gaugesim/ (default app: ~/Documents/AstoCANConfig).
"""
import argparse
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import time
import urllib.request
import webbrowser
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SIM = Path(__file__).resolve().parent
SKETCH = SIM.parent
LIBS = Path(os.environ.get("ARDUINO_LIBS", Path.home() / "Documents/Arduino/libraries"))
LVGL = LIBS / "lvgl"
BUILD = SIM / ".build"
SRC = BUILD / "src"
OBJ = BUILD / "obj"
INO = next(SKETCH.glob("*.ino"))

EXPORTS = ["sim_start", "sim_set_advance", "sim_advance", "sim_millis", "sim_restart_requested", "sim_fb",
           "sim_fb_serial", "sim_backlight", "sim_can_rx", "sim_set_buttons", "sim_set_ota", "sim_set_reset_reason", "sim_serial_input",
           "sim_serial_take", "sim_command", "sim_prefs_dump", "sim_prefs_load", "malloc", "free"]

FUNC = re.compile(r"^(?!extern\b|typedef\b|return\b|else\b|if\b|for\b|while\b|switch\b|case\b|#)"
                  r"((?:static\s+|inline\s+)*[A-Za-z_][\w:<>\s\*&]*?[\s\*&])(\w+)\s*\(([^;{}()]*)\)\s*(\{.*)?$")


def prototypes(text: str):
    """Top-level function definitions -> (prototypes, line of the first one), like the Arduino IDE's."""
    lines = text.split("\n")
    protos, first, depth = [], None, 0
    for i, line in enumerate(lines):
        if depth == 0:
            m = FUNC.match(line)
            nxt = lines[i + 1].strip() if i + 1 < len(lines) else ""
            if m and (m.group(4) or nxt.startswith("{")):
                ret, name, args = m.group(1).strip(), m.group(2), m.group(3).strip()
                protos.append(f"{ret} {name}({args});")
                if first is None:
                    first = i
        # brace depth outside strings/chars/comments (good enough for this sketch)
        code = re.sub(r'"(\\.|[^"\\])*"|\'(\\.|[^\'\\])*\'|//.*$', "", line)
        depth += code.count("{") - code.count("}")
    return protos, first


def prepare():
    if SRC.exists():
        shutil.rmtree(SRC)
    SRC.mkdir(parents=True)
    for name in ["Screens.cpp", "Screens.h", "Layout.h", "RestartLog.h", "Graph.h", "WifiHome.h"] + [p.name for p in SKETCH.glob("aston_*.c")]:
        shutil.copy2(SKETCH / name, SRC / name)
    shutil.copytree(SKETCH / "images", SRC / "images")
    shutil.copytree(SIM / "hw", SRC, dirs_exist_ok=True)
    text = INO.read_text(encoding="utf-8")
    protos, first = prototypes(text)
    lines = text.split("\n")
    lines.insert(first, "// ---- prototypes (as the Arduino IDE adds them) ----\n" + "\n".join(protos) + f"\n#line {first + 1}")
    (SRC / "sketch.cpp").write_text("#include <Arduino.h>\n#line 1 \"" + INO.name + "\"\n" + "\n".join(lines), encoding="utf-8")
    print(f"sketch: {INO.name}, {len(protos)} prototypes before line {first + 1}")


class BuildError(Exception):
    pass


DIAG = re.compile(r"^\S+:\d+:(?:\d+:)? (fatal error|error|warning|note): ")


def errors_only(text: str) -> str:
    """The compiler's errors with their code excerpts and notes, without the warnings around them (LVGL's deprecation
    warnings alone fill pages, and would push the one error out of sight)."""
    out, keep, included = [], True, []
    for line in text.splitlines():
        if line.startswith("In file included from"):      # the include chain printed before a message:
            included.append(line)                         # kept only if that message is kept
            continue
        m = DIAG.match(line)
        if m:
            keep = m.group(1) != "warning" and not (m.group(1) == "note" and not keep)
            if keep:
                out += included
            included = []
        elif re.match(r"^\d+ (warnings?|errors?)( and \d+ errors?)? generated\.$", line):
            continue
        if keep:
            out.append(line)
    return "\n".join(out).strip() or text.strip()


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        raise BuildError(errors_only((r.stdout + r.stderr).replace(str(SRC) + "/", "")))
    return r.stderr


def compile_all():
    common = ["-O2", "-DLV_CONF_INCLUDE_SIMPLE", f"-I{LIBS}", f"-I{LVGL}", f"-I{LVGL / 'src'}", f"-I{SRC}"]
    jobs = []
    for c in sorted((LVGL / "src").rglob("*.c")):
        o = OBJ / "lvgl" / (str(c.relative_to(LVGL / "src")).replace("/", "_") + ".o")
        if not o.exists() or o.stat().st_mtime < max(c.stat().st_mtime, (LIBS / "lv_conf.h").stat().st_mtime):
            jobs.append(["emcc", *common, "-c", str(c), "-o", str(o)])
    # The sketch's files change, so always rebuild them
    for c in sorted(list(SRC.glob("*.c")) + list(SRC.glob("*.cpp"))):
        o = OBJ / "sketch" / (c.name + ".o")
        lang = ["-std=gnu++17", "-Wno-c++11-narrowing"] if c.suffix == ".cpp" else []
        jobs.append(["emcc", *common, *lang, "-c", str(c), "-o", str(o)])
    for d in ("lvgl", "sketch"):
        (OBJ / d).mkdir(parents=True, exist_ok=True)
    print(f"compiling {len(jobs)} files")
    with ThreadPoolExecutor(os.cpu_count() or 4) as ex:
        warnings = [w for w in ex.map(run, jobs) if w.strip()]
    for w in warnings:
        if "sketch" in w or "/src/" in w and "lvgl" not in w:
            sys.stderr.write(w)


def link():
    objs = sorted(str(p) for p in OBJ.rglob("*.o"))
    out = BUILD / "gaugesim.js"
    run(["em++", "-O2", *objs, "-o", str(out),
         "-sASYNCIFY", "-sASYNCIFY_IGNORE_INDIRECT=1", '-sASYNCIFY_ADD=["dynCall_vi","sim_task_entry"]',
         "-sMODULARIZE", "-sEXPORT_NAME=GaugeSim", "-sENVIRONMENT=web,node", "-sALLOW_MEMORY_GROWTH",
         "-sINITIAL_MEMORY=33554432", "-sSTACK_SIZE=1048576",
         "-sEXPORTED_FUNCTIONS=" + ",".join("_" + e for e in EXPORTS),
         "-sEXPORTED_RUNTIME_METHODS=UTF8ToString,stringToNewUTF8,HEAPU8"])
    return out


def build(dest):
    """One build. Returns (ok, message); on success the preview is copied to dest (unless None)."""
    t0 = time.time()
    try:
        prepare()
        compile_all()
        out = link()
    except BuildError as e:
        return False, str(e)
    except (OSError, ValueError, StopIteration) as e:     # e.g. a file missing while it's being saved
        return False, f"{type(e).__name__}: {e}"
    wasm = out.with_suffix(".wasm")
    version = re.search(r'FW_VERSION_STR "([^"]+)"', INO.read_text()).group(1)
    msg = f"built firmware {version} in {time.time() - t0:.1f} s ({wasm.stat().st_size // 1024} KB)"
    if dest:
        dest.mkdir(parents=True, exist_ok=True)
        for f in (out, wasm):
            shutil.copy2(f, dest / f.name)
        (dest / "VERSION").write_text(version + "\n")
    return True, msg


def write_status(dest, ok, msg):
    """BUILD.json next to the preview: the preview page reloads when its stamp changes, or shows the error."""
    if dest:
        dest.mkdir(parents=True, exist_ok=True)
        (dest / "BUILD.json").write_text(json.dumps({"stamp": time.time(), "ok": ok, "message": msg[:20000]}))


def watched():
    """The files a rebuild depends on, with their modification times."""
    files = [*SKETCH.glob("*.ino"), *SKETCH.glob("*.cpp"), *SKETCH.glob("*.h"), *SKETCH.glob("*.c"),
             *(SKETCH / "images").rglob("*"), *(SIM / "hw").rglob("*"), LIBS / "lv_conf.h"]
    out = {}
    for f in files:
        try:
            if f.is_file():
                out[f] = f.stat().st_mtime
        except OSError:
            pass
    return out


def serve(app: Path, browser: bool = True):
    """The AstoCAN Config app's server, from its source folder, with the preview open in the browser."""
    with socket.socket() as so:
        so.bind(("127.0.0.1", 0))
        port = so.getsockname()[1]
    proc = subprocess.Popen([sys.executable, "-m", "astocan", "serve", "--port", str(port)], cwd=app / "app")
    url = f"http://127.0.0.1:{port}/gauge-preview/"
    for _ in range(50):
        try:
            urllib.request.urlopen(url, timeout=0.5).close()
            break
        except OSError:
            time.sleep(0.1)
    if browser:
        webbrowser.open(url)
    print(f"preview: {url}", flush=True)
    return proc


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--app", default=str(Path.home() / "Documents/AstoCANConfig"),
                    help="AstoCAN Config folder to copy the preview into ('' = don't copy)")
    ap.add_argument("--watch", action="store_true",
                    help="rebuild whenever a sketch file is saved, with the preview open in the browser (Ctrl-C stops)")
    ap.add_argument("--out", help="copy the preview into this folder instead (the app's firmware editor uses this)")
    ap.add_argument("--no-browser", action="store_true", help="with --watch: don't open the browser")
    a = ap.parse_args()
    if not shutil.which("emcc"):
        raise SystemExit("emcc not found: brew install emscripten")
    dest = Path(a.out) if a.out else Path(a.app) / "app/astocan/web/static/gaugesim" if a.app else None

    ok, msg = build(dest)
    write_status(dest, ok, msg)
    print(msg if ok else "BUILD FAILED\n" + msg, flush=True)
    if not a.watch:
        if dest and ok:
            print(f"copied to {dest}")
        raise SystemExit(0 if ok else 1)

    if not dest or a.out:
        raise SystemExit("--watch needs --app (the preview page lives in AstoCAN Config)")
    proc = serve(Path(a.app), not a.no_browser)
    print("watching the sketch: save a file to rebuild (Ctrl-C stops)", flush=True)
    seen = watched()
    try:
        while True:
            time.sleep(0.5)
            now = watched()
            if now == seen:
                continue
            time.sleep(0.3)                     # let an editor finish saving
            prev, seen = seen, watched()
            changed = sorted({f.name for f in set(prev) | set(seen) if prev.get(f) != seen.get(f)})
            print(f"\nchanged: {', '.join(changed) or 'files'}; rebuilding...", flush=True)
            ok, msg = build(dest)
            write_status(dest, ok, msg)
            print(msg if ok else "BUILD FAILED\n" + msg, flush=True)
    except KeyboardInterrupt:
        print("\nstopped")
    finally:
        proc.terminate()


if __name__ == "__main__":
    main()
