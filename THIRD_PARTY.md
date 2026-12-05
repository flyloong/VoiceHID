# 第三方来源

- MAX78000 工程保留了 Analog Devices／Maxim MSDK 示例源码的文件头。工程入口、流式推理、自检、模型和 HID 通信均包含本项目的修改。Apache-2.0 文本见 [ADI 许可](licenses/ADI-ai8x-synthesis-Apache-2.0.txt)。[MSDK 上游](https://github.com/analogdevicesinc/msdk)
- MAX78000 的 CNN C 文件由安装在本地的 ai8x-synthesis 生成。量化检查点是本项目训练产物，只保留推理权重和架构信息。[ai8x-synthesis 上游](https://github.com/analogdevicesinc/ai8x-synthesis)
- CH582 固件中的键盘应用、HID Profile 和 USB HID 实现基于 WCH CH583EVT 例程修改。发送端的 `APP`、`evt-overrides` 及接收端的 `APP` 均包含项目修改。保留源文件中的 WCH 芯片适用声明；上游公开仓库的 Apache-2.0 文本见 [WCH 许可](licenses/WCH-CH583-Apache-2.0.txt)。外部 SDK 的库文件由各自的分发条款管理。[WCH CH583EVT 上游](https://github.com/openwch/ch583)
