# VoiceHID

使用 MAX78000FTHR 的板载麦克风识别中文口令，由 CH582 向电脑发送 HID 键盘事件。支持蓝牙和私有 2.4 GHz 两种传输方式。

![VoiceHID 实物，面包板上的 MAX78000FTHR 和 CH582 发送端，以及通过 USB 连接的 CH582 接收端](docs/images/voicehid-hardware.png)

实物测试搭建。左侧是 MAX78000FTHR 和 CH582 发送端，右侧是 2.4 GHz USB 接收端与测试用麦克风。

## 硬件连接

![VoiceHID 硬件连接图，标出板间 UART、共地、蓝牙与 2.4 GHz 模式以及外接调试串口](docs/images/hardware-wiring.png)

## 固件

四个固件工程的基线版本为 `1.0.0`。串口的模型标识用于核对所选模型。

| 工程 | 功能 |
|---|---|
| [MAX78000 上下左右](firmware/max78000/directions/) | 识别「上、下、左、右」，输出方向键。板端标识 `V29_200_DIRECTION_UP15_85`。 |
| [MAX78000 闪防](firmware/max78000/defense/) | 默认识别「闪、防」，输出左 Shift 和空格。板端标识 `V38_200_SHORT_8A8AE967`。此版 CNN 仍有方向类输出，默认作用范围仅允许闪防发键。 |
| [CH582 发送端](firmware/ch582/transmitter/) | 通过 UART 接收 MAX78000 的按键状态。PA4 电平决定上电进入蓝牙或 2.4 GHz。 |
| [CH582 USB 接收端](firmware/ch582/usb-receiver/) | 接收私有 2.4 GHz 数据，向电脑呈现 USB HID 键盘。 |

先选择一个 MAX78000 工程。蓝牙使用一块 CH582 作为发送端。私有 2.4 GHz 使用第二块 CH582 作为 USB 接收端。

1. 按[硬件连接](docs/hardware.md)接线。
2. 按[构建和烧录](docs/build-and-flash.md)准备工具，编译所需固件。
3. 核对板端版本、无线模式以及按下和松开事件。

本版提供两套量化模型、固件源码和本地构建脚本。MAX78000 的 CNN 文件和自检数据由下载者用 ai8x-synthesis 在本地生成。CH582 的驱动、启动文件和预编译库由本地 WCH EVT 提供。

## 采集、训练和测量

![VoiceHID 软件流程图，涵盖板上实时识别、模型训练部署和电脑端延时测试](docs/images/software-flow.png)

1. [板载录音与标注](docs/collect-and-label.md)。采集上下左右、闪防和非口令，试听核对后保存 WAV 与标注。
2. [从 WAV 训练与部署](docs/train-and-deploy.md)。审核数据、切窗、训练、量化、重新生成 MAX78000 工程。
3. [语音到按键延时测试](docs/latency-test.md)。同屏对齐电脑录音与 HID 事件，核对漏字、错键并导出延时统计。

第三方来源和许可见 [THIRD_PARTY.md](THIRD_PARTY.md)。
