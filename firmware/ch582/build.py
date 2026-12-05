"""Build either CH582F firmware with external WCH EVT files and GNU tools."""
import argparse
import os
from pathlib import Path
import subprocess


HERE = Path(__file__).resolve().parent
DEFAULT_TOOLS = Path(
    "C:/MounRiver/MounRiver_Studio2/resources/app/resources/win32/components/"
    "WCH/Toolchain/RISC-V Embedded GCC/bin"
)


def build(args):
    exam = args.evt.resolve()
    tx = HERE / "transmitter"
    project = HERE / args.target
    overrides = tx / "evt-overrides"
    shared = HERE.parent / "shared"
    src = exam / "SRC"
    ble = exam / "BLE"
    hal = ble / "HAL"
    profile = ble / "HID_Keyboard/Profile"
    lib = ble / "LIB"
    driver = src / "StdPeriphDriver"
    gcc = args.toolchain / "riscv-none-embed-gcc.exe"
    required = [gcc, hal / "include/HAL.h", lib / "libCH58xBLE.a",
                driver / "libISP583.a", src / "Startup", src / "RVMSIS",
                profile / "battservice.c"]
    for path in required:
        if not path.exists():
            raise SystemExit(f"Missing {path}. Check WCH_TOOLCHAIN and WCH_EVT_EXAM.")

    includes = [
        tx / "APP/include", overrides / "Profile/include", profile / "include",
        overrides / "HAL/include", hal / "include", lib,
        src / "RVMSIS", driver / "inc", shared,
    ]
    flags = [
        "-march=rv32imac", "-mabi=ilp32", "-mcmodel=medany",
        "-msmall-data-limit=8", "-Os", "-g3", "-ffunction-sections",
        "-fdata-sections", "-fno-common", "-DFREQ_SYS=40000000",
        "-DHAL_SLEEP=FALSE", "-DHAL_KEY=FALSE", "-DHAL_LED=FALSE",
        "-DDCDC_ENABLE=TRUE", "-DCLK_OSC32K=0", "-DVW_BAUD=2500000",
    ]
    flags.extend(f"-I{path}" for path in includes)

    sources = sorted((project / "APP").glob("*.c"))
    if args.target == "transmitter":
        sources.extend(
            overrides / "Profile/hiddev.c" if path.name == "hiddev.c" else path
            for path in sorted(profile.glob("*.c"))
        )
    for directory in (hal, src / "RVMSIS", driver):
        sources.extend(sorted(directory.glob("*.c")))
    sources.extend(sorted((src / "Startup").glob("*.S")))
    sources.append(shared / "radio_link.c")

    out = project / "build"
    out.mkdir(exist_ok=True)
    name = "ch582_voice_keyboard" if args.target == "transmitter" else "ch582_2g4_receiver"
    elf = out / f"{name}.elf"
    with (out / "build.log").open("w", encoding="utf-8") as log:
        def run(command):
            command = [str(arg) for arg in command]
            log.write(subprocess.list2cmdline(command) + "\n")
            log.flush()
            result = subprocess.run(command, cwd=project, stdout=log, stderr=subprocess.STDOUT)
            if result.returncode:
                raise SystemExit(f"Build failed. See {log.name}")

        objects = []
        for path in sources:
            obj = out / f"{path.parent.name}_{path.stem}.o"
            run([gcc, *flags, "-c", path, "-o", obj])
            objects.append(obj)
        run([
            gcc, *flags, "-nostartfiles", "--specs=nano.specs", "--specs=nosys.specs",
            *objects, f"-T{overrides / 'Ld/Link.ld'}", f"-L{lib}", f"-L{driver}",
            f"-Wl,--gc-sections,--print-memory-usage,-Map={elf.with_suffix('.map')}",
            "-Wl,--start-group", "-lCH58xBLE", "-lISP583", "-lc", "-lm",
            "-Wl,--end-group", "-o", elf,
        ])
        objcopy = args.toolchain / "riscv-none-embed-objcopy.exe"
        run([objcopy, "-O", "ihex", elf, elf.with_suffix(".hex")])
        run([objcopy, "-O", "binary", elf, elf.with_suffix(".bin")])
        run([args.toolchain / "riscv-none-embed-size.exe", elf])
    print(f"Built {elf.with_suffix('.hex')}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("transmitter", "usb-receiver"))
    parser.add_argument("--evt", type=Path, default=os.environ.get("WCH_EVT_EXAM"))
    parser.add_argument("--toolchain", type=Path,
                        default=os.environ.get("WCH_TOOLCHAIN", DEFAULT_TOOLS))
    options = parser.parse_args()
    if options.evt is None:
        parser.error("Set WCH_EVT_EXAM or pass --evt with the EVT/EXAM path")
    options.toolchain = options.toolchain.resolve()
    build(options)
