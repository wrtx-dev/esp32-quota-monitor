# 固件代码全量评审问题清单

- 评审范围：`main/*.c/.h`、`main/www/*.html`、固件构建与分区配置及公开文档
- 评审方式：多个只读 reviewer 子代理分模块独立评审，人工去重合并
- 状态图例：`[ ]` 待修复　`[x]` 已修复并通过复核
- 说明：每项问题单独修复，修复后由 reviewer 子代理复核；未通过则继续修改直至通过。

## 高严重度（High）

### [x] F01 响应体超长被静默截断
- 位置：`main/usage.c:15-38`
- 问题：`HTTP_EVENT_ON_DATA` 在 `ctx->len` 满后静默丢弃剩余分块，不设溢出标志也不打日志；超长有效响应会变成难以定位的 `USAGE_ERR_PARSE`。
- 建议修复：在 `http_ctx_t` 增加溢出标志，超出缓冲剩余空间时置位并记录日志，最终返回明确错误（或按上限流式解析/检查 `Content-Length`）。

### [x] F02 响应字段缺失/非法被静默当成 0 值
- 位置：`main/usage.c:116-136, 205-210, 253-288`
- 问题：`parse_meter()` 在 `percent/status/resetsAt` 全部缺失或类型错误时仍返回 true，产生 `0%`；`json_number_or_str()` 对缺失值返回 0，对 `strtod("garbage")` / `nan` / `inf` 不校验结束指针与 `isfinite()`。接口异常时会显示 `0%` / `0.00` 余额而不是解析错误。
- 建议修复：要求 `percent` 为数值、`status`/`resetsAt` 存在时类型合法；余额字段缺失或非数值/非有限值返回 `USAGE_ERR_PARSE`。

### [x] F03 Captive DNS 响应头构造错误
- 位置：`main/web.c:50-115`
- 问题：`tx[6..7]` 当作 QDCOUNT 写入，实际对应 ANCOUNT；QDCOUNT/NSCOUNT/ARCOUNT 直接从查询复制；`tx[2]=0x81` 清掉 AA 位；带 EDNS（ARCOUNT=1）的查询会返回声明了额外记录却无对应数据的畸形响应。
- 建议修复：显式构造 bytes 4-11（`QDCOUNT=1`、`ANCOUNT=ancount`、`NSCOUNT=0`、`ARCOUNT=0`），标志位显式设置 QR/AA/RD，仅复制 question 部分。

## 中严重度（Medium）

### [x] F04 NVS 写入错误被忽略且失败时不回滚内存快照
- 位置：`main/settings.c:154-184, 207-218`
- 问题：`save_locked()` 忽略所有 `nvs_set_*`/`nvs_erase_key()` 返回值，只检查 `nvs_commit()`；`settings_set()` 在保存前就覆盖 `s_settings`，保存失败时不恢复，导致内存与 NVS 不一致。另 `nvs_get_blob("accs")` 未校验返回长度，短 blob 可能部分填充账号数组。
- 建议修复：逐项检查 NVS 返回值，失败即返回 false 并清理；先写入临时副本、保存成功后再更新 `s_settings`；读取账号 blob 时要求长度等于 `sizeof(s_settings.accounts)` 并校验 NUL 结尾与 `account_count` 范围。

### [x] F05 配置变更标志存在丢失更新的竞态
- 位置：`main/web.c:191-195`（`main/main.c:839` 调用）
- 问题：`web_consume_config_changed()` 读后立即清零，httpd 任务可能在两步之间置 true，导致主任务漏掉配置变更，继续使用旧快照。
- 建议修复：用互斥锁/临界区保护，或改用原子交换/版本号计数。

### [x] F06 `/status` 网络状态只在启动时更新
- 位置：`main/main.c:794, 959-980`
- 问题：`web_set_net()` 只在启动和进入配网时调用；STA 掉线或 DHCP 变更 IP 后 `/status` 仍报告旧的 `connected` 与 IP。
- 建议修复：主循环中跟踪 `net` 状态和 IP 变化，变化时调用 `web_set_net()`（断线时更新 connected=false）。

### [x] F07 页数减少后主循环 `page` 索引越界未收敛
- 位置：`main/main.c:761, 859-895, 919-944, 1043`
- 问题：`render_page()` 只钳制局部副本，`monitor_loop()` 的 `page` 在 `display_flags` 变更导致 `tp` 减小时仍可能越界，后续翻页/轮换基于旧索引跳页或错页。
- 建议修复：配置变更后重新计算 `tp` 时钳制/取模 `page`，并同步动画与轮换状态。

### [x] F08 WiFi SSID/PSK 被截断且忽略配置失败
- 位置：`main/main.c:166-174, 181-199`
- 问题：`wifi_apply_sta_config()` 用 `sizeof(...) - 1` 拷贝，合法 32 字节 SSID 被截成 31 字节、64 字符 PSK 被截成 63 字符；`esp_wifi_set_config()` 返回值被忽略。
- 建议修复：按字段完整长度正确处理 SSID/PSK（不强行保留多余 NUL 丢掉末字符），检查并记录 `esp_wifi_set_config()` 失败。

### [x] F09 配网超时按固定 10 分钟而非空闲 10 分钟
- 位置：`main/main.c:259-270`（对照 `README.md:107` / `README_EN.md:121` / `AGENTS.md`）
- 问题：实际从进入配网起固定 10 分钟重启，文档写的是“10 分钟无操作重启”，用户操作中会被重启。
- 建议修复：在 HTTP/DNS 活动时刷新活动时间戳，仅在空闲超过 10 分钟后重启（或统一文档语义）。

### [x] F10 OLED 引脚校验允许与触摸/BOOT/LED 冲突的引脚
- 位置：`main/settings.c:15-24`（另见 `main/web.c`、`main/www/index_*.html` 提示）
- 问题：`settings_valid_oled()` 接受 GPIO0-10，包含触摸焊盘 GPIO0/1、BOOT GPIO9、WS2812 GPIO10；配成这些引脚会与 I2C 互相破坏。
- 建议修复：校验中排除 0/1/9/10（并同步网页/烧录端提示与文档）。

### [x] F11 编辑账号沿用旧 Key 时类型被强制覆盖为旧类型
- 位置：`main/web.c:687-700`
- 问题：`key` 为空且 `old` 有效时，代码用 `old[idx].type` 覆盖请求中的 `type`，用户切换类型会被静默忽略，且回退名称仍按请求类型生成，type 与 name 不一致。
- 建议修复：只沿用旧 `api_key`，保留请求的类型（或显式拒绝换类型但不换 Key），并在解析后统一生成回退名称。

### [x] F12 部分 `display`/`face` JSON 对象会清空未提供的开关
- 位置：`main/web.c:575-631`、`main/provision.c:150-198`
- 问题：两个嵌套对象从 0 起算，缺失布尔键被当成 false，导致只提供部分字段时清掉已有的/默认的显示开关与表情位，违背“缺失字段保留 NVS/默认值”的约定。
- 建议修复：从现有 `cfg->display_flags` / `cfg->face_mask` 起算，只覆盖 JSON 中显式出现的键，最后再套用“至少保留 rolling / 至少保留一种表情”的不变量。

### [x] F13 SSD1306 寻址模式与页地址命令不匹配，且忽略 I2C 错误
- 位置：`main/display.c:29, 120-130`
- 问题：初始化启用水平寻址模式，但 `flush_main()` 每页用仅页寻址模式生效的 `0xB0|page`/`0x00`/`0x10` 命令；数据传输错误也被忽略，一次 NACK 就可能导致后续帧整体偏移。
- 建议修复：统一为页寻址模式或每页用 `0x21`/`0x22` 设定列/页范围；检查 `i2c_master_transmit()` 返回值并记录/恢复。

### [x] F14 display_init 初始清屏在 s_ready 置位前被跳过
- 位置：`main/display.c:88-93`
- 问题：`display_init()` 在 `s_ready = true` 之前调用 `display_clear()/display_flush()`，`flush_main()` 因 `!s_ready` 直接返回，上电可能显示随机 GDDRAM 内容。
- 建议修复：初始化命令成功后先置 `s_ready = true` 再清屏刷新，失败时保持 false。

### [x] F15 配网页标题副标题（SSID）未做宽度限制
- 位置：`main/ui.c:201-211`（`main/main.c:755, 1135` 传入 `cfg.ssid`）
- 问题：`draw_title()` 用 `display_text_ascii_centered(48, sub, 1)` 直接绘制，最长 32 字符 SSID 达 256px，起点为负并在两侧被裁切。
- 建议修复：绘制前按 `display_ascii_width()` 计算并截断/省略到不超过屏宽。

### [x] F16 DeepSeek 页面数值与标签重叠/金额行可能超出屏宽
- 位置：`main/ui.c:428-437, 451-466`
- 问题：`draw_ds_row()` 右对齐 12px 数值未为左侧标签预留宽度，大数值会与标签重叠甚至负坐标；金额行只做一次 2→1 缩放回退，超长金额/币种仍可能超过 128px。
- 建议修复：按标签占用计算可用宽度，不足时降为 8px 或截断；金额行回退后仍超宽则继续缩/截断。

### [x] F17 `POST /save` 请求体超 2047 字节被静默截断
- 位置：`main/web.c:500-512`
- 问题：固定 `body[2048]` 超出部分被丢弃且不报错，6 账号长 Key/名称的有效 JSON 会解析失败并返回含糊的 `ok:false`；实际读取长度也未校验。
- 建议修复：读取前检查 `content_len`，超限返回 413（或改用受控的动态缓冲），并校验实收字节数与 `content_len` 一致。

### [x] F18 settings_set 失败时 provision 分区仍被擦除
- 位置：`main/provision.c:280-314`
- 问题：即使 `settings_set()` 失败（`ok = false`），函数最终仍无条件擦除 provision 分区，导致唯一的配置副本丢失。
- 建议修复：仅在成功导入或数据确定非法时擦除；NVS 保存失败时保留分区以便下次重试，并记录日志。

## 低严重度（Low）

### [x] F19 `/save` 未校验 JSON 根节点类型
- 位置：`main/web.c:537-710`
- 问题：`cJSON_Parse(body)` 未用 `cJSON_IsObject()` 校验，数组/标量等非对象 JSON 会返回 `ok:true` 并触发 `s_config_changed`。
- 建议修复：要求根为对象，否则返回 `ok:false`。

### [x] F20 配网保存的 esp_timer 泄漏且忽略创建失败
- 位置：`main/web.c:720-728`
- 问题：每次保存都创建新的 esp_timer 句柄且不释放、不检查创建/启动失败；失败时仍返回 `ok:true`，重复保存会叠加多个定时器。
- 建议修复：检查并传播创建/启动错误（失败返回 `ok:false`/500），复用并保留单一 timer 句柄。

### [x] F21 配网模式 `/status` 泄露账号与用量元数据
- 位置：`main/web.c:237-330`
- 问题：`portal_active` 为真时 `/status` 仍返回 accounts/key_hint/用量，而配网页只需要 `mode/ip/connected/ssid/has_pass`。
- 建议修复：配网模式下省略 accounts 数组或只返回配网页所需字段。

### [x] F22 同名 SSID 无法改为开放网络
- 位置：`main/web.c:524-531`
- 问题：`same_ssid` 分支在密码为空时保留旧密码，无法将已保存的加密网络改为开放网络，尽管配网页说明空密码表示开放网络。
- 建议修复：区分“空密码=开放网络”的显式表单提交（同 SSID 也接受空密码覆盖旧密码）。

### [x] F23 OLED 地址等数值字段在范围校验前就被截断转换
- 位置：`main/web.c:595-608`、`main/provision.c:169-177`
- 问题：OLED 地址先转 `uint8_t` 再校验，越界值绕回 256 后可能通过（如 `0x13C`）；provision 还把 double 直接转 int，非整数/超大值行为未定义。
- 建议修复：在转换前按原始数值校验范围并拒绝非整数/NaN/越界。

### [x] F24 配网页 SSID 手动输入框残留旧值导致提交错误 SSID
- 位置：`main/www/portal_zh.html:100-104, 144-145`、`main/www/portal_en.html:101-104, 145`
- 问题：回填的旧 SSID 若不在扫描列表中会一直占着手动输入框，用户在下拉里选新网络后提交仍提交旧 SSID；重新扫描也优先 `cur.ssid` 而非用户当前选择。
- 建议修复：仅当旧 SSID 不在扫描结果中才预填手动框；下拉选择变化时清空手动框（或让下拉优先）；重扫优先用户的选择。

### [x] F25 BOOT 短按与触摸同 tick 发生时触摸事件丢失
- 位置：`main/main.c:899-950`
- 问题：按键与触摸用 `if (btn == BTN_SHORT) ... else if (touch_pressed)` 串联，同一 10ms tick 内的触摸新按下事件被丢弃且不会再次触发。
- 建议修复：按键与触摸事件独立处理或保留未消费的触摸掩码，并明确同时发生时的优先级。

### [x] F26 触摸基线回落时阈值不重算
- 位置：`main/touch.c:74-84, 101-117`
- 问题：启动校准若手指按在焊盘上会得到偏高基线，松手后基线被立即下拉而 `threshold` 不更新，导致灵敏度下降甚至无法触发。
- 建议修复：基线发生实质变化时同步重算阈值，或对校准值做合理性校验/重校准。

### [x] F27 触摸充电测量可能被中断/抢占污染
- 位置：`main/touch.c:54-61`
- 问题：用 `esp_cpu_get_cycle_count()` 计时期间若不关中断，被 ISR/高优先级任务抢占会得到虚高读数造成误触发。
- 建议修复：在受超时约束的短临界区内完成测量（临时关中断）或改用不受 CPU 抢占影响的计数方式。

### [x] F28 LED 初始化失败路径泄漏 RMT 资源，且使用非标准空初始化
- 位置：`main/led.c:29-40`（`rmt_copy_encoder_config_t copy_cfg = {};` 也见第 33 行）
- 问题：`rmt_new_copy_encoder()` / `rmt_enable()` 失败时直接返回，未释放已创建的 encoder/channel 句柄；`= {}` 是 GNU 扩展而非标准 C 空初始化。
- 建议修复：失败路径按序调用 `rmt_del_encoder()` / `rmt_del_channel()` 并清空句柄；改用 `= {0}`。

### [x] F29 标题条账号名中的下划线/标点墨迹侵入第 7 行
- 位置：`main/ui.c:188-198`
- 问题：标题条约定只占墨迹行 0..6，但 `_`, `,`, `;` 等字符在 `font_ascii` 第 7 行有墨迹（如 `_` 为 0xFF），破坏与内容行之间的空白行。
- 建议修复：限制/替换标题条中会在第 7 行产生墨迹的字符，或将标题绘制裁剪到 y ≤ 6。

### [x] F30 英文预测行 `%.15s` 截断浪费 1 字符宽度
- 位置：`main/ui.c:642-643`
- 问题：`line[17]` 却用 `"%.15s"`，16 字符（如 `RESETS IN 30d23h`）恰好可显示 128px 却被截掉末字符。
- 建议修复：改为 `"%.16s"` 或按计算宽度排版。

### [x] F31 趋势缩放的 32 位算术与预测时长可能溢出
- 位置：`main/ui.c:528, 562, 596-608`
- 问题：`hi = vmax + pad`、`span = vmax - vmin` 在余额接近 `INT32_MAX` 分时会溢出；预测 `secs` 转为 32 位 `long` 可能变负并被格式化为 `0m0s`。
- 建议修复：用 `int64_t` 计算缩放边界与预测时长并做饱和/钳制。

### [x] F32 `draw_mixed_centered()` 对非法/截断 UTF-8 越界风险
- 位置：`main/ui.c:55-83`
- 问题：按首字节推进长度时未校验剩余字节数，畸形/截断 UTF-8 可能越过终止 NUL 读取。
- 建议修复：校验续字节并限制步长不超过剩余字符串长度（宽度计算与绘制两处）。

### [x] F33 ISO8601 解析未严格校验日期与时区偏移
- 位置：`main/usage.c:96-112`
- 问题：忽略时区后缀与小数秒，接受 2 月 31 日等非法日期，仅粗校验月/日范围；非 `Z` 偏移会算出错误的倒计时。
- 建议修复：解析并应用 `Z` / `±HH:MM` 偏移，校验各字段范围与闰年，非法输入返回 0。

### [x] F34 DeepSeek 不可用且缺少 `balance_infos` 被判为解析错误
- 位置：`main/usage.c:253-259`
- 问题：`is_available == false` 时仍强制要求 `balance_infos` 为数组，合法的“不可用”响应会被报成 `USAGE_ERR_PARSE`。
- 建议修复：`is_available == false` 且缺少/空数组时也视为合法，余额归零且 `ds_available = false`。

### [x] F35 设置页空输入被 `Number('')` 当成 0
- 位置：`main/www/index_zh.html:391-397`、`main/www/index_en.html:391-397`
- 问题：清空 OLED SDA/SCL 后 `Number('')` 得 0 并通过 `pinOk(0)`（同时受 F10 影响）；清空时区也静默变成 0。
- 建议修复：先校验去掉空白后的原始字符串非空且为整数，再转数值。

### [x] F36 英文设置页账号类型切换未同步更新名称占位符
- 位置：`main/www/index_en.html:340-342`（对照 `index_zh.html:339-342`）
- 问题：中文页切换账号类型时会同步更新名称 placeholder，英文页只更新 `type`，两页行为不一致。
- 建议修复：在 `index_en.html` 补上同逻辑，保持中英文页面成对同步。

### [x] F37 公开文档/注释与实现不一致
- 位置：`README.md:95,147,202`、`README_EN.md:106,168`、`sdkconfig.defaults:5`、`main/display.h:19`（及 AGENTS 相关表述）
- 问题：LED 模式写“四种”却列五种；SNTP 文档称 3 个服务器而实际只配置 2 个；表情文档称 6 种而实际 7 种（含 `FACE_RACING`）；`sdkconfig.defaults` 注释称 TLS 握手在主任务（实际在 fetch 任务）；`display.h` 注释引用不存在的 `display_alt_slide_in()`。
- 建议修复：同步更新注释与中英文文档使其与实现一致（不写本机路径/隐私信息）。

### [x] F38 烧录配置 payload 上限与分区/烧录端不一致
- 位置：`main/provision.c:25, 268`、`partitions.csv:8`
- 问题：分区 8KB，烧录端按 `manifest.provision_size` 允许到 8192，但固件 `PROV_MAX_PAYLOAD = 7000` 会直接丢弃 7001–8176 字节的合法 blob。
- 建议修复：按 `partition_size - PROV_HEADER_SIZE` 统一上限并留出明确安全余量，或让烧录端/清单同步暴露同一 7000 字节上限。

## 补充问题

### [x] F39 WiFi 首次连接只尝试一次且忽略返回值
- 位置：`main/main.c:166-210`
- 问题：`wifi_sta_connect()` 只调用一次 `esp_wifi_connect()` 后就静默轮询 15 秒，且 `esp_wifi_connect()` / `esp_wifi_set_config()` 返回值被忽略；首次关联失败（AP 未就绪、瞬时认证/DHCP 失败）后不会重试，直接进入配网。
- 建议修复：`wifi_apply_sta_config()` 返回是否成功并检查 `esp_wifi_connect()`；在连接等待期间若事件报告断开则每隔约 2 秒重试一次；主循环重连路径同样检查配置/连接返回值。

## 验证结果

- `idf.py build`：通过，无 error / warning（ESP-IDF v5.5.2，ESP32-C3 目标）。
- 内联 JS 语法：四份 `main/www/*.html` 的 `<script>` 与 `web-flasher/public/assets/{flasher,provision}.js` 均通过 `node --check`。
- 未验证项：未接开发板，未执行烧录与串口/硬件运行时验证（显示、触摸、LED、WiFi、配网流程需上板复测）。
- 发热专项修复（H01–H05、R01）后再次 `idf.py build`：通过，无 error / warning；仍未烧录，上板需重点确认触摸触发灵敏度、待机轮播计时与息屏唤醒。

## 功能改进

### [x] U06 显示翻转 180°
- 位置：`main/settings.*`、`main/display.*`、`main/main.c`、`main/web.c`、`main/provision.c`、`main/www/index_{zh,en}.html`、`web-flasher`、文档
- 实现：新增 `display_flip`（NVS `flip`，`screen.flip` JSON 字段，默认关闭）；`display_set_flip()` 通过 SSD1306 段重映射/COM 扫描方向命令 `0xA0/0xC0`（翻转）与 `0xA1/0xC8`（正常）实现整屏 180° 翻转；配置修改后立即生效并重绘，无需重启；网页设置页、烧录配置表单、`/status`、`/save`、备份导出/导入及文档同步。

### [x] U05 OTA 固件升级（仅稳定版通道）+ 网站正式/测试通道 + 屏幕天数提示
- 位置：`partitions.csv`、`main/ota.c/.h`、`main/main.c`、`main/web.c`、`main/ui.c`、`main/www/index_{zh,en}.html`、`web-flasher/scripts/sync-firmware.sh`、`flasher.js/site.js/build-pages.py`
- OTA：双 OTA 分区+otadata、启动回滚；每日检查 stable manifest，按三段版本号比较（稳定版同版本高于 `-test` 后缀），HTTPS 流式下载到备用分区并校验 size/SHA-256 后切换重启；主循环在 OTA 任务期间暂停 fetch 任务。网页「设备与备份」可手动检查/安装并显示进度；OLED 在可用页面轮换中加入 OTA 提示页，检测到更新时临时展示 4 秒，显示新版本与“已发布 N 天”。
- 网站：支持 stable/test 两个固件通道，OTA 只读取 stable；测试版可供网站/USB 手刷；版本号 1.6.0。

### [x] U04 配置网页 Tab 分区 + 温度曲线
- 位置：`main/www/index_{zh,en}.html`、`main/temp.c/.h`、`main/web.c`、`main/main.c`
- 实现：配置网页拆分为「状态 / 账号 / 屏幕与显示 / 设备与备份」四个 Tab，保存按钮固定在设置 Tab 底部；状态 Tab 增加芯片温度曲线（内联 SVG）。温度采样改为每 5 秒一次，保留最近 60 点环形历史，`/status` 返回 `temp_c` 与 `temp_history`。页面已做响应式布局：窄屏单列，≥760px 时加宽容器、设置项两列网格、账号卡片两列、温度曲线加高，移动端/窄屏保持紧凑。

### [x] U03 配置备份导入导出 + 芯片温度检测
- 位置：`main/web.c`、`main/www/index_{zh,en}.html`、`main/temp.c/.h`、`main/main.c`、`main/CMakeLists.txt`、文档
- 配置备份：`GET /backup` 导出安全配置 JSON（不含 WiFi 密码/API Key，仅账号 `has_key`）；`POST /restore` 校验 `format/version` 后复用 `apply_settings_json()` 导入，账号无 Key 时优先按同类型同名称、否则同下标同类型沿用旧 Key，未匹配则空 Key 占位；仅联网模式可用，配网 AP 返回 403；OLED 地址/引脚变化触发主循环自动重启。
- 温度检测：启用内置 TSENS（`esp_driver_tsens`，量程 -10..80°C），主循环与配网循环每 2s 更新缓存，`/status` 增加 `temp_c`（不可用时 null），设备网页状态栏显示芯片温度并对 ≥70°C 标注偏高。

### [x] U02 主屏纯时钟 / 纯表情模式
- 位置：`main/settings.*`、`main/main.c`、`main/web.c`、`main/provision.c`、`main/www/index_{zh,en}.html`、`web-flasher/`、文档
- 需求：主屏可设为用量页面（默认）/ 仅时钟 / 仅表情；选纯时钟或纯表情后始终显示该内容，不再用量页轮播；保留息屏超时、长按配网、后台抓取与 LED。
- 实现：新增 `screen_mode`（NVS `scr_mode`，`usage/clock/face`）；纯模式跳过待机与自动翻页，在 `DISP_PAGE` 按 1s 时钟 / 80ms 表情渲染，表情按 `rotate_sec` 在启用表情间轮换，无有效数据时初始 `FACE_IDLE`；`face_mask` 变更立即校正当前表情；短按 BOOT/触摸只唤醒或立即刷新不翻页；网页设置页与烧录配置表单/JSON 同步 `screen.mode`。

### [x] U01 OLED I2C 地址自动检测
- 位置：`main/display.c`、`main/main.c`、`main/www/index_{zh,en}.html`、文档
- 需求：用户购买的 SSD1306 OLED 模块可能不知道 I2C 地址（常见 0x3C/0x3D）。
- 实现：`display_init()` 先探测配置地址；无响应时以 10 ms 超时扫描 0x08–0x77 全部合法 7 位地址（优先 0x3C/0x3D），成功后通过 `display_i2c_addr()` 返回实际地址；`app_main()` 发现与配置不同时用 `settings_set()` 写回 NVS，网页与后续启动使用新地址。全总线无设备时仍失败并释放 I2C 资源。

## 发热专项修复（低风险高收益）

### [x] H01 WiFi 永久关闭省电（WIFI_PS_NONE）
- 位置：`main/main.c:148`
- 问题：`esp_wifi_set_ps(WIFI_PS_NONE)` 让射频永不进入 modem sleep，空闲时仍持续活跃接收，是最主要的持续耗电/发热来源。
- 修复：改为 `WIFI_PS_MIN_MODEM`，保留低延迟同时允许空闲休眠。

### [x] H02 断网重连固定 5 秒无退避
- 位置：`main/main.c:1026-1039`
- 问题：无 IP 时每 5 秒重复 `wifi_apply_sta_config() + esp_wifi_connect()`，持续触发扫描/关联峰值电流。
- 修复：重连间隔指数退避（5→10→20→40→60 秒封顶），获得 IP 或配置触发重置时恢复 5 秒。

### [x] H03 触摸与 LED 刷新频率偏高
- 位置：`main/main.c:948, 1154-1156`、`main/touch.c:45-69`、`main/touch.h`、`AGENTS.md`
- 问题：触摸每 10ms 扫描一次并短时把裸露焊盘拉低驱动；LED 呼吸灯 25Hz 持续 RMT 刷新；触摸测量前未释放上拉，与输出拉低存在小电流争用。
- 修复：触摸扫描降为约 20ms 一次，测量放电前后释放上拉（浮空）；LED 刷新降到约 10Hz（100ms），保持视觉效果基本不变。

### [x] H04 OLED 息屏未关闭电荷泵
- 位置：`main/display.c:103-130`
- 问题：`display_set_power(false)` 只发 `0xAE`，初始化开启的电荷泵（`0x8D,0x14`）一直工作。
- 修复：息屏时依次发 `0xAE`、`0x8D,0x10` 关闭电荷泵；唤醒时发 `0x8D,0x14`、`0xAF`；主循环每 tick 幂等调用 `display_set_power(want != DISP_OFF)`，失败时置 `s_power_unsynced` 并以 1 秒节流重试，配网循环同样幂等上电并只在屏幕实际点亮后绘制。

### [x] H05 OLED 初始化失败未释放 I2C 资源
- 位置：`main/display.c:48-95`
- 问题：add_device/probe/init 失败路径直接返回，已创建的 bus/device 与拉高的 I2C 引脚保持占用；重复调用时状态未清零。
- 修复：入口清零 `s_ready`，失败路径按序删除 device/bus 并清空句柄。

### [x] R01 轮播间隔设置失效/页面连续翻页
- 位置：`main/main.c:880-946, 1086-1120`
- 问题：用户反馈设置 15s 轮播后页面不停翻页；同时网页保存/唤醒回到 `DISP_PAGE` 时未重置 `last_rotate`/`last_standby_rotate`（前次评审遗漏项），且轮播间隔在判断处没有对异常值兜底，若 `rotate_sec` 为 0（或被意外破坏）会使条件恒真、每个循环都翻页并播放滑动动画。
- 修复：在运行判断处校验 `rotate_sec` 合法范围否则回退默认；`rotate_sec` 变更、网页保存唤醒/从待机或息屏返回、配置重置时同步重置 `last_rotate` 与 `last_standby_rotate`；并配合 H03 修复触摸测量电气时序，排除触摸误触发导致的高频翻页。

### [x] R02 触摸抓取期间误触发（测量被缓存未命中/抢占拉长）
- 位置：`main/touch.c:106-145`
- 现象：每轮数据刷新/TLS 抓取期间 pad 0 连续误报 `d=905..1680`（基线 347），触发连续翻页；无实际触摸。
- 原因：单次 RC 充电时间测量在 Flash 代码/驱动调用上计时，任务切换后 I-cache 未命中（以及抢占）只会拉长读数，被误判为触摸；第一个测量的 pad 最明显。
- 修复：每次扫描每个焊盘连续测量 3 次取最小值，滤除只增不减的缓存/抢占尖峰；保留诊断日志用于确认。
