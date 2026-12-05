# Windows 构建与烧录

从仓库根目录打开 PowerShell。当前验证环境为 CodeFusion Studio 2.3.0 自带的 MAX SDK、Arm GNU Toolchain 14.3.1、MounRiver 的 RISC-V GCC 8.2.0、CH583EVT 和 Python 3.13。

## MAX78000FTHR

从 GitHub 下载源码后，先在 WSL2／Ubuntu 生成两个 CNN 工程的 C 文件。在外部目录安装 [ADI ai8x-synthesis](https://github.com/analogdevicesinc/ai8x-synthesis)，使用它的 Python 3.11 虚拟环境。本版验证使用提交 `7379b2937e3f08bc49d4d9905e810a00ddb3fcc4`。

在 WSL 中进入本仓库根目录，修改 `synthesis` 为实际路径。

```bash
synthesis="$HOME/ai8x-synthesis"
"$synthesis/.venv/bin/python" firmware/max78000/generate_model.py directions --synthesis "$synthesis"
"$synthesis/.venv/bin/python" firmware/max78000/generate_model.py defense --synthesis "$synthesis"
```

脚本用随仓库提供的量化检查点生成 `cnn.c`、`cnn.h`、`weights.h` 及自检输入输出。本地生成的文件和固件二进制由 Git 忽略。自检输入是固定随机种子生成的数值，用于验证模型在芯片上的计算结果。

脚本默认使用 `C:/analog/cfs/2.3.0`。其他安装路径可设置 `VOICEHID_CFS_ROOT`，指向包含 `make.exe` 和 `SDK/MAX` 的目录。

```powershell
./firmware/max78000/build.ps1 -Variant directions
./firmware/max78000/build.ps1 -Variant defense
```

两套工程分别在本工程的 `build` 目录生成 `max78000_voicehid.elf`、`max78000_voicehid.hex` 和 `max78000_voicehid.bin`。使用 MAX78000FTHR 的板载调试器连接电脑，选择其中一个固件烧录。

```powershell
./firmware/max78000/flash.ps1 -Variant directions
# 闪防版改用 -Variant defense
```

烧录脚本会写入、校验并复位。构建时可使用 `-BenchCapture` 将实验采集命令编入固件，输出到单独的 `build-bench`。烧录该产物时也需传入 `-BenchCapture`。

## CH582

解压 WCH 的 CH583EVT，将 `WCH_EVT_EXAM` 指向包含 `BLE` 和 `SRC` 的 `EVT/EXAM`。安装 MounRiver Studio，必要时将 `WCH_TOOLCHAIN` 指向含 `riscv-none-embed-gcc.exe` 的工具链 `bin` 目录。

```powershell
$env:WCH_EVT_EXAM = 'D:/SDK/CH583EVT/EVT/EXAM'
python ./firmware/ch582/build.py transmitter
python ./firmware/ch582/build.py usb-receiver
```

- 发送端使用 `firmware/ch582/transmitter/build/ch582_voice_keyboard.hex`。
- USB 接收端使用 `firmware/ch582/usb-receiver/build/ch582_2g4_receiver.hex`。

两块 CH582 分别进入各自板型的 USB ISP 模式，用 WCHISPStudio 写入对应 HEX。发送端按 PA4 状态选择无线模式，接收端使用 USB 连接电脑。接线与启动检查见[硬件连接](hardware.md)。

CH582 构建直接读取外部 EVT 的驱动、启动文件和 BLE／ISP 库。工程内的 `evt-overrides` 包含项目对 WCH 例程的改动，保留了上游声明。

## 本次构建校验

四个工程均从独立整理目录完成编译。两套 MAX78000 重新生成的 CNN 权重文件与原实测基线逐字节一致，新固件中的自检样本改为人工生成的数值。两套 CH582 的 BIN 与原工程当前源码在相同工具链下重新编译的产物逐字节一致。下表记录本次构建的 BIN，编译工具版本可能影响结果。

| 目标 | SHA-256 |
|---|---|
| MAX78000 上下左右 | `7a85ab83665e957b8defca0d331678e6e48832f2db0f8f4b2c5e0a519def7937` |
| MAX78000 闪防 | `08de75ec246ef6a554f647bc605cf6835bbe277c08e9a41633664c79b9907875` |
| CH582 发送端 | `3ea627fafceea2410351291449545cd9cc103c0e60117691e747cbd75be375ef` |
| CH582 USB 接收端 | `c7fb58426c13a1f9264f642bbc88440ff0e81933c2c8e6dc0b5287136f673d0d` |
