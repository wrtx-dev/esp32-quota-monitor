# OpenCode / DeepSeek 用量监视器（ESP32-C3 Zero）

[English](README_EN.md) | 简体中文

> **在线烧录**：打开 **<https://c3.xwrt.dev/>** 即可用浏览器（Chrome / Edge / 最新版 Firefox，Web Serial）直接给 ESP32-C3 烧录本固件，同一页面还提供固件下载与接线图，无需安装 Python 或 esptool。烧录时可在页面里可选预填 WiFi、账号 API Key、**OLED I2C 地址与 SDA/SCL 引脚**、语言、LED / 屏幕 / 显示内容 / 刷新间隔等设置（仅在浏览器本地打包写入设备的 `provision` 分区，固件首次启动自动导入 NVS 并擦除），烧完即用、无需重新配网。OLED 默认地址 `0x3C`、SDA=GPIO4、SCL=GPIO5（VCC→3V3、GND→GND 无需配置），也可在设备局域网网页的「屏幕」区修改（改后设备自动重启生效）；若配置的地址无响应，启动时会自动扫描 I2C 总线（优先 0x3C/0x3D，范围 0x08–0x77）查找并保存实际地址。

一个基于 ESP-IDF 的小型桌面监视器：在 0.96" SSD1306 OLED 上轮询显示多个数据源：

- **OpenCode Go 订阅**：5 小时 / 每周 / 每月 三个额度窗口的已用百分比与重置倒计时
- **DeepSeek 官方 API**：账户余额（总余额、赠金、充值余额，支持 CNY / USD）

最多 6 个账号，OLED 按设定的轮换间隔自动翻页（也可短按 BOOT 手动翻页）。支持 WiFi 配网（仅配网）、
局域网网页配置 API Key / 语言 / 刷新与轮换间隔，中英文界面。

数据来源：

- `GET https://opencode.ai/inference/go/v1/usage`（`Authorization: Bearer <OpenCode 个人 API Key>`）
- `GET https://api.deepseek.com/user/balance`（`Authorization: Bearer <DeepSeek API Key>`）

## 硬件

管脚定义（与既有 Arduino 机器人眼睛工程一致）：

| 外设 | 管脚 / 地址 | 说明 |
| --- | --- | --- |
| OLED SSD1306 128×64 | I2C：SDA = GPIO4，SCL = GPIO5，地址 0x3C | 400 kHz |
| WS2812 RGB LED | GPIO10 | RMT 驱动，状态指示 |
| BOOT 按键 | GPIO9（低有效，内部上拉） | 短按翻页/刷新，长按 3 秒进入配网 |
| 触摸焊盘（PCB2，可选） | TP1/左 = GPIO0，TP2/右 = GPIO1 | 裸铜焊盘，软件 RC 电容检测；左右轻触翻页/刷新，待机唤醒 |

## OLED 屏幕选购指南

本项目只使用 **0.96 英寸、128×64、SSD1306 控制器、4 针 I2C（IIC）** 的 OLED 模块；购买前按下面清单核对，可避免买错或不显示：

| 项目 | 要求 | 说明 / 避坑 |
| --- | --- | --- |
| 尺寸 / 分辨率 | 0.96"、128×64 | 不要买 0.91" 128×32（分辨率不同）、1.3" SH1106（控制器/显存偏移不同）或 1.54" 等其它尺寸；0.96" 标准模块 PCB 约 27.3×27.8 mm |
| 驱动芯片 | SSD1306 | 商品页或模块背面确认 **SSD1306**；SH1106 / SSD1309 等与本固件默认初始化不兼容 |
| 接口 / 针数 | 4 pin I2C（IIC），2.54 mm 排针 | 不要买 7 pin SPI 版本（引脚定义不同，本固件不支持）；少数 6 pin 模块也不是本项目的 4P 直插接口 |
| 供电 | 3.3V 可用 | 模块标 3.3–5V 通常可用 3V3；本机 VCC 固定接 3V3，信号脚不能接 5V；不要反接电源 |
| I2C 地址 | 0x3C（或可改） | 多数模块 0x3C，少数 0x3D（背面电阻/跳线可选）；设备网页和烧录配置可改 OLED 地址（0x08–0x77）。不确定地址时保持默认即可：配置地址无响应时启动会自动扫描并保存实际地址 |
| 引脚顺序 | 以模块丝印为准 | 常见 `GND / VCC / SCL / SDA` 与 `VCC / GND / SCL / SDA` 两种，**不要凭颜色或记忆盲插**；必须核对模块丝印与转接板 J3 丝印 1 脚对齐。PCB1 的 J3 为 GND/VCC/SCL/SDA；PCB2 因 OLED 旋转 180° 安装，J3 板面丝印从左到右为 SDA/SCL/VCC/GND，模块自身引脚顺序仍按模块丝印 |
| I2C 上拉 | 模块自带 4.7k–10k 上拉 | 常见模块已在 SDA/SCL 与 VCC 间集成上拉；若屏幕不亮/模块无上拉，在 SDA、SCL 与 3V3 间各加 4.7 kΩ；I2C 连线尽量 ≤ 20 cm |
| 排针 / 安装 | 2.54 mm 4P 直排针 | 排针焊在 OLED 背面（朝排母方向）；PCB2 竖直安装后屏幕高约 27.8 mm，注意外壳/摆放空间与 90° 弯针排母高度；预焊排针模块需确认方向与长度 |
| 显示颜色 | 单色白/蓝 或 黄蓝双色 | 同为 128×64 SSD1306 4P I2C 即可；黄蓝双色为分区配色，不影响固件显示内容，建议选对比度高的白色/蓝色 |

> PCB2 触摸焊盘使用 GPIO0/GPIO1；若在设备网页或烧录配置里自定义 OLED SDA/SCL，**不要把 I2C 改到 GPIO0/GPIO1**（会与触摸焊盘冲突），并避开 BOOT=GPIO9、板载 LED=GPIO10。OLED 模块一般自带 I2C 上拉；若你的模块没有，需自行补 4.7 kΩ。

## 功能

- **页面顶部标题条与用量同屏**：每页最上方 8px 条显示账号名称（左）+ 页码 `2/4`（右，仅多账号时），
  下方直接是该账号的用量数据，不再有单独的标题过渡页；账号出错时同样保留标题条。
- **OpenCode Go 页面**：标题条 + 三行进度条 `5时 / 本周 / 本月`（中文 16×16，英文 `5H/WEEK/MONTH`），
  百分比 12px，重置倒计时 8px（`2h15m`、`3d4h`、`12d0h`）；进度条 3px（1px 外框 + 1px 填充）。
- **额度用尽提示页**：任一 OpenCode 窗口达到上限（`status = rate-limited` 或百分比 ≥ 100%）时，
  不再显示 5 小时 / 每周等进度条，整页改为：`已限流 / LIMITED` + 16px 大号重置倒计时 +
  `后重置 / TO RESET`；倒计时取所有已用尽窗口中**最晚**的重置时间（即配额重新可用的时间）；
  若尚未完成 NTP 对时则显示 `--`。
- **DeepSeek 页面**：标题条 + 16px 大号总余额（右侧 8px 币种 CNY/USD），下面两行 `赠金 / 充值`
  （英文 `GRANT / TOPUP`）；余额不可用时显示 `UNAVAILABLE`。
- **汇总页（OVERVIEW）**：账号数 ≥ 2 时作为第一页，一行一个账号（名称 + 最紧张百分比 / DeepSeek 余额，
  出错显示 `401`/`403`/`429`/`NET`/`ERR`，余额不可用显示 `N/A`），一屏最多 6 个账号。
- **趋势页（每个账号一页）**：顶部标题条 + 26px 高 sparkline 折线图（最近 36 次抓取；OpenCode 固定 0–100% 刻度，
  DeepSeek 自动缩放）+ 12px 当前值 + 8px/16px 混合字体的**耗尽预测**：
  - OpenCode：按最近样本的增长率外推，若会在额度重置前达到 100% 则显示 `2h15m后耗尽`（英文 `FULL IN 2h15m`），
    否则 `不会耗尽`（`OK BEFORE RESET`）；已用尽时显示 `3d4h后重置`（`RESETS IN 3d4h`）；样本不足显示 `--`；
  - DeepSeek：按余额下降速率外推，显示 `50m0s后耗尽`（`EMPTY IN 50m0s`）、未下降显示 `不会耗尽`（`STABLE`）、
    不可用显示 `不可用`（`UNAVAILABLE`）；样本不足显示 `--`。预测要求至少 2 个样本、时间跨度 ≥ 60 秒且已对时。
- **显示内容网页可配置**：见下方「显示内容」开关——汇总页、趋势页、OpenCode 三个窗口行（可单独显示/隐藏，
  行数减少时自动垂直居中）、DeepSeek 赠金/充值明细均可独立开关。
- **触摸焊盘交互（PCB2 触摸面板）**：TP1（左，GPIO0）轻触 = 上一页；TP2（右，GPIO1）轻触 = 下一页；多页时暂停自动轮播 30 秒；单页时轻触任一焊盘立即刷新；同时触摸两焊盘触发立即刷新；待机/息屏时触摸仅唤醒屏幕不翻页。检测采用软件 RC 充电时间（ESP32-C3 无硬件触摸外设），无需额外器件，灵敏度阈值在 `main/touch.c` 可调。
- **多账号与轮换**：
  - 页面表：`汇总页（≥2 个账号且开启时）` + 每个账号 `用量页` + `趋势页（开启时）`；
    按「OLED 轮换间隔」（默认 10 秒，5–120）自动切换；
  - 切页时带**横向滑动动画**（约 6 帧 / 250ms：旧页向左滑出，新页从左缘开始自右滑入，
    利用双帧缓冲 + 离屏缓冲合成，逐帧刷新 I2C）；
  - 短按 BOOT：立即切到下一页（带滑动动画）并**暂停自动轮播**；最后一次按键 30 秒后自动恢复轮播；
  - 长按 BOOT 3 秒：进入 WiFi 配网模式。
- **主屏显示模式（网页可配）**：默认「用量页面」；可选「仅时钟」或「仅表情」，此时平时始终只显示该内容，不显示用量页面、不自动轮播，也不进入待机显示；后台抓取、LED、息屏超时和长按 BOOT 配网照常，短按 BOOT 或触摸仅唤醒/立即刷新不翻页。
- **待机显示（时钟 / 表情吉祥物）+ 息屏**（按无按键空闲时间，网页可配）：
  - 空闲超过「待机时间」（默认 30 秒，0 = 关闭待机）后进入待机，按网页「待机显示」选项之一展示：
    - **仅时钟**：日期 + 星期（英文缩写）、24px 大字 `HH:MM`、分隔线与一行最紧张账号摘要
      （如 `GO MAIN 78%` / `DEEPSEEK 110.00` / `NO WIFI` / `NO DATA`），时区可配（UTC -12..14，默认 +8）；
    - **仅表情**：全屏 128×64 Mochi 风格吉祥物表情（自有渲染器，不使用 RoboEyes），约 12fps 实时动画，
      共 7 种表情（含可独立轮播的「飙车」）并叠加随机动作（猫嘴 ω、吐舌、心形眼、星星眼、腮红、漂浮爱心/星星、蒸汽、泪滴、问号、睡眠泡泡等）；进入待机先按状态选初始表情，多选时每「轮换间隔」在已启用表情间轮换（开心 → 飙车 → 好奇 → 担心 → 紧张 → 晕头转向 → 睡着）：
      - `开心`（全部正常）：眨眼、瞳孔游走，随机 `^_^` 笑眼 / 单眼 wink + 猫嘴 / 张嘴弹跳 + 星星闪光 / 爱心眼 + 漂浮爱心 / 星星眼 / 吐舌，偶尔触发**飙车表情（墨镜护目镜 + 速度线 + 格子旗 + GO! 抖动）**；
      - `好奇/平静`（无数据）：瞳孔左顾右盼、偶尔小圆嘴；
      - `担心`（≥75% 或余额 ≤10；或个别账号出错）：八字眉 + 撇嘴 + 下滑汗珠、偶尔发抖；
      - `紧张`（≥90% / 限流 / 余额不可用）：怒眉 + 眯眼或 `><` 眼 + 左右抖动；
      - `晕头转向`（全部请求出错）：`><` 眼 + 波浪嘴 + 晃动；
      - `睡着`（断网）：闭眼弧线 + 上飘的 `z`；
    - **时钟与表情轮播**（默认）：按「OLED 轮换间隔」在时钟与表情之间自动切换，切换带滑动动画；
  - 再超过「息屏时间」（默认 0 = 不熄屏，最大 3600 秒）后发送 SSD1306 `0xAE` 并关闭电荷泵（`0x8D 0x10`）息屏（唤醒时恢复 `0x8D 0x14` + `0xAF`），停止刷新（数据仍在后台抓取）；
  - 任意 BOOT 按键或网页保存配置都会唤醒并重置空闲计时（唤醒按键不翻页，也不切期待机项）；
  - 屏幕对比度可在网页用滑块调整（20–255，默认 207，立即生效）。
- **板载 LED（WS2812）网页可控**，五种模式（NVS 持久化，保存后立即生效）：
  - `状态指示（默认）`：呼吸灯，蓝色=请求中、紫色=配网、绿色=全部正常、黄色=任一 OpenCode 窗口 ≥75%
    或 DeepSeek 余额 ≤10、红色=≥90%/限流/余额不可用/请求出错/断网
  - `关闭`：常灭（配网/开机连接阶段也保持熄灭）
  - `红色常亮` / `绿色常亮`：纯红 (255,0,0) / 纯绿 (0,255,0) 常亮，亮度由滑块（5–100%）缩放
  - `多色闪烁`：6 色（红/橙/黄/绿/蓝/紫）每 260ms 切换一色并交替明暗闪烁，亮度受滑块控制
- **状态页**（OLED）：连接中、已连接（显示本机 IP 2.5 秒）、配置模式（热点名/密码/192.168.4.1）、
  `需要密钥`（未配置账号时显示本机 IP）、`等待网络`、`密钥无效 401`、`需要订阅 403`、`请求过快 429`、
  `服务错误`、`网络错误`、`数据错误`。
- **配网与监视器设置分开**：
  - **配网模式（仅 WiFi）**：首次上电（无配置）或长按 BOOT 3 秒开启热点 `OpenCode-Mon-XXX`
    （固定前缀 `OpenCode-Mon-` + 3 位随机十六进制后缀，每次进入配网重新生成并在 OLED 显示；密码 `12345678`），自带 Captive Portal DNS，连上热点打开 `192.168.4.1` 只配置 WiFi，保存后重启连网。
    配网模式 10 分钟无操作自动重启。
  - **局域网设置页**：联网后在浏览器打开设备 IP（开机时 OLED 会先显示 2.5 秒本机 IP），
    页面包含各账号实时状态卡片与监视器设置：
    - 账号列表：最多 6 个，每项可选 **OpenCode Go 订阅 / DeepSeek 余额**、自定义显示名称、API Key
      （已保存的 Key 只显示脱敏提示，留空表示保持不变）、删除；支持添加账号
    - OLED 轮换间隔（5–120 秒，默认 10 秒）
    - 数据刷新间隔（15–3600 秒，默认 60 秒）
    - 界面语言（中文 / English），切换后页面立即以新语言重载
    - 板载 LED：模式（状态指示 / 关闭 / 红色常亮 / 绿色常亮 / 多色闪烁）、亮度
    - 屏幕：OLED I2C 地址与 SDA/SCL 引脚（默认 0x3C/GPIO4/GPIO5，修改后自动重启）、对比度（20–255）、显示方向翻转 180°、
      主屏显示（用量页面 / 仅时钟 / 仅表情）、待机时间（0–3600 秒）、待机显示（仅时钟 / 仅表情 / 时钟与表情轮播）、息屏超时（0–3600 秒）、时区（UTC -12..14）
    - **待机表情（可多选 + 轮换）**：开心 / 飙车 / 好奇平静 / 担心 / 紧张 / 晕头转向 / 睡着逐个开关；
      待机显示表情时每「轮换间隔」按 开心 → 飙车 → 好奇 → 担心 → 紧张 → 晕头转向 → 睡着 的顺序在已启用表情间循环
      （进入待机先按设备状态选初始表情，仅启用一种则固定）；飙车既是可轮换的独立表情，也会在开心表情中作为彩蛋
      偶尔出现；至少保留一种（设备网页与烧录配置均可设置）
    - 显示内容：汇总页 / 趋势页 / OpenCode 的 5 小时、每周、每月行 / DeepSeek 赠金充值明细（复选框，
      至少保留一个 OpenCode 窗口行）
    - **OTA 固件升级**：每日自动检查正式版 `manifest.json`（OTA 使用其中的 `ota_file`/`ota_size`/`ota_sha256` 纯应用镜像；网站烧录使用合并镜像 `file`/`size`/`sha256`），有新正式版时在 OLED 显示提示页（新版本号 + 已发布 N 天），设备网页「设备与备份」可检查更新/立即升级；HTTPS 下载到备用 OTA 分区，校验大小与 SHA-256 后切换启动分区并重启，带启动回滚保护；**只推送正式版**，测试版仅网站/USB 手动刷写；若当前测试版版本号低于正式版（或同版本 `-test` 后缀），也可 OTA 到正式版
    - **配置备份/恢复**：设备网页提供导出/导入配置 JSON（不含 WiFi 密码与 API Key；导入时按账号类型/名称或同下标沿用已有 Key，无法匹配的账号留空 Key 供重新填写；OLED 参数变化会自动重启）
    - **芯片温度检测与曲线**：内部温度传感器每 5 秒更新，`/status` 返回 `temp_c` 与最近 5 分钟（60 点）`temp_history`；设备网页采用响应式分页布局（状态 / 账号 / 屏幕与显示 / 设备与备份；桌面端自动两列，「状态」页显示实时温度曲线与最高/最低值，≥70°C 标注偏高
    - 保存后**无需重启**：写入 NVS 后主循环立刻按新配置重新抓取全部账号并刷新 OLED
- **OTA 分区**：`partitions.csv` 使用双 OTA 应用分区（`ota_0`/`ota_1` 各 1.5MB）+ `otadata`，首次启用需通过网页/USB 完整烧录一次新分区表；之后支持在线 OTA 自动升级与启动回滚。
- **NVS 持久化**：WiFi、账号列表（类型/名称/Key）、刷新间隔、轮换间隔、语言、LED、OLED 地址/引脚、屏幕与显示内容、待机表情等（明文存储，请勿用于共享设备）。
  旧固件的单 Key 配置会自动迁移为第一个 OpenCode 账号。完整可配置项、默认值与生效方式见下方「可配置项一览」。

## 编译与烧录

**在线烧录（推荐）**：<https://c3.xwrt.dev/> —— 浏览器通过 Web Serial 直接烧录合并固件（支持 Chrome / Edge / 最新版 Firefox），可在「烧录时写入配置」中可选填写 WiFi、API Key 账号与设备设置（跟随固件写入 `provision` 分区，首启导入，配置不经过服务器），也可在页面内下载 `.bin` 合并固件与查看 Waveshare ESP32-C3-Zero 接线图。

**本地编译烧录**：环境 ESP-IDF v5.5.x。

```bash
source <ESP-IDF 目录>/export.sh

idf.py set-target esp32c3      # 首次，按 sdkconfig.defaults 生成 sdkconfig
idf.py build

# 开发板接入电脑后（ESP32-C3 原生 USB 串口）：
idf.py -p /dev/cu.usbmodem* flash monitor
```

生成物：`build/esp32-quota-monitor.bin`（约 1.07 MB，应用分区 1500 KB，剩余约 30%）；`idf.py merge-bin` 生成 `build/merged-binary.bin`（约 1.13 MB，用于网页在线烧录）。

`sdkconfig.defaults` 关键配置：4MB Flash、USB-Serial-JTAG 控制台、主任务栈 12 KB、
完整证书包（HTTPS）、SNTP（主/备 2 个服务器）、尺寸优化；网络抓取由独立 fetch 任务（12 KB 栈，TLS 握手在其中进行）执行，不阻塞 OLED/按键/LED。

## 使用流程

1. 烧录后重启，若没有 WiFi 配置，屏幕显示 `配置模式`，热点 `OpenCode-Mon-XXX`（随机后缀见 OLED）密码 `12345678`。
2. 手机 / 电脑连接该热点，浏览器访问 `http://192.168.4.1`，选择 WiFi 并填写密码，点击「保存并连接」。
3. 设备重启连网，OLED 先显示 `已连接` 和本机局域网 IP（2.5 秒）。没有账号时屏幕显示 `需要密钥` + IP。
4. 浏览器打开 `http://<设备IP>`，在「监视器设置 → 数据源账号」里添加：
   - `OpenCode Go 订阅`：填入 OpenCode Console 的个人 API Key（`oc_sk_...`，需被 Go 订阅覆盖）
   - `DeepSeek 余额`：填入 DeepSeek 开放平台的 API Key（`sk-...`）
   可继续添加多个账号，调整轮换间隔、刷新间隔和语言，点击「保存并立即生效」。
5. 设备立即抓取全部账号并进入轮换显示（第 1 页为汇总页，之后每个账号依次为用量页与趋势页；
   每页顶部显示账号名与页码，切页带滑动动画）；短按 BOOT 或左右触摸焊盘（PCB2）手动翻页（手动翻页后暂停自动轮播，30 秒无操作后
   自动恢复），长按 BOOT 3 秒重新配网。无操作 30 秒进入待机显示（时钟 / 表情 / 两者轮播，网页可选），按 BOOT 或触摸焊盘唤醒。

## 可配置项一览

所有配置都保存在设备 NVS（明文，请勿用于共享设备）。除 WiFi 外的项目既可在设备局域网网页修改，也可在网页在线烧录时通过「烧录时写入配置」一并写入（`provision` 分区，首启导入成功即擦除；若 NVS 保存失败会暂留分区以便下次启动重试；烧录时留空 / 不勾选则使用默认值或设备当前设置）；配网热点页面只配置 WiFi。

| 配置项 | 默认值 / 范围 | 设备网页 | 烧录时写入 |
| --- | --- | --- | --- |
| WiFi SSID / 密码 | 无（为空则进入配网热点） | 仅配网页 | ✅ |
| 账号（OpenCode Go / DeepSeek 余额，最多 6 个） | 无 | ✅（Key 留空保持不变） | ✅ |
| 界面语言 | 中文（`zh` / `en`） | ✅ | ✅ |
| 数据刷新间隔 | 60 秒（15–3600） | ✅ | ✅ |
| OLED 轮换间隔 | 10 秒（5–120） | ✅ | ✅ |
| OLED I2C 地址 | `0x3C`（`0x08–0x77`） | ✅（修改后自动重启） | ✅ |
| OLED SDA / SCL 引脚 | GPIO4 / GPIO5（可用 GPIO2–8、GPIO20–21；GPIO0/1/9/10 保留给触摸/BOOT/LED，SDA≠SCL；VCC=3V3、GND=GND 无需配置） | ✅（修改后自动重启） | ✅ |
| 屏幕对比度 | 207（20–255） | ✅ | ✅ |
| 显示翻转 180° | 关闭（`normal` / `flip`） | ✅（立即生效） | ✅ |
| 待机时间（进入待机） | 30 秒（0 = 关闭待机，最大 3600） | ✅ | ✅ |
| 主屏显示 | 用量页面（`usage` / `clock` / `face`） | ✅ | ✅ |
| 待机显示 | 时钟与表情轮播（`clock` / `face` / `both`） | ✅ | ✅ |
| 息屏时间 | 0（0 = 不熄屏，最大 3600） | ✅ | ✅ |
| 时区（待机时钟） | +8（-12..+14） | ✅ | ✅ |
| 待机表情（可多选，至少 1 种） | 7 种全开：开心 / 飙车 / 好奇平静 / 担心 / 紧张 / 晕头转向 / 睡着 | ✅ | ✅ |
| 显示内容（OLED 页面与字段） | 全开：汇总页 / 趋势页 / OpenCode 5 小时·每周·每月 / DeepSeek 赠金充值明细（至少保留 1 个 OpenCode 窗口） | ✅ | ✅ |
| 板载 LED 模式 | 状态指示（关闭 / 红色常亮 / 绿色常亮 / 多色闪烁） | ✅ | ✅ |
| 板载 LED 亮度 | 50%（5–100，作用于单色/多色闪烁） | ✅ | ✅ |

说明：设备网页保存后立即生效（OLED 地址 / 引脚变更会自动重启设备）；烧录时写入的配置随固件写入 `provision` 分区，首次启动导入 NVS 并擦除分区（仅在 NVS 保存失败时保留分区待下次启动重试）。旧固件遗留的单个 API Key 会自动迁移为第一个 OpenCode 账号。

## 目录结构

```
main/
  main.c            入口、WiFi 连接、配网流程、按键、LED 模式（状态/关闭/红/绿/多色闪烁）、
                    页面表与轮换（含滑动动画）、历史样本记录与预测、待机时钟/息屏、独立 fetch 任务（逐账号抓取，不阻塞 UI）
  config.h          管脚、AP、两个数据端点、默认值与上下限
  settings.c/.h     NVS 配置（ssid/pass/refresh/rotate/lang/led/screen + 最多 6 个账号）
  display.c/.h      SSD1306 I2C 驱动（含开关屏/对比度）、帧缓冲/离屏缓冲、滑动动画合成、
                    等宽 ASCII 8×8 / 12px（1.5×）与 CJK 16×16 绘制
  fonts_data.c/.h   由 tools/gen_fonts.py 生成的等宽字体数据（英文 8×8 固定单元 + 48 个中文字 16×16，汉字墨迹四周留 1px 安全边距）
  led.c/.h          WS2812（RMT copy encoder）
  usage.c/.h        通用 HTTPS GET + cJSON：OpenCode Go 用量解析、DeepSeek 余额解析
  ui.c/.h           OLED 界面：标题条、汇总页、OpenCode 页、DeepSeek 页、趋势页（sparkline+预测）、
                    待机时钟、账号错误页、消息页、配网页
  face.c/.h         待机表情程序化渲染器（7 种表情含飙车 + 随机动作，128×64 1bpp，无第三方库）
  touch.c/.h        软件 RC 电容触摸焊盘检测（GPIO0/GPIO1，PCB2 的 TP1/TP2）
  web.c/.h          HTTP 服务器（/、/status、/scan、/save）、Captive DNS、账号结果缓存
  www/portal_zh.html / portal_en.html  配网页（仅 WiFi，AP 模式 / 下返回）
  www/index_zh.html  / index_en.html   监视器设置页（多账号状态 + 账号编辑 + LED/轮换/刷新/语言设置）
  以上四份页面通过 EMBED_TXTFILES 嵌入
tools/
  gen_fonts.py      重新生成 main/fonts_data.c（需要 pillow 与一个中文 TTF/TTC）
  font8x8_basic.h   公共领域 8×8 ASCII 字体源
sdkconfig.defaults  默认构建配置
partitions.csv      自定义分区表（nvs / phy_init / ota_0 1.5MB / ota_1 1.5MB / otadata 8KB / provision 8KB @ 0x312000）
```

### 重新生成中文字体

OLED 只内嵌界面用到汉字（时本周月配置模式连接网络中等待密钥无效需要订阅请求过快服务错误数据已限流赠金充值后重耗尽不会可用…）。
新增中文文案时，把新字加入 `tools/gen_fonts.py` 的 `CJK_CHARS` 后运行：

```bash
python3 -m venv /tmp/fontgen && /tmp/fontgen/bin/pip install pillow
/tmp/fontgen/bin/python tools/gen_fonts.py      # 默认用 STHeiti Medium，可传入字体路径
```

## Web / HTTP 接口（也可用于脚本集成）

- `GET /`：配网模式返回 WiFi 配网页，联网模式返回监视器设置页（`?lang=en` / `?lang=zh` 指定页面语言）
- `GET /status`：设备状态、账号列表与各账号最新结果 JSON
- `GET /scan`：触发 WiFi 扫描，返回 `{"networks":[{"ssid","rssi","secure"}]}`
- `GET /backup`：导出配置备份 JSON（`format: "ocmon-backup"`, `version: 1`，含屏幕/LED/显示内容/账号类型名称；**不含 WiFi 密码与 API Key**，仅标注 `has_key`）；仅联网模式可用
- `POST /restore`：导入 `/backup` 生成的备份（同样不含凭据）：账号按类型/名称（或同下标同类型）沿用设备已有 Key，无法匹配的账号保留占位需重新填写 Key；修改 OLED 地址/引脚会自动重启，仅联网模式可用
- `POST /ota/check` / `POST /ota/install`：触发正式版更新检查 / 下载安装 OTA（仅联网模式；进度见 `/status.ota`）
- `POST /save`：
  - 配网模式（表单 `application/x-www-form-urlencoded`）：`ssid, pass` → 保存 WiFi 后约 1.2 秒重启
  - 联网模式（JSON）：立即保存生效，不重启

**联网模式 `POST /save` 请求示例**

```json
{
  "refresh": 60,
  "rotate": 10,
  "lang": "zh",
  "led": { "mode": "green", "brightness": 50 },
  "oled": { "addr": 60, "sda": 4, "scl": 5 },
  "face": { "idle": true, "happy": true, "worried": true, "stressed": true, "dizzy": true, "sleepy": true, "racing": true },
  "screen": { "contrast": 207, "flip": false, "mode": "usage", "clock": 30, "standby": "both", "off": 0, "tz": 8 },
  "display": { "overview": true, "trend": true,
               "rolling": true, "weekly": true, "monthly": true, "ds_breakdown": true },
  "accounts": [
    { "type": "opencode", "name": "Go Main", "key": "", "old": 0 },
    { "type": "deepseek", "name": "DeepSeek", "key": "sk-...", "old": null }
  ]
}
```

`old` 为原配置中的账号下标：当 `key` 为空且 `old` 有效时沿用原有 Key（页面编辑时不会回传明文 Key）；
`old` 为 `null` 时必须提供 `key`，否则该条被忽略。最多 6 个账号，名称仅保留可打印 ASCII。
`led.mode` 取值 `status` / `off` / `red` / `green` / `rainbow`，`brightness` 为 5–100。
`oled`：`addr` 为 7 位 I2C 地址（0x08–0x77，默认 60=0x3C），`sda`/`scl` 为引脚（GPIO2–8、GPIO20–21，默认 4/5，SDA≠SCL；GPIO0/1/9/10 保留，非法值被忽略）。
`face`：7 个布尔开关（`idle/happy/worried/stressed/dizzy/sleepy/racing`），至少需开启一个；`racing` 既是独立可轮换表情，也是开心情绪中的彩蛋。
`screen`：`contrast` 20–255，`flip` 为显示翻转 180°（布尔，默认 false），`mode` 为主屏显示（`usage` 用量页面 / `clock` 仅时钟 / `face` 仅表情，默认 `usage`），`clock` 为待机时间（0–3600 秒，0 = 关闭待机），`standby` 为待机显示
（`clock` / `face` / `both`），`off` 为息屏时间（0–3600 秒，0 = 不熄屏），`tz` 为 UTC 偏移小时（-12..14）。
`display`：各布尔开关控制 OLED 页面与字段；若 `rolling/weekly/monthly` 全为 false，会自动强制开启 `rolling`。
只修改 LED、屏幕、显示内容或语言时不会重置已抓取的账号数据（不会触发额外请求）；网页保存会唤醒屏幕并重置空闲计时。

**`GET /status` 响应示例**

```json
{
  "mode": "sta", "ip": "192.168.1.42", "connected": true, "lang": "zh",
  "refresh": 60, "rotate": 10, "ssid": "MyHomeWiFi", "has_pass": true, "fw": "1.5.2", "temp_c": 42.3,
  "led": { "mode": "red", "brightness": 50 },
  "oled": { "addr": 60, "sda": 4, "scl": 5 },
  "face": { "idle": true, "happy": true, "worried": true, "stressed": true, "dizzy": true, "sleepy": true, "racing": true },
  "screen": { "contrast": 207, "mode": "usage", "clock": 30, "standby": "both", "off": 0, "tz": 8 },
  "display": { "overview": true, "trend": true,
               "rolling": true, "weekly": true, "monthly": true, "ds_breakdown": true },
  "accounts": [
    { "type": "opencode", "name": "Go Main", "key_hint": "oc_sk_1...cd34",
      "state": { "err": 0, "http": 200, "age": 12,
                 "rolling": { "percent": 30, "limited": false, "reset_in": 8100 },
                 "weekly":  { "percent": 100, "limited": true, "reset_in": 280000 },
                 "monthly": { "percent": 78, "limited": false, "reset_in": 1036800 } } },
    { "type": "deepseek", "name": "DeepSeek", "key_hint": "sk-abc...9xyz",
      "state": { "err": 0, "http": 200, "age": 8, "available": true,
                 "currency": "CNY", "total": 110.0, "granted": 10.0, "topped_up": 100.0 } }
  ]
}
```

`state.err`：`-1` 尚无数据、`0` 正常、`1` 网络失败、`2` 401、`3` 403、`4` 429、`5` 其他 HTTP、`6` 解析失败。

## 说明与限制

- OpenCode 端点只覆盖 **Go 订阅** 用量，Key 必须被 Go 订阅覆盖（个人 Key 或服务账号 Key；Go Teams
  需成员个人 Key）；普通 Zen / Console 余额不在此端点内。
- DeepSeek 余额接口返回 `balance_infos` 数组；若同时存在 CNY 与 USD，页面/OLED 优先显示 CNY 项。
- 没有 SNTP 对时（刚开机还没同步 NTP）时，重置倒计时显示 `--`，百分比仍正常显示。
- 账号由独立 fetch 任务逐个抓取（每次刷新周期内每个账号一次 HTTPS 请求，TLS 不阻塞主任务），单个账号失败 15 秒后重试，不影响其他账号与屏幕刷新。
- 配置（含 API Key）明文保存在设备 NVS；Web 配置为 HTTP 明文，请仅在可信局域网使用。
- 仅支持单个 WiFi 记忆（换网需长按 BOOT 配网或网页烧录配置）；OLED 仅内嵌固定中文子集，账号名称请使用英文 / 数字；OTA 只检查正式版通道（测试版需网站/USB 刷写）。
- 趋势历史仅保存在 RAM（每账号 36 个样本，重启后清空）；预测为线性外推，仅供参考。
