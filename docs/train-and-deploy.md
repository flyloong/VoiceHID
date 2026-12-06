# 从 WAV 训练并部署

以下流程使用自己录制的中文样本，从头训练 ADI KWS20 v3，量化后生成适合 MAX78000 的 C 代码。仓库附带的 1.0.0 模型来自历史训练。本教程的输入是你新采的 WAV 和标注，所得模型精度取决于你的数据。

## 环境

在 Windows 同时准备 CodeFusion Studio 和 WSL2／Ubuntu。芯片固件继续在 Windows 按[构建与烧录](build-and-flash.md)编译。训练与生成可在 WSL 下进行。安装 `gcc`，按上游说明分别建立 Python 3.11 虚拟环境 `.venv`，可使用 CPU 训练。有可用的 CUDA 环境时，加 `--gpu`。

- [ai8x-training](https://github.com/analogdevicesinc/ai8x-training)，验证提交 `2dfe594005ea80344a1b37dcc5d48eabfc94b83c`。
- [ai8x-synthesis](https://github.com/analogdevicesinc/ai8x-synthesis)，验证提交 `7379b2937e3f08bc49d4d9905e810a00ddb3fcc4`。

## 训练和量化

按[采集文档](collect-and-label.md)录音后，在 WSL 中进入本仓库根目录。以下假设两个 AI8x 工具目录在 WSL 用户目录中。

```bash
trainer=~/ai8x-training
synthesis=~/ai8x-synthesis
export OMP_NUM_THREADS=4 MKL_NUM_THREADS=4
variant=directions     # 闪防使用 defense
output="build-train-$variant"
"$trainer/.venv/bin/python" training/train.py "$variant" \
  --recordings tools/collector/recordings --out "$output" \
  --ai8x-training "$trainer" --synthesis "$synthesis" --epochs 12
```

训练脚本逐条检查 WAV 规格、PCM 哈希和标注。它使用与固件同一套 C 特征提取，从 16 kHz 音频构造 200 ms 历史窗口，默认只给训练窗做音量和噪声增强。验证从训练录音中按整条划出，留出录音用于训练结束后的测试；日志中的准确率是**窗口分类**，实际漏字、误发和延时需要单独测。

方向类别顺序为 `shang, xia, zuo, you, unknown, blank`。闪防版在其后追加 `fang, shan`。输出目录必须是新目录，其中包含样本清单、训练日志、量化日志及 `trained-q.pth.tar`。

## 生成、编译、烧录

```bash
"$synthesis/.venv/bin/python" firmware/max78000/generate_model.py "$variant" \
  --synthesis "$synthesis" --checkpoint "$output/trained-q.pth.tar"
```

脚本会替换所选工程的本地生成文件，内置检查点仍保留。随后切换到 Windows PowerShell，用同一个变体名构建并烧录。

```powershell
$variant = 'directions' # 或 'defense'
./firmware/max78000/build.ps1 -Variant $variant
./firmware/max78000/flash.ps1 -Variant $variant
```

发送 `?` 查看板端模式并检查启动自检。新权重沿用固件的诊断标识和现有按键阈值，建议用[延时测试网页](latency-test.md)测漏字、错键和按键时序。

## 用合成音频走通流程

```bash
"$trainer/.venv/bin/python" training/make_smoke_data.py build-smoke/recordings
"$trainer/.venv/bin/python" training/train.py directions \
  --recordings build-smoke/recordings --out build-smoke/directions \
  --ai8x-training "$trainer" --synthesis "$synthesis" --epochs 2
```

用 `defense` 可测试另一套类别。合成 WAV 是工程验证用的正弦信号和噪声，不适合训练实用语音模型。
