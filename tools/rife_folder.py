"""Assembles _bin\\RIFE, the folder of the RIFE zip that goes beside the 64-bit filter.

RIFE (Source/FrameGen/rife/RifeGenerator.cpp) needs ONNX Runtime with DirectML, the C++ runtime
ONNX Runtime is built against, and its models, none of which is in the filter's own zip: 37 MB of
runtime for a generator meant for GPUs well above an RTX 4060. build_mpcvr.cmd makes the RIFE zip
from this folder when it is there.

What it takes, none of it in git:
- onnxruntime.dll and DirectML.dll from external\\onnxruntime, where tools\\dlssnr_probe\\build.cmd
  takes them for the harness (the NuGet packages Microsoft.ML.OnnxRuntime.DirectML and
  Microsoft.AI.DirectML), with their licences and third-party notices;
- msvcp140.dll, vcruntime140.dll and vcruntime140_1.dll, the C++ runtime ONNX Runtime imports, from
  the Visual Studio installed (VC\\Redist\\MSVC, Microsoft's redistributable files), so that the
  folder runs on a PC without the Visual C++ Redistributable;
- the models rife_convert.py makes, from tools\\dlssnr_probe\\models\\rife: those
  CRifeGenerator::ModelFile names, read from its source so that the two cannot part.
And from git: RIFE's licence (Source\\FrameGen\\rife\\RIFE-LICENSE.txt) and ONNX Runtime's C headers'
(Source\\FrameGen\\rife\\ort\\LICENSE.txt is the same MIT text as the runtime's own).
Never NVIDIA's TensorRT for RTX, which its licence keeps out of a free program's zip: the folder's
README says where the user takes it.

python tools\\rife_folder.py       assembles the folder, and says what is missing
"""
import glob
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "_bin", "RIFE")
ORT = os.path.join(ROOT, "external", "onnxruntime", "onnxruntime")
DML = os.path.join(ROOT, "external", "onnxruntime", "directml")
MODELS = os.path.join(ROOT, "tools", "dlssnr_probe", "models", "rife")
GENERATOR = os.path.join(ROOT, "Source", "FrameGen", "rife", "RifeGenerator.cpp")
RIFE_LICENSE = os.path.join(ROOT, "Source", "FrameGen", "rife", "RIFE-LICENSE.txt")
CRT = ("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")

README = """RIFE for MPC Video Renderer Plus
================================

This folder goes beside MpcVideoRenderer64.ax, the 64-bit filter: three entries of the frame
generation (Frame generation tab) look for a folder named RIFE there. The 32-bit filter runs none.
- "OccFGv3 + RIFE", since 3.9, and "OccFGv2 + RIFE", since 3.7: the network finds the motion on a
  smaller picture, and OccFGv3 or OccFGv2 makes the frame from it, or alone where the motion comes
  too late.
- "RIFE" ("RIFE (EchoFG when late)" until 3.8): the network makes the frame, for GPUs well above an
  RTX 4060. Each one it has not made by its refresh is EchoFG's.
The statistics (Ctrl+J) say how many it answered for in time and what one costs it.

What is in it:
- {models}:
  RIFE 4.26 (Practical-RIFE, by hzwer, MIT licence: licenses\\RIFE-LICENSE.txt), as the vs-mlrt
  project exports it to ONNX, converted by the filter's rife_convert.py to half floats and to give
  the motion it finds, from which the filter makes the picture. Above 2560x1440 the network works
  at half the pictures' size, as Practical-RIFE's scale 0.5 does for 4K.
- onnxruntime.dll: ONNX Runtime {ort} with DirectML (Microsoft, MIT licence:
  licenses\\onnxruntime-LICENSE.txt and onnxruntime-ThirdPartyNotices.txt).
- DirectML.dll: DirectML {dml} (Microsoft; its terms: licenses\\DirectML-LICENSE.txt and
  DirectML-ThirdPartyNotices.txt).
- msvcp140.dll, vcruntime140.dll, vcruntime140_1.dll: the Microsoft Visual C++ runtime {crt},
  which ONNX Runtime needs, Microsoft's redistributable files.

NVIDIA's TensorRT for RTX is not in it, its licence NVIDIA's: put in this folder, the network runs
on it instead of DirectML (RTX 30 and later, a driver with CUDA 12). It is the package
onnxruntime-ep-nv-tensorrt-rtx-cu12 on pypi.org: its .whl file is a zip, and its folder
onnxruntime_ep_nv_tensorrt_rtx goes here as it is. The statistics' RIFE line names the one running.
"""


def fail(why):
    sys.exit(f"rife_folder: {why}")


def nuspec_version(folder):
    for path in glob.glob(os.path.join(folder, "*.nuspec")):
        m = re.search(r"<version>([^<]+)</version>", open(path, encoding="utf-8").read())
        if m:
            return m.group(1)
    return "?"


def model_files():
    text = open(GENERATOR, encoding="utf-8").read()
    m = re.search(r"const wchar_t\* CRifeGenerator::ModelFile\(.*?\n\}", text, re.S)
    if not m:
        fail("CRifeGenerator::ModelFile not found in RifeGenerator.cpp")
    names = sorted(set(re.findall(r'L"([^"]+\.onnx)"', m.group(0))))
    if not names:
        fail("no model named in CRifeGenerator::ModelFile")
    return names


def crt_folder():
    vswhere = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                           "Microsoft Visual Studio", "Installer", "vswhere.exe")
    if not os.path.exists(vswhere):
        fail("Visual Studio not found (vswhere)")
    vs = subprocess.run([vswhere, "-latest", "-property", "installationPath"],
                        capture_output=True, text=True).stdout.strip()
    best = None
    for folder in glob.glob(os.path.join(vs, "VC", "Redist", "MSVC", "*", "x64", "Microsoft.VC1*.CRT")):
        version = os.path.basename(os.path.dirname(os.path.dirname(folder)))
        if not re.match(r"^\d+(\.\d+)*$", version) or not all(os.path.exists(os.path.join(folder, f)) for f in CRT):
            continue
        key = tuple(int(x) for x in version.split("."))
        if best is None or key > best[0]:
            best = (key, folder, version)
    if not best:
        fail("no Visual C++ runtime under VC\\Redist\\MSVC")
    return best[1], best[2]


def main():
    sources = {
        "onnxruntime.dll": os.path.join(ORT, "runtimes", "win-x64", "native", "onnxruntime.dll"),
        "DirectML.dll": os.path.join(DML, "bin", "x64-win", "DirectML.dll"),
    }
    licenses = {
        "onnxruntime-LICENSE.txt": os.path.join(ORT, "LICENSE"),
        "onnxruntime-ThirdPartyNotices.txt": os.path.join(ORT, "ThirdPartyNotices.txt"),
        "DirectML-LICENSE.txt": os.path.join(DML, "LICENSE.txt"),
        "DirectML-ThirdPartyNotices.txt": os.path.join(DML, "ThirdPartyNotices.txt"),
        "RIFE-LICENSE.txt": RIFE_LICENSE,
    }
    models = model_files()
    for name in models:
        sources[name] = os.path.join(MODELS, name)
    crt, crt_version = crt_folder()
    for name in CRT:
        sources[name] = os.path.join(crt, name)
    missing = [p for p in list(sources.values()) + list(licenses.values()) if not os.path.exists(p)]
    if missing:
        fail("missing:\n  " + "\n  ".join(os.path.relpath(p, ROOT) for p in missing))

    # The folder made anew: it is a build product, nothing else is kept in it. Its files only, and
    # those of licenses: nothing is deleted recursively.
    for folder in (os.path.join(OUT, "licenses"), OUT):
        if os.path.isdir(folder):
            for name in os.listdir(folder):
                path = os.path.join(folder, name)
                if os.path.isfile(path):
                    os.remove(path)
    os.makedirs(os.path.join(OUT, "licenses"), exist_ok=True)
    for name, path in sources.items():
        shutil.copyfile(path, os.path.join(OUT, name))
    for name, path in licenses.items():
        shutil.copyfile(path, os.path.join(OUT, "licenses", name))
    readme = README.format(models=" and ".join(models), ort=nuspec_version(ORT), dml=nuspec_version(DML), crt=crt_version)
    with open(os.path.join(OUT, "README.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(readme)
    total = sum(os.path.getsize(os.path.join(dp, f)) for dp, _, fs in os.walk(OUT) for f in fs)
    print(f"_bin\\RIFE: {len(sources)} files and {len(licenses)} licences, {total / 1048576:.1f} MB "
          f"(ONNX Runtime {nuspec_version(ORT)}, DirectML {nuspec_version(DML)}, C++ runtime {crt_version})")


if __name__ == "__main__":
    main()
