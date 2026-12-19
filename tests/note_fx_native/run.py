#!/usr/bin/env python3
"""Build the JUCE-free LYNX Note FX regression harness from this source snapshot."""
import argparse, concurrent.futures, os, pathlib, re, shlex, subprocess, sys
HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build-dir", type=pathlib.Path, default=ROOT / "build-note-fx-native")
parser.add_argument("--jobs", type=int, default=min(3, os.cpu_count() or 1))
parser.add_argument("--compiler", default=os.environ.get("CXX", "g++"))
args = parser.parse_args()
build = args.build_dir.resolve()
build.mkdir(parents=True, exist_ok=True)
compiler = shlex.split(args.compiler)
if not compiler:
    parser.error("compiler must be provided")
# The source snapshot has no FL parser or embedded scripting runtime. Use
# the actual Vfx.cpp, stubbing only those two unrelated integration paths.
# Fail on drift instead of silently generating a different translation unit.
source = (ROOT / "src/core/Vfx.cpp").read_text(encoding="utf-8")
source, n = re.subn(r'^#include "flp/Flp.h"\n', '', source, flags=re.M)
if n != 1:
    raise RuntimeError("expected exactly one FL parser include")
start = source.index("std::optional<std::vector<std::uint8_t>> stateFromFlPreset (")
end = source.index("// ---------------------------------------------------------------------------------------------------------------", start)
source = source[:start] + "std::optional<std::vector<std::uint8_t>> stateFromFlPreset (const std::vector<std::uint8_t>&, Kind) { return {}; }\n\n" + source[end:]
old = "case Kind::script: return script::makeProcessor (fl);"
if source.count(old) != 1:
    raise RuntimeError("expected exactly one scripting factory")
source = source.replace(old, "case Kind::script: break;")
generated = build / "VfxNativeFixture.cpp"
generated.write_text(source, encoding="utf-8")
core = ROOT / "src/core"
sources = [HERE / "main.cpp", generated, HERE / "graph_fixture.cpp", HERE / "rack_fixture.cpp"]
sources += [core / (name + ".cpp") for name in (
    "VfxArp", "VfxNoteRange", "VfxTiming", "VfxGenerative", "VfxModulation",
    "VfxMatrix", "VfxSequencer", "Rack", "Song", "NoteTools", "FlSynths",
    "MidiGenerate", "FlSytrus", "Patcher", "Pdc", "Layer", "Scheduler", "Groove")]
flags = ["-std=c++23", "-O1", "-ffunction-sections", "-fdata-sections", "-ffp-contract=off",
         "-I" + str(ROOT / "src"), "-I" + str(ROOT / "tests")]
def run(cmd):
    subprocess.run([str(x) for x in cmd], check=True)

def compile_one(src):
    obj = build / (src.stem + ".o")
    run(compiler + flags + ["-c", src, "-o", obj])
    return obj

with concurrent.futures.ThreadPoolExecutor(max_workers=max(1,args.jobs)) as pool:
    objects = list(pool.map(compile_one, sources))
suffix = ".exe" if os.name == "nt" else ""
exe = build / ("note-fx-tests" + suffix)
dead_strip = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
run(compiler + objects + [dead_strip, "-o", exe])
run([exe])
for name in ("PerformanceDashboardTests", "PerformanceDashboardV3Tests", "PerformanceDashboardV4Tests", "PerformanceMixerTests"):
    exe = build / (name + suffix)
    run(compiler + flags + [ROOT / "tests" / (name + ".cpp"), dead_strip, "-o", exe])
    run([exe])
