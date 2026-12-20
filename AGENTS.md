# AGENTS.md

面向在本仓库中工作的编码代理的项目约定与操作指引。面向用户的说明见 `README.md`（中文）与 `README_EN.md`（英文）。

## 项目概览

- 硬件：ESP32-C3 Zero（4MB Flash，无 PSRAM）+ SSD1306 128×64 OLED（I2C）+ WS2812 LED + BOOT 按键。
- 框架：ESP-IDF v5.5.x，纯 C 工程；`sdkconfig` 由 `sdkconfig.defaults` 生成，不入库。
- 功能：轮询多个数据源并在 OLED 上分页显示——
  - OpenCode Go 订阅用量（5 小时 / 每周 / 每月百分比 + 重置倒计时；额度用尽显示专用提示页）；
  - DeepSeek 官方 API 余额（总额、赠金、充值，支持 CNY/USD）。
- 最多 6 个账号，自动轮换 + 滑动动画；短按 BOOT 翻页并暂停自动轮播 30 秒；长按 BOOT 3 秒进入 WiFi 配网。
- 配网（SoftAP + Captive DNS，仅 WiFi）与监视器设置（局域网网页：账号、语言、刷新/轮换间隔、LED）分离。

## 常用命令

- 构建：
  ```bash
  source <ESP-IDF 目录>/export.sh
  idf.py set-target esp32c3   # 首次
  idf.py build
  ```
- 烧录/日志（**仅在开发板已接入并获确认时**）：
  ```bash
  idf.py -p /dev/cu.usbmodem* flash monitor
  ```
- 重新生成字体（仅在改动中文字集时，需要 Pillow）：
  ```bash
  python3 -m venv /tmp/fontgen && /tmp/fontgen/bin/pip install pillow
  /tmp/fontgen/bin/python tools/gen_fonts.py [字体路径]
  ```
- 网页内联 JS 语法检查：把 `<script>` 内容抽出后 `node --check`。

## 目录与职责

| 路径 | 职责 |
| --- | --- |
| `main/main.c` | 入口、WiFi 连接/配网流程、按键/触摸事件、LED 模式输出、页面表与轮换（滑动动画）、历史样本与预测、待机时钟/息屏、独立 fetch 任务（逐账号抓取，结果互斥锁快照） |
| `main/config.h` | 管脚（含 PCB2 触摸焊盘 GPIO0/1）、AP 名称前缀/密码、数据端点、默认值与上下限 |
| `main/settings.c/.h` | NVS 配置（WiFi、刷新/轮换间隔、语言、LED、最多 6 个账号），互斥快照存取 |
| `main/display.c/.h` | SSD1306 I2C 驱动（含开关屏/对比度/电荷泵；地址与 SDA/SCL 引脚由 `display_init(addr, sda, scl)` 传入，来自设置；配置地址无响应时自动扫描 7 位 I2C 总线，优先 0x3C/0x3D，成功后由 `display_i2c_addr()` 返回并由 `app_main()` 写回设置）、帧缓冲 + 离屏缓冲、滑动动画合成、ASCII/中文绘制 |
| `main/fonts_data.c/.h` | **生成文件**：等宽字体数据（8×8 英文单元 + 16×16 中文子集，不要手改） |
| `main/led.c/.h` | WS2812（RMT copy encoder）底层输出 |
| `main/usage.c/.h` | 统一 HTTPS GET + cJSON 解析：OpenCode 用量、DeepSeek 余额 |
| `main/ui.c/.h` | OLED 各页面：标题条、汇总页、OpenCode 页、限额用尽页、DeepSeek 页、趋势页（sparkline+预测）、待机时钟、错误页、消息页、配网页 |
| `main/face.c/.h` | 待机表情程序化渲染器：7 种表情（含飙车）+ 随机动作，128×64 1bpp，纯自有绘制（禁止引入 RoboEyes 等第三方眼库） |
| `main/touch.c/.h` | PCB2 触摸焊盘软件 RC 电容检测（TP1=GPIO0、TP2=GPIO1；ESP32-C3 无硬件触摸外设，内部上拉充电时间测量 + 基线校准/去抖） |
| `main/provision.c/.h` | 烧录配置导入：读取 `provision` 分区（`OCPV` 头 + JSON + CRC32）→ `settings_set()` 写入 NVS → 擦除分区 |
| `main/web.c/.h` | HTTP 服务器（`/`、`/status`、`/scan`、`/save`、`/backup`、`/restore`）、Captive DNS、账号结果快照 |
| `main/ota.c/.h` | OTA 升级：`ota_init()` 加载 NVS 缓存并标记当前镜像有效（`esp_ota_mark_app_valid_cancel_rollback`）；每日/手动请求检查正式版 `https://c3.xwrt.dev/firmware/manifest.json`（只接受 `channel=stable`，按版本号比较，stable 同版本高于 `-test` 后缀）；一次性任务下载到备用 `ota_0/ota_1` 分区、SHA-256/大小校验、`esp_ota_set_boot_partition` 重启；主循环在 OTA 任务期间暂停 fetch 任务 |
| `main/temp.c/.h` | 内部温度传感器（ESP32-C3 TSENS，`esp_driver_tsens`）：`temp_init()`/`temp_update()` 每 5 秒更新缓存并追加 60 点环形历史（最近 5 分钟），`temp_get_celsius()`/`temp_history_snapshot()` 供 `/status` 读取（`temp_c` 可 null、`temp_history` 数组） |
| `main/www/portal_{zh,en}.html` | AP 配网页（仅 WiFi），通过 EMBED_TXTFILES 嵌入 |
| `main/www/index_{zh,en}.html` | STA 设置页（多账号状态 + 账号编辑 + LED/间隔/语言），通过 EMBED_TXTFILES 嵌入 |
| `tools/gen_fonts.py` | 生成 `main/fonts_data.c`（中文字集在 `CJK_CHARS`） |
| `tools/font8x8_basic.h` | 公共领域 8×8 ASCII 字体源 |

## 代码约定

### 语言与资源
- 纯 C（禁止 C++ 语法，如 lambda、raw string）；新增组件依赖同步写入 `main/CMakeLists.txt` 的 `REQUIRES`。
- 嵌入页面通过 `EMBED_TXTFILES`，符号名为 `_binary_<文件名把点换成下划线>_start`；新增页面须加入 `main/CMakeLists.txt`。
- ESP32-C3 约 400KB SRAM：避免大缓冲/大栈；主任务栈 12KB，独立 fetch 任务栈 12KB（TLS 握手在 fetch 任务中进行）。

### 并发与状态
- 主任务负责 OLED、LED、按键、触摸扫描和页面轮换；网络抓取在独立 fetch 任务；httpd/DNS 运行在独立任务。结果与历史由 `s_data_lock` 互斥锁保护，主任务通过版本号快照（`s_data_version`）按需同步。
- 共享配置只能通过 `settings_get()` / `settings_set()` 快照访问，不要直接读写内部变量。
- `/status` 的账号结果通过 `web_update_account()` / `web_reset_accounts()` 维护；网页改配置后置一次性标志，主循环通过 `web_consume_config_changed()` 消费。
- 配置变更处理：仅当账号列表或刷新间隔变化时才重置抓取周期；语言、轮换间隔、LED 变更就地生效，不重置已抓取结果。
- fetch 任务按刷新周期逐账号抓取（单次 HTTP 超时 10 秒），主任务以 10ms tick 独立处理按键/动画/LED，抓取期间屏幕不卡顿；每次结果更新递增版本号并通知主任务重绘。

### OLED（`display.c` / `ui.c`）
- 128×64 单色；帧缓冲为 8 页 × 128 字节，每字节为一列上的垂直 8 像素。
- 页面结构：顶部 8px 标题条（账号名 + 页码）y=0..6；三行用量行起点 y=7/26/45；标签 16px，百分比 12px 底部对齐，倒计时 8px，进度条 3px（1px 外框 + 1px 填充）。
- 绘制文字/数值前必须用 `display_*_width` 计算宽度，避免超出 128px；账号名超长截断，且仅允许可打印 ASCII（由保存接口清洗）。
- 切页动画：`display_alt_begin()` 将新页画入离屏缓冲（期间 `display_flush()` 为空操作），随后 `display_alt_slide(steps, delay)` 合成旧帧/新帧并逐帧刷新；非动画重绘直接画主缓冲再 `display_flush()`。
- OpenCode 任一窗口额度用尽（`limited` 或百分比 ≥100%）时显示限额用尽页（`已限流 / LIMITED` + 16px 倒计时 + `后重置 / TO RESET`），倒计时取所有用尽窗口最晚的 `resetsAt`，不再绘制任何进度条。

### 字体
- 全部字体等宽（固定步进）：英文 `font_ascii` 8×8 保留原始单元内位置（bit0 为最左列），每个字符固定 8px 单元（`scale` 时 8×scale），不再按字形修剪宽度；12px 字号把 8×8 最近邻放大 1.5×，步进固定 12px（`display_text_ascii_12*`）；中文 16×16 步进固定 16px。
- `display_ascii_width()` / `display_text_ascii_12_width()` 返回 `字符数 × 单元宽度`；字号/步进常量在 `display.c`（`ASCII_CELL=8`、`ASCII12_CELL=12`、`FONT_CJK_SIZE=16`）。
- **墨迹边界（排版必须遵守）**：`tools/gen_fonts.py` 强制中文 16×16 字形的墨迹落在单元内第 1..14 行/列（四周至少 1px 空白）；8×8 英文字母/数字墨迹占行 0..6，带下伸部的字母（g/j/p/q/y）到行 7，因此标题条账号名统一转为大写绘制（`draw_page_header`），保证只占行 0..6；12px 英文数字墨迹占单元行 0..10（下伸部到行 11）。
- 页面墨迹行号约定（各元素之间至少留 1 行空白）：标题条 0..6；用量三行 y=7/26/45（标签墨迹 y+1..y+14，进度条 y+16..y+18）；限额页标题框 y=10（英文 12px y=13）、倒计时 y=27、`后重置` 框 y=45（英文 8px y=50）；消息页 `OPENCODE GO` y=4、标题框 y=22、副标题 y=48；账号错误页标题框 y=22、副标题 y=48；配网页 `OPENCODE GO` y=2、标题框 y=15（英文 y=18）、信息行 y=36/45/54；DeepSeek 页金额 y=10、明细行框 y=31/47；汇总页行 y=8 起每行 9px（最多 6 行，值右对齐）；趋势页图框 (1,9,126,26)、绘图区 x=4..123/y=11..32、当前值 12px y=36、预测行框 y=48（中英混排 12/16px，超宽时自动降为 8px ASCII）；待机时钟日期 y=4、24px 时间 y=16、分隔线 y=39、摘要 y=46。
- 中英混排辅助 `draw_mixed_centered()`：ASCII 用 12px、CJK 用 16px，总宽 > 126 时 ASCII 降为 8px（y+8 对齐基线）。
- 页面表（`main.c`）：`total_pages(count, flags)` = `[汇总页(≥2账号且 DISP_FLAG_OVERVIEW)] + 每账号 [用量页 + (DISP_FLAG_TREND ? 趋势页 : 0)]`；`resolve_page()` 解析为 `PAGE_SUMMARY` / `PAGE_USAGE` / `PAGE_TREND`。账号数 ≥1 时页数 ≥1；页数 >1 时短按翻页。`OVERVIEW` 标题条为 ASCII。**表情与时钟不是普通轮换页，而是待机显示项。**
- 显示内容开关（`display_flags`）：`DISP_FLAG_OVERVIEW/TREND` 控制页面存在与否；`DISP_FLAG_ROLLING/WEEKLY/MONTHLY` 控制 OpenCode 页显示哪些行（`ui_usage_screen` 动态选行，n 行时 `y0 = 7 + (57 - n*19)/2`，行距 19px）；`DISP_FLAG_DS_BREAK` 控制 DeepSeek 赠金/充值两行（关闭时金额垂直居中 y=24，不可用提示 y=28）。保存接口保证至少开启一个 OpenCode 窗口行（否则强制开启 rolling）。位 6 保留未用（旧固件的 face 位在加载时被 `& DISP_FLAG_ALL` 清掉）。
- 主屏显示模式（`screen_mode`）：`SCREEN_MODE_USAGE`（默认，用量/汇总/趋势页面）/ `SCREEN_MODE_CLOCK`（始终仅时钟）/ `SCREEN_MODE_FACE`（始终仅表情）。纯时钟/表情时 `disp` 保持 `DISP_PAGE`：不进入待机/不自动翻页，渲染分支按 1s 时钟或 80ms 表情（表情按 `rotate_sec` 轮换已启用表情，初始表情按当前状态选择，无有效数据时 `FACE_IDLE`）；`screen_timeout_sec` 仍进入 `DISP_OFF`，短按 BOOT/触摸仅唤醒或立即刷新，不翻页；长按配网、后台抓取与 LED 照常。
- 待机显示（`main.c`，`DISP_STANDBY`）：仅 `SCREEN_MODE_USAGE` 下空闲超过 `clock_timeout_sec` 进入待机（`screen_timeout_sec` 优先，超时进入 `DISP_OFF` 发 `0xAE` 并关闭电荷泵 `0x8D 0x10`）。`standby_mode`：`STANDBY_CLOCK`（仅时钟）、`STANDBY_FACE`（仅表情）、`STANDBY_BOTH`（按 `rotate_sec` 在时钟/表情间轮换；进入待机时从时钟开始，`standby_item` 0=时钟 1=表情，切换时用 `display_alt_begin()/display_alt_slide()` 滑动动画）。待机渲染：表情 80ms/帧（约 12fps），时钟 1s/帧；唤醒按键/网页保存回到 `DISP_PAGE` 并重置空闲计时，不翻页。`DISP_PAGE` 下正常页面固定 1s 重绘。
- 表情渲染（`face.c`）：`face_render(t_ms, mood, allow_racing)` 清屏→绘制→`display_flush()`，由待机分支调用（无标题条，全屏 128×64）；`allow_racing` 来自 `face_mask & FACE_MASK_RACING`。
- 待机表情多选与轮换：进入待机时用 `pick_face_mood(compute_face_mood(...), cfg->face_mask)` 作为初始表情；待机显示表情时每 `rotate_sec` 通过 `next_enabled_mood(current, mask)`（顺序 HAPPY→RACING→IDLE→WORRIED→STRESSED→DIZZY→SLEEPY，仅取已启用项）轮换表情；`FACE_RACING` 既是可轮播的独立表情（`face_render` 在 `mood == FACE_RACING` 时持续渲染飙车姿态），也会在 HAPPY 且启用 racing 位时作为彩蛋按约 1/6 概率出现（`STANDBY_FACE` 每个间隔切换一次，`STANDBY_BOTH` 每次切回表情时切换；仅一种启用时不变），切换带滑动动画。`pick_face_mood(wanted, cfg->face_mask)` 在所需情绪被禁用时按固定优先级回退到最接近的已启用情绪（如 STRESSED→WORRIED→HAPPY→IDLE…），至少保留一种情绪（保存/导入接口拒绝无情绪位的配置，NVS 加载非法值回退默认）；配置来源：设备网页「待机表情」复选与烧录配置 JSON `face{idle,happy,worried,stressed,dizzy,sleepy,racing}`。`compute_face_mood(cfg, results, net)` 在 `main.c`：断网→`FACE_SLEEPY`；无有效数据且出错→`FACE_DIZZY`、无数据→`FACE_IDLE`；最差 ≥90%/限流/余额不可用→`FACE_STRESSED`；≥75% 或余额 ≤10 或存在错误→`FACE_WORRIED`；否则 `FACE_HAPPY`。动画全部由 `t_ms` 伪随机驱动（眨眼含偶发双眨、瞳孔扫视、2.6s 周期的 1.0s 变化姿态、抖动/汗珠/泪滴/zzz/泡泡等）；开心情绪每 6 个周期左右会触发一次约 1.2s 的**飙车姿态**（护目镜/墨镜 + 速度线 + 格子旗 + GO! + 抖动），配色块均用纯几何/像素绘制，不依赖字体点阵。**不要引入 RoboEyes 或其它第三方眼库**。
- 待机/息屏：`DISP_PAGE` / `DISP_STANDBY` / `DISP_OFF`。空闲时间以最后一次 BOOT 按键、网页保存或唤醒时刻起算；`screen_timeout_sec` 优先于 `clock_timeout_sec`；息屏用 `display_set_power(false)`（`0xAE` + 关电荷泵 `0x8D 0x10`，唤醒恢复 `0x8D 0x14` + `0xAF`），期间跳过渲染但抓取/LED 继续；进入/离开待机或息屏时强制重绘，返回 `DISP_PAGE` 时重置轮换计时；唤醒按键不翻页。对比度用 `display_set_contrast()`，配置变化时应用。
- 趋势数据：`history_t`（每账号 36 个 `hist_sample_t`，main.c 中 fetch 任务写 `s_data_hist`、主任务渲染快照 `s_ui_hist`，随配置重置清空）；成功抓取时记录：OpenCode 为三窗口最大百分比 ×100，DeepSeek 为余额（分）；`ts` 仅在 SNTP 对时后写入（≥1.7e9），预测要求 ≥2 样本且跨度 ≥ `TREND_MIN_SPAN_SEC`（60s）。
- 中文：16×16 子集 `font_cjk`（bit15 为最左列），只包含界面实际用到的字。
- 新增中文文案必须：把字加入 `tools/gen_fonts.py` 的 `CJK_CHARS` → 运行脚本重新生成 `main/fonts_data.c`（提交生成物）；不得手改生成文件。

### 数据源（`usage.c`）
- OpenCode：`GET https://opencode.ai/inference/go/v1/usage`（Bearer Key），解析 `usage.rolling/weekly/monthly` 的 `percent` / `status` / `resetsAt`（ISO8601 UTC）。
- DeepSeek：`GET https://api.deepseek.com/user/balance`（Bearer Key），解析 `is_available` / `balance_infos`（同时存在多币种时优先 CNY）；余额字段为字符串，需用 `strtod` 兼容。
- 统一走 `http_get_json()`（`esp_http_client` + `esp_crt_bundle`，10s 超时，768B 响应缓冲）；HTTP 状态映射到 `usage_err_t`。
- 失败时保留旧的 `valid` 数据但写入 `err/http_status/fetched_at`；单个账号失败后整个周期 15 秒重试。

### 配置与 NVS（`settings.c`）
- 字段：`ssid` / `pass` / `refresh_sec` / `rotate_sec` / `lang` / `led_mode` / `led_brightness` / `screen_contrast` / `display_flip`（NVS 键 `flip`，默认 0）/ `clock_timeout_sec`（待机进入时间）/ `screen_mode`（`SCREEN_MODE_USAGE` / `CLOCK` / `FACE`，NVS 键 `scr_mode`，默认 USAGE）/ `standby_mode`（`STANDBY_CLOCK` / `STANDBY_FACE` / `STANDBY_BOTH`，NVS 键 `stby`，默认 BOTH）/ `screen_timeout_sec` / `tz_offset` / `oled_addr` / `oled_sda` / `oled_scl`（NVS 键 `oled_a` / `oled_s` / `oled_c`，默认 0x3C/4/5）、`display_flags`（`DISP_FLAG_*` 位掩码，NVS 键 `disp`，默认全开 0x3F）、`face_mask`（`FACE_MASK_*` 位掩码，NVS 键 `face`，默认 `0x7F` = 7 种表情（含飙车）全开；位 6 现在是 `FACE_MASK_RACING` 表情位，任何位为 0 全空时回退默认）/ `account_count` / `accounts[6]`。
- 新增或修改字段必须同步：`settings.h`（结构体与默认值）→ `settings.c`（读写与范围校验）→ `web.c`（`/status` 与 `POST /save`；如有配置备份需同步 `apply_settings_json`/`backup_handler`）→ 中英文 `index_*.html` → `README.md` / `README_EN.md` / 本文件。
- 账号整块以 blob 存取；保留旧单 Key（NVS 键 `key`）迁移为第一个 OpenCode 账号的逻辑。
- API Key 明文存于 NVS，但**不得回传给网页**：只返回 `key_hint`，编辑时用 `old` 下标沿用旧 Key。
- 分区（`partitions.csv`，4MB）：`nvs`（0x9000/24KB）、`phy_init`（0xF000/4KB）、`ota_0`（0x10000/1.5MB）、`ota_1`（0x190000/1.5MB）、`otadata`（0x310000/8KB）、`provision`（0x312000/8KB）。合并固件写入 0x0（bootloader+分区表+app@0x10000+ota_data_initial@0x310000）；首次升级到 OTA 分区布局需网页/USB 完整烧录一次，之后 OTA 写入另一 app 分区。
- 上下限：`MAX_ACCOUNTS=6`，刷新 15–3600s，轮换 5–120s（默认 10），LED 亮度 5–100%，对比度 20–255（默认 207），待机时钟/息屏 0–3600s（默认 30/0），时区 -12..14（默认 8）；OLED 配置 `oled_addr`（默认 0x3C，范围 0x08–0x77）、`oled_sda`/`oled_scl`（默认 4/5，合法引脚 GPIO2–8、GPIO20–21，保留 GPIO0/1 触摸、GPIO9 BOOT、GPIO10 LED，且不相同，VCC/GND 固定 3V3/GND 不配置），由 `settings_valid_oled()` 校验。

### LED（`led.c` / `main.c`）
- WS2812 接 GPIO10，RMT copy encoder；`led_output()` 做颜色去重，`led_update()` 按 `led_mode` 输出。
- 模式：`status`（跟随状态呼吸）/ `off` / `red`（纯红常亮）/ `green`（纯绿常亮）/ `rainbow`（6 色闪烁，260ms 切换 + 明暗交替）。
- `settings.h` 的 `LED_MODE_*` 枚举、`web.c` 的字符串映射、英文/中文页面下拉选项三处必须同步。

### Web（`web.c` / `www/*.html`）
- 四份页面：`portal_{zh,en}.html`（AP 配网，仅 WiFi）与 `index_{zh,en}.html`（STA 监视器设置）；中英文页面、内联 CSS/JS 必须成对同步修改。
- `GET /` 依据当前模式与 `?lang=en|zh` 返回对应页面；`GET /status` 返回状态 JSON（含 `temp_c`/`temp_history` 与 `ota{available,version,days,size,progress,status,error}`）；`GET /scan` 扫描 WiFi；`POST /ota/check` / `POST /ota/install` 触发 OTA 检查/安装（仅联网模式，配网 AP 返回 403）；`POST /save`：
  - AP 模式：`application/x-www-form-urlencoded` 表单 `ssid, pass` → 保存后约 1.2 秒重启；
  - STA 模式：JSON `{refresh, rotate, lang, led:{mode, brightness}, screen:{contrast, flip, mode, clock, standby, off, tz}, display:{overview, trend, rolling, weekly, monthly, ds_breakdown}, accounts:[{type,name,key,old}]}` → 立即生效不重启；`key` 为空且 `old` 有效时沿用旧 Key，`old:null` 时必须提供 `key`；`display` 全关时强制开启 `rolling`；`screen.flip` 为布尔（显示翻转 180°）；`screen.mode` 取 `usage`/`clock`/`face`；`screen.standby` 取 `clock`/`face`/`both`。
- `GET /backup`（仅联网模式，配网 AP 返回 403）：导出配置备份 JSON `format:"ocmon-backup", version:1, fw, settings{refresh,rotate,lang,led,oled,face,display,screen{...mode...},accounts[{type,name,has_key}]}`；**绝不包含 WiFi 密码与 API Key**。
- `POST /restore`（仅联网模式，配网 AP 返回 403，限 2048B body）：校验 `format/version/settings` 后用与 `/save` 相同的 `apply_settings_json()` 解析；账号无 `key` 时优先按同类型同名称、否则同下标同类型沿用旧 Key，未匹配则保留空 Key 占位；成功后置配置变更标志（OLED 参数变化由主循环重启）。备份导入导出页面由 `index_{zh,en}.html` 提供。
- Captive DNS 对任意 A 查询返回 AP IP；404 处理在 AP 模式下跳转 `http://192.168.4.1/`，STA 模式跳转 `/`。
- 页面只使用相对路径 `fetch`，不引入外部 CDN/字体/脚本（设备离线可用）。
- 配置页为响应式 Tab 布局（状态/账号/屏幕与显示/设备与备份；桌面端双列），状态页显示芯片温度曲线，设备页含 OTA 检查/安装与配置备份导入导出；屏幕页含显示方向翻转 180°（`display_set_flip()` 发送 SSD1306 `0xA0/0xC0` 或 `0xA1/0xC8`，保存后立即生效并重绘）。

### 烧录配置导入（`provision.c`）

- **OTA 更新**：`ota.c` 每日（`OTA_CHECK_INTERVAL_SEC=86400`）或网页手动检查 `https://c3.xwrt.dev/firmware/manifest.json`，只接受 `channel=stable`；版本比较打印 `APP_VERSION` 数值三段，同数值无后缀正式版 > `-test` 等预发布后缀；有更新时主循环暂停 fetch 任务启动一次性 OTA 任务，下载到 `esp_ota_get_next_update_partition()`，校验 size/SHA-256 后 `esp_ota_set_boot_partition()` 重启，失败保留旧固件；启用 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`，`app_main` 在 Web 启动后调用 `ota_mark_valid()`。OLED 在可用页面轮换末尾增加 OTA 提示页，并在检测到更新时临时显示 4 秒提示页（显示新版本与“已发布 N 天”）；纯时钟/表情模式在检测到更新时也临时显示该提示。网站固件通道：正式版 `web-flasher/public/firmware/`、测试版 `web-flasher/public/firmware/test/`（`sync-firmware.sh [stable|test] [version]`）；页面可选正式/测试通道手动刷写，OTA 只读正式 manifest。
- 网页在线烧录可选的“烧录时写入配置”由 flasher 在浏览器本地生成 blob（`OCPV` magic + version 1 + 长度 + JSON 的 CRC-32），写入 `provision` 分区（0x312000，8KB，独立于合并镜像；烧录时由 flasher 把 provision blob 合并进从 0x0 起始的单份镜像）。
- Blob 格式：偏移 0..3 `"OCPV"`，4 版本=1，5..7 保留，8..11 payload 长度（u32 LE，≤8176 = 8KB 分区减 16 字节头），12..15 CRC-32（zlib/ISO-HDLC，小端），16.. UTF-8 JSON；JSON 字段与 `web.c` 的 `POST /save` 同一结构：`wifi{ssid,pass}`、`oled{addr,sda,scl}`、`face{idle,happy,worried,stressed,dizzy,sleepy,racing}`、`lang`、`refresh`、`rotate`、`led{mode,brightness}`、`screen{contrast,flip,mode,clock,standby,off,tz}`、`display{overview,trend,rolling,weekly,monthly,ds_breakdown}`、`accounts[{type,name,key}]`（空 key 条目忽略；也可只填部分字段，缺失项保留 NVS/默认值）。
- `app_main()` 顺序：`settings_init()` → `provision_import_and_clear()` → `display_init(cfg.oled_addr, cfg.oled_sda, cfg.oled_scl)`（因此烧录配置里的 OLED 地址/引脚在首次启动即生效）→ `wifi_init()`…；`display_init` 失败仅记录日志并继续（无屏仍可通过网页修改配置）。
- `app_main()` 在 `settings_init()` 之后调用 `provision_import_and_clear()`：空白分区直接忽略；magic/长度/CRC/JSON 任一不合法则记录日志并清除分区（安全回退到配网/默认设置）；成功则 `settings_set()` 后立即擦除整个分区，避免凭据残留在裸分区；若 `settings_set()` 或 payload 读取失败则保留分区以便下次启动重试（并记录日志）。分区表变更后必须同步 `web-flasher/scripts/sync-firmware.sh`（读取本仓库 `partitions.csv` 输出 `provision_offset` / `provision_size` 到 manifest）。
- 安全：烧录配置只在浏览器本地生成并写入 USB 设备，绝不上传服务器/写入 D1 日志。

### 按键与轮换（`main.c`）
- 短按（多账号）：切到下一页 + 滑动动画 + 暂停自动轮播，最后一次按键 30 秒后自动恢复轮播；单账号：立即触发刷新周期。
- 触摸焊盘（PCB2）：`touch_scan()` 每约 20 ms 扫描一次（主循环 10 ms tick 节流）；TP1（左，GPIO0）多页时上一页、TP2（右，GPIO1）下一页，暂停轮播 30 秒；单页任一焊盘立即刷新；同时触摸两焊盘立即刷新；待机/息屏时仅唤醒不翻页；长按配网仍由 BOOT 承担。触摸检测是软件 RC 充电时间测量（内部上拉 + 基线校准/去抖），阈值在 `touch.c` 顶部常量。
- 长按 3 秒：断开 STA、进入 APSTA 配网（DNS + 配网页），10 分钟无操作重启。

## 修改后验证

1. `idf.py build` 必须无 error、无 warning。
2. 改网页：抽出四份 HTML 的内联 JS 做 `node --check`；改动 `/status`、`/save`、`/backup`、`/restore` 字段时核对 `web.c` 与页面 JS 字段完全一致。
3. 改 OLED 文案或排版：核对 128×64 边界、所需汉字已加入字集并重新生成、中文/英文与单账号/多账号/限额用尽等状态都成立。
4. 改配置字段：核对默认值、NVS 读写、`/status`、`POST /save`、页面表单与 `README.md`。
5. 仓库无自动化测试；硬件相关改动在回复中写明已验证项与未验证项（如开发板未接入、未烧录）。
6. 同步更新 `README.md`、`README_EN.md` 与本文件；**公开文档与提交内容不得包含隐私信息**（本地绝对路径、用户名、真实邮箱、真实 API Key、内网地址等）。

## 禁止事项

- 不提交 `build/`、`sdkconfig`（已在 `.gitignore` 中忽略）、真实 API Key 或任何凭据。
- 不在网页或 HTTP 接口中回传已保存的完整 API Key。
- 不引入 C++、外部前端依赖或需要联网的页面资源。
- 未确认开发板接入前不执行烧录/串口占用命令。
- 不手改 `main/fonts_data.c`；不在文档中写入本机路径或个人信息。

## Git

- 默认分支：`main`。
- 提交信息用简短祈使句，可选模块前缀：`oled:`、`web:`、`led:`、`usage:`、`settings:`、`docs:`。
- `.gitignore` 已忽略 `build/`、`sdkconfig`、`managed_components/` 等生成物，提交前确认 `git status` 不含生成文件或敏感内容。
