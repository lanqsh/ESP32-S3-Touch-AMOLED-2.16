# ESP-Brookesia 说明

Gridweaver 打开时连接 Wi-Fi 并以两倍常规字号居中显示价格，标的名称末尾的 `_USDT` 和 `_USDC` 不显示。亮屏时，系统时间每到整 10 秒自动刷新数据。如果上一笔请求仍在进行，则跳过本次刷新。点击价格页进入策略列表，其中的 Today TP 为服务器按 UTC 日期统计的当日止盈次数；点击策略可查看 TP 和 E（ENTRY）成交记录。记录时间按北京时间显示，B（BUY）为绿色，S（SELL）为红色。

Gridweaver 按 `config.local.h` 中的顺序尝试 Wi-Fi，并在串口日志中记录尝试和成功连接的网络名称。连接后通过 SNTP 同步北京时间，并显示实际 Wi-Fi 和 AXP2101 电池状态。缺少电池或读取失败时显示不可用。将组件目录中 `config.h` 的 `#else` 分支内的默认配置复制到同目录下由 Git 忽略的 `config.local.h`，再填写网络名称和密码。凭据会编入本地固件，请勿公开分享固件。

开机自动启动 Gridweaver 并设置初始亮度。策略和成交页面空闲 5 分钟后返回价格首页，首页空闲 30 分钟后息屏；返回首页后重新开始计时。界面每分钟轻微移动，以降低 AMOLED 固定图案的烧屏风险。

[English](brookesia.md) · [首页](../README_ZH.md)

`examples/esp-idf/03_esp-brookesia` 是第一方富 UI 示例，保持其嵌入式上游
`brookesia_core` 源码不变。本地 Squareline 演示应用已移除。
该示例仍在两条要求的 ESP-IDF 矩阵线中。

现有组件配置已禁用可选 AI 框架。本文不做超出 CI 矩阵的兼容性承诺，也不翻译或修改上游树文档。

## 修改 Gridweaver 后编译与烧录（Windows）

Gridweaver 已注册为 `03_esp-brookesia` 的组件。保存 `gridweaver.cpp` 后，在 **`03_esp-brookesia` 工程目录**编译，改动就会链接进应用固件。当前工作副本的目标芯片为 `esp32s3`，依赖锁定文件记录的 ESP-IDF 版本为 `6.1.1`。

### 1. 编译固件

在 VS Code 中打开 `examples\esp-idf\03_esp-brookesia` 文件夹，选择 ESP-IDF 6.1.1 环境。通过命令面板打开 ESP-IDF 终端。如果终端当前位于仓库根目录，先执行 `Set-Location .\examples\esp-idf\03_esp-brookesia`。进入工程目录后运行：

```powershell
idf.py --version
idf.py build
```

编译成功后，本次应用镜像位于工程下的 `build\esp-brookesia.bin`。以后只修改已有 `.cpp` 文件时，直接再次运行 `idf.py build` 即可增量编译。若新增 `.cpp` 文件，先将文件名加入 `components\gridweaver\CMakeLists.txt` 的 `SRCS` 列表再编译。

### 2. 烧录并确认改动

用支持数据传输的 USB 线连接开发板，在 Windows 设备管理器的“端口（COM 和 LPT）”中确认插入后出现的端口号。在上一步的 PowerShell 终端执行以下命令，按提示输入完整端口名。

```powershell
$port = Read-Host '开发板的 COM 端口名'
idf.py -p $port flash monitor
```

`flash` 按本次构建的分区布局写入引导程序、分区表和应用，`monitor` 随后显示启动日志。开发板重启并进入 Gridweaver 后，在屏幕上操作本次修改的功能，确认出现预期结果。按 `Ctrl+]` 退出监视器，释放串口。

也可以全程使用 VS Code 的 ESP-IDF 扩展。在同一工程中选择开发板的串口，依次执行 **Build Project → Flash Project（UART）→ Monitor Device**。

### 常见问题

- **找不到 `idf.py`**：从 ESP-IDF 扩展重新打开已配置环境的终端，再用 `idf.py --version` 确认版本。
- **串口被占用**：退出之前的串口监视器或关闭占用该端口的串口助手，再次烧录。
- **一直停在 `Connecting...`**：按住 BOOT，短按并松开 RESET，再松开 BOOT。重新确认 COM 端口后再次烧录。
