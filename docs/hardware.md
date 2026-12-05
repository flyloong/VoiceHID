# 硬件连接

## 主链路

板载麦克风 → MAX78000FTHR → UART → CH582 发送端 → 蓝牙 HID 或私有 2.4 GHz → 电脑。

| MAX78000FTHR | CH582F 发送端 | 功能 |
|---|---|---|
| J8-7 / P1.1 / UART2 TX | CH6JP2-6 / PB12 / UART1 RX | 发送按键状态 |
| J8-8 / P1.0 / UART2 RX | CH6JP2-5 / PB13 / UART1 TX | 返回链路状态 |
| J8-4 或 J8-16 / GND | CH6JP1-9 或 CH6JP1-11 / GND | 共地 |

排针编号适用于本项目的 CH582F 板。使用其他模块时按芯片信号名核对引出脚。板间串口为 **2,500,000 baud、8N1、3.3 V 逻辑电平**。这里使用独立供电加共地，表中的连接不含电源线。

| 发送端 PA4（CH6JP1-1） | 启动模式 | 电脑侧 |
|---|---|---|
| 悬空（内部上拉）或接本板 3.3 V | 蓝牙 HID | 配对 `VoiceHID` |
| 接 GND | 私有 2.4 GHz | 将烧有接收固件的第二块 CH582 通过 USB 插入电脑 |

更改 PA4 电平后复位发送端。接收端不接 MAX78000 的 UART。发送端与接收端使用同一份 `firmware/shared/radio_link.h` 无线链路配置。

## 调试串口

| MAX78000FTHR | 3.3 V USB 转串口 |
|---|---|
| J8-15 / P2.7 / LPUART3 TX | RX |
| J8-14 / P2.6 / LPUART3 RX | TX |
| GND | GND |

调试口使用 **921600、8N1**。实际 COM 号由电脑分配。板载 DAPLink 用于编程调试，应用日志从上述外接串口读取。发送 `?` 可读取板端 `MODEL` 和识别配置。确认无线连接时查看 `HIDLINK` 的 `mode=BLE` 或 `mode=RF24` 及 `link_ready`。
