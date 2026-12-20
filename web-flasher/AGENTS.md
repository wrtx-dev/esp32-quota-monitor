# AGENTS.md — ESP32-C3 在线烧录站（Cloudflare Worker）

面向在本目录（`web-flasher/`，被固件主仓库的 `.gitignore` 忽略）中工作的编码代理的项目约定与操作指引。

## 项目概览

- 目的：为 [esp32-quota-monitor](https://github.com/wrtx-dev/esp32-quota-monitor)（ESP32-C3 Zero 用量监视器固件）
  提供浏览器在线烧录、固件下载、访客与烧录统计站点。
- 站点地址 / 域名：由本地未跟踪的 `site.config.json`（`origin`、`repo_url`）与 `wrangler.toml`（route）决定；仓库中只保留 `*.example` 模板，**不得**把真实域名、D1 ID 写入任何被跟踪文件。
- 技术栈：Cloudflare Workers（ES Module Worker，`src/index.js`）+ Workers Static Assets（`public/`）
  + Cloudflare D1（访客/烧录记录）；无前端框架、无构建步骤，浏览器端烧录使用本地 vendor 的 `esptool-js` 0.7.1。
- 语言：站点中英文双语（`public/index.html` 与 `public/en/index.html`），文档/注释中文优先。

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `src/index.js` | Worker：`/api/*` 接口（日志/烧录记录/管理员认证与数据）、旧页面 301 重定向、公开页面访问日志 + HTML `Cache-Control: no-cache`、其余请求转交 `env.ASSETS.fetch` |
| `wrangler.toml.example` | 跟踪的配置模板（占位域名 / `REPLACE_WITH_D1_DATABASE_ID`）；`wrangler.toml` 为本地文件（git-ignored），含真实域名 route 与 D1 ID |
| `site.config.example.json` | 跟踪的站点配置模板（`origin` / `repo_url`）；`site.config.json` 为本地文件（git-ignored） |
| `.gitignore` | 排除真实配置（`wrangler.toml`、`site.config.json`）、生成页面（`public/index.html`、`public/faq/`、`public/en/`、`public/admin/`、`sitemap.xml`、`robots.txt`）与生成固件（`public/firmware/*.bin`、`manifest.json`、`public/firmware/test/`）、`node_modules/`、`.wrangler/`、`.env*` |
| `migrations/0001_init.sql` | D1 表结构：`visits`、`flashes`（新增字段需追加新的 migration 文件，不改旧迁移） |
| `migrations/0002_admin.sql` | D1 表 `admin_settings`（仅建表，**不预置任何密码哈希**；全新库由管理员后台首次访问时初始化密码） |
| `public/index.html`、`public/en/index.html` | 首页（合并页）：在线烧录（`#flash`）+ 固件下载（`#download`）+ 接线图（`#wiring`）+ 固件介绍 |
| `public/faq/index.html`、`public/en/faq/index.html` | 常见问题页（可见 FAQ 与 FAQPage JSON-LD 一一对应） |
| `public/admin/index.html`、`public/en/admin/index.html` | 管理员后台（`noindex`，不加入 sitemap）：登录 / 首次登录强制改密 / 数据概览 / 最近烧录与访问记录 |
| `public/assets/style.css` | 全站样式与主题变量（明/暗两套，外链；CSP 禁止内联样式/脚本） |
| `public/assets/theme.js` | 主题脚本（`<head>` 中同步加载）：首帧前应用 `localStorage.c3-theme`，提供 `auto/light/dark` 切换按钮逻辑 |
| `public/assets/site.js` | 公开页公共脚本（`defer`）：填充 `[data-fw]` 固件信息与 `a[data-download]` 链接、上报下载事件 |
| `public/assets/flasher.js` | 仅首页加载的 ES module：Web Serial + esptool-js、SHA-256 校验、烧录时配置表单收集、进度/日志、上报 start/finish |
| `public/assets/provision.js` | 本地生成 `provision` 分区 blob（`OCPV` 头 + JSON + CRC-32），与固件 `main/provision.c` 格式一致 |
| `public/assets/admin.js` | 仅管理员后台加载：登录、首次登录改密、加载并渲染统计与记录表格、退出登录 |
| `public/assets/og-image*.png` | 社交分享图（1200×630，中英文各一份） |
| `public/vendor/esptool-js.js` | 本地 vendor 的 esptool-js 0.7.1 bundle（ES Module）+ Apache-2.0 LICENSE |
| `public/firmware/esp32-quota-monitor.bin` | 正式版从 `0x0` 起始的合并固件（`sync-firmware.sh stable`） |
| `public/firmware/test/esp32-quota-monitor.bin` | 测试版合并固件与 `manifest.json`（`sync-firmware.sh test`，仅网站/USB 手动刷写，OTA 不读取） |
| `public/firmware/manifest.json` | 正式版固件元数据：channel(稳定)/version/file+s size+sha256（合并镜像，网站烧录用）/ota_file+ota_size+ota_sha256（app 镜像，设备 OTA 用）/built_at/chip/flash_address(0)/flash_mode(dio)/flash_freq(80m)/flash_size(4MB)/provision_offset/provision_size |
| `public/_headers` | 响应头（CSP、Permissions-Policy `serial=(self)`、HSTS、静态资源缓存；HTML 缓存由 Worker 设置） |
| `public/robots.txt` / `public/sitemap.xml` | SEO：允许抓取、禁止 `/api/`；sitemap 覆盖全部 10 个页面并带 hreflang 互链 |
| `public/favicon.svg` | 站点图标 |
| `scripts/sync-firmware.sh` | 用法 `./scripts/sync-firmware.sh [stable|test] [version]`：stable 写 `public/firmware/manifest.json`，test 写 `public/firmware/test/manifest.json`；读取 `APP_VERSION`/git 提交/分区表 provision 偏移，manifest 带 `channel` |
| `scripts/build-pages.py` | 生成全部 10 个 HTML 页面与 `sitemap.xml`；自动给 CSS/JS 引用追加 `?v=<内容哈希>` 做缓存失效（`npm run pages`） |

## 常用命令（含需要用户手动登录的步骤）

```bash
npm install

# ---- 以下需要 Cloudflare 账号，登录/创建由用户亲自执行 ----
npx wrangler login                                # 浏览器授权登录
cp wrangler.toml.example wrangler.toml           # 再填自己的 route 与 database_id
cp site.config.example.json site.config.json     # 再填自己的 origin 与 repo_url
npx wrangler d1 create c3-flasher                 # 输出 database_id 填进 wrangler.toml
npx wrangler d1 migrations apply DB --remote
npx wrangler secret put IP_SALT                   # 可选：IP 哈希盐（未设置时有默认盐）
# -----------------------------------------------------

npx wrangler d1 migrations apply DB --local       # 本地 D1
npm run pages                                     # 重新生成 HTML 页面 + sitemap（改页面/资源后必须执行）
npm run dev                                       # 本地预览（wrangler dev）
npm run deploy                                    # 部署到 wrangler.toml 配置的自定义域名
npx wrangler tail                                 # 线上日志
npm run fw:sync                                   # 同步固件 + manifest
```

**重要**：凡涉及 Cloudflare 账号的交互式操作（`wrangler login`、`wrangler d1 create`、首次部署确认等），
代理应停下来把命令交给用户执行，不要尝试伪造凭据或绕过登录。`wrangler.toml` / `site.config.json`
为本地未跟踪文件；仓库内只有 `.example` 模板，占位符分别为 `REPLACE_WITH_D1_DATABASE_ID` 与 `https://example.com`。

## 固件同步流程

1. 在固件仓库根目录构建并生成合并镜像：`idf.py build && idf.py merge-bin`（输出 `build/merged-binary.bin`）。
2. 在本目录运行 `./scripts/sync-firmware.sh [stable|test] [version]`（测试版可用 `npm run fw:sync:test -- 1.6.0-test`，构建时用 `idf.py -DFW_VERSION=1.6.0-test build` 覆盖版本）：复制到 `public/firmware/`（测试版为 `public/firmware/test/`），
   并重写对应 `manifest.json`（版本默认取自 `main/config.h` 的 `APP_VERSION`，可用第二参数覆盖测试版版本，含 channel/size/sha256/commit/provision 偏移）。
3. 部署。页面上的版本、大小、SHA-256 与下载链接由 `flasher.js` 读取 `manifest.json` 动态填充。

烧录参数必须与固件构建一致：写入地址 `0x0`，`flash_mode = dio`、`flash_freq = 80m`、`flash_size = 4MB`
（对应 ESP32-C3 Zero，4MB Flash）。不要改成仅应用镜像（必须是从 `0x0` 开始的合并镜像，含 bootloader + 分区表 + 应用）。

## Worker API 约定

- `GET /api/health` → `{ok:true, service, time}`。
- `POST /api/event`：JSON `{event: "download"|"flash_click", path?}` → 写入 `visits` 表（204）。
- `POST /api/flash/start`：JSON `{firmware?, chip?}` → 在 `flashes` 插入 `status='started'` 行，返回 `{ok, id}`。
- `POST /api/flash/finish`：JSON `{id, status: "success"|"failed"|"cancelled", firmware?, chip?, duration_ms?, error?}`
  → 按 `id` 更新该行；若找不到则整行插入（保证不丢记录）。
- 管理员接口（Cookie 会话 `c3_admin`）：
  - `POST /api/admin/setup`：仅当 `admin_settings.admin_pw` 不存在时可用（全新库首次初始化）；JSON `{new_password}`（8–128 位）→ 写入哈希、置 `admin_initial='0'`、轮换 `admin_epoch` 并下发 Cookie；已初始化则 403。
  - `POST /api/admin/login`：JSON `{password}` → 校验 PBKDF2 哈希；成功返回 `{ok:true, must_reset}` 并设置 HttpOnly Cookie（`SameSite=Strict`、HTTPS 下带 `Secure`、有效期 8 小时）；失败 401。
  - `POST /api/admin/password`：需已登录；JSON `{new_password}`（8–128 位）→ 更新 `admin_pw` 哈希、置 `admin_initial='0'`、轮换 `admin_epoch`（旧 Cookie 全部失效）并下发新 Cookie。
  - `GET /api/admin/data`：若数据库尚无管理员密码返回 `{ok:true, needs_setup:true}`（后台页面显示初始化表单）；需已登录；若 `admin_initial='1'` 返回 `{ok:true, must_reset:true}`（强制先改密）；否则返回
    `{ok:true, stats:{views, visitors, downloads, flash_clicks, flashes:{total,success,failed,cancelled,started}}, flashes:[最近 25 条], visits:[最近 40 条]}`。
  - `POST /api/admin/logout`：轮换 `admin_epoch` 并清除 Cookie（204）。
- **不提供公开统计接口**（原 `/api/stats` 已移除，未知 `/api/*` 返回 404）。统计只在管理员后台展示。
- 请求体上限 2048 字节；所有字段截断后入库；写入 D1 失败不能影响响应（日志类失败静默）。
- 页面访问日志：仅对 `GET/HEAD` 且路径在 `PAGE_PATHS`（`/`、`/en/`、`/faq/`、`/en/faq/` 及其 `index.html`）时记录 `event='pageview'`；这些页面响应由 Worker 补上 `Cache-Control: public, max-age=0, must-revalidate`；其余静态资源请求直接交给 `env.ASSETS`，不落库。admin 页不记录 pageview。

## 隐私与安全规则

- **绝不保存原始 IP**：`ip_hash` 为 `SHA-256((env.IP_SALT || 默认盐) + "|" + ip)` 前 8 字节（16 hex）；
  只存 `country/city/colo`（来自 `request.cf`）、UA、referer、路径、时间、事件/状态。
- 不收集任何 API Key、WiFi 信息或串口数据；烧录全程在浏览器本地完成，固件由本站静态资源提供。
- 所有 SQL 使用 D1 参数绑定，禁止拼接字符串；对输入做白名单（`event`、`status`）与长度截断。
- CSP 禁止内联脚本/样式与外部资源（`default-src 'self'; script-src 'self'; style-src 'self'`）：
  页面 JS 只能放在 `public/assets/*.js`（ES module），样式只能外链 `style.css`，**不要加内联 `<script>`/`style=""`/外部 CDN**。
- `Permissions-Policy` 需保留 `serial=(self)`，否则 Web Serial 会被禁用；`_headers` 中对 `/firmware/*`、
  `/assets/*`、`/vendor/*` 分别设置了缓存时间，修改后记得核对。
- 不要提交任何 token/密钥/账号信息；`IP_SALT` 用 `wrangler secret put` 配置。
- **管理员密码**：D1 `admin_settings` 只保存 PBKDF2-SHA256（100000 次迭代，Cloudflare Workers WebCrypto 上限；随机盐）哈希。仓库内的迁移**不预置**任何密码哈希：全新库首次打开 `/admin/` 时由 `POST /api/admin/setup` 初始化管理员密码（之后该接口返回 403）。如果数据库由旧版本初始化过（带 `admin_initial='1'` 的初始密码），首次登录仍会被强制改密。任何明文/真实哈希都不得写入仓库或文档。
- 会话 Cookie `c3_admin` 为 `exp.hmac`，HMAC 密钥 = `admin_pw 哈希 | admin_epoch`；改密或退出登录都会轮换 `admin_epoch`，使旧 Cookie 立即失效。Cookie 属性：`HttpOnly; SameSite=Strict; Path=/; Max-Age=28800`（HTTPS 时加 `Secure`）。后台接口全部返回 `Cache-Control: no-store`。
- 忘记管理员密码时：删除密码行让后台重新进入首次初始化，并轮换 `admin_epoch` 使旧会话失效：
  `wrangler d1 execute DB --remote --command "DELETE FROM admin_settings WHERE key='admin_pw'; UPDATE admin_settings SET value='0' WHERE key='admin_epoch';"`，随后打开 `/admin/` 重新设置密码。

## 页面结构

| 页面 | 中文 | English | 说明 |
| --- | --- | --- | --- |
| 首页（烧录 + 下载 + 接线图） | `/` | `/en/` | 单页合并：`#flash` 在线烧录、`#download` 固件下载、`#wiring` 接线图与固件介绍 |
| 常见问题 | `/faq/` | `/en/faq/` | 独立 FAQ 页（可见问答与 FAQPage JSON-LD 对应） |
| 管理员后台 | `/admin/` | `/en/admin/` | `noindex, nofollow`；不加入 sitemap、公开导航不链接 |

- **所有公开功能集中在首页**：在线烧录、下载固件、接线图三个功能合并放在首页（约 `#flash` / `#download` / `#wiring` 锚点），不再有独立的 `/flash/`、`/download/`、`/wiring/` 页面。
- **旧地址 301 重定向**（`src/index.js` 的 `OLD_REDIRECTS`）：`/flash/`→`/#flash`、`/download/`→`/#download`、`/wiring/`→`/#wiring`（英文为 `/en/#...`），含无斜杠与 `index.html` 变体。
- **页面由 `scripts/build-pages.py` 生成**（不要手改 `public/**/index.html`）：执行 `npm run pages` 生成 6 个 HTML 与 `sitemap.xml`；改完 CSS/JS 后同样必须重新运行，以更新资源 `?v=` 哈希。
- **SEO**：首页与 FAQ 页有 canonical / hreflang（zh↔en）/ OG / Twitter / JSON-LD（首页 WebSite+WebApplication+HowTo，FAQ 页 FAQPage+Breadcrumb）；sitemap 只含首页与 FAQ 共 4 个 URL；`robots.txt` 禁止 `/api/`、`/admin/`、`/en/admin/`；admin 页有 `meta robots noindex,nofollow` 且 `_headers` 附加 `X-Robots-Tag: noindex, nofollow`。
- 每页都有完整头部导航（首页 / 在线烧录 / 下载固件 / 接线图 / 常见问题 / 语言切换 / 主题切换 / GitHub）与面包屑（子页面）；admin 页头部只保留首页、语言、主题切换。

## 明暗主题（跟随系统 / 浅色 / 深色）

- `public/assets/theme.js` 在 `<head>` 中**同步**加载，首帧前根据 `localStorage['c3-theme']`（`auto` / `light` / `dark`，默认 `auto`）设置 `document.documentElement[data-theme]`，避免闪烁；DOMContentLoaded 后绑定 `[data-theme-toggle]` 按钮并更新按钮文字（`data-label-auto/light/dark`）。
- CSS 变量定义在 `style.css`：`:root` 为浅色；深色同时写在 `[data-theme="dark"]` 与 `@media (prefers-color-scheme: dark) { :root:not([data-theme="light"]) { ... } }` 两处。**新增/修改颜色变量必须同步这三处**，页面样式只用变量，不写死颜色（接线图导线颜色可用固定语义色 `--w-vcc/--w-gnd/...`）。
- 主题切换顺序：自动 → 浅色 → 深色 → 自动；`auto` 时移除 `data-theme` 并设置 `color-scheme: light dark`，由系统 `prefers-color-scheme` 决定。
- 页面中禁止内联 `style=""` 与内联 `<script>`（`application/ld+json` 数据块除外），以保证 CSP 生效。

## 接线图页（`public/wiring/` 与 `public/en/wiring/`）

- 接线示意图为**内联 SVG**（同一份标记复制到中英文页），样式类定义在 `style.css` 的 `.wiring-svg` 下（`.board/.module/.title/.sub/.pin/.wire/.w-*`），随明暗主题自动换色；导线固定语义色：VCC 红、GND 灰、SDA 蓝、SCL 琥珀、DIN 绿、BOOT 紫。
- **按 Waveshare ESP32-C3-Zero 真实引脚顺序绘制**（参考官方文档 <https://docs.waveshare.com/ESP32-C3-Zero> 的 Pinout）：焊盘 1–18 从 USB-C 一端起逆时针编号——左列自上而下 1..9 = 5V、GND、3V3、GPIO0、GPIO1、GPIO2、GPIO3、GPIO4、GPIO5；右列自上而下 18..10 = GPIO21、GPIO20、GPIO19、GPIO18、GPIO10、GPIO9、GPIO8、GPIO7、GPIO6。板上另有 BOOT（GPIO9）、RESET、板载 WS2812（GPIO10）、2.4G 陶瓷天线；GPIO12–GPIO17 未引出（内置 4MB Flash）。
- **只画 OLED 外部接线**：板载 WS2812（GPIO10）与板载 BOOT 按键（GPIO9）无需接线，图中以「板载资源 · 无需接线」信息面板说明，不画外接 LED/按键模块；引脚对照表只列 OLED 四根线。
- 默认接法必须与固件默认值一致：**OLED SSD1306 128×64：焊盘 3（3V3）→VCC、焊盘 2（GND）→GND、焊盘 8（GPIO4）→SDA、焊盘 9（GPIO5）→SCL，默认 I2C 地址 0x3C**。该板没有固定硬件 I2C 引脚，固件默认用 GPIO4/5 作 I2C（不要被官方引脚图里 GPIO8/9 的软件 I2C 示例误导）。
- **OLED 地址 0x3C 与 SDA/SCL 引脚可配置**（不可配置 VCC/GND）：在烧录配置「OLED 屏幕」或设备网页「屏幕」区设置（地址 0x08–0x77，引脚 GPIO2–8 / GPIO20–21（保留 GPIO0/1 触摸、GPIO9 BOOT、GPIO10 LED），SDA≠SCL）；接线页需说明默认接法与自定义改接规则（改接对应 GPIO 焊盘、地址与模块一致、改后设备自动重启、留空用默认值）。
- 接线内容（首页 `#wiring` 区域）包含：示意图（焊盘编号 + 彩色高亮用到的引脚 + 板载资源面板）+ 图例、引脚对照表（焊盘编号与 `.swatch` 色块，标注可配置项）、接线步骤、注意事项（OLED 仅 3.3V、I2C 线 ≤20cm、先断电再接、排针需自行焊接）、**自定义 OLED 引脚/地址说明块**、官方文档链接。改固件管脚、默认值或换板型时必须同步修改 SVG、说明文字、引脚对照表、步骤、FAQ 与本文件（中英文）。

## 烧录时写入配置（provision 分区）

- 首页烧录卡片提供 `#fwChannel` 固件通道选择（stable 正式版 / test 测试版）；`site.js` 与 `flasher.js` 按通道读取对应 manifest、固件、下载链接与元数据；测试版未发布时禁用下载/刷写并提示。
- 首页烧录卡片内 `details.cfg-details` 表单（WiFi、账号 API Key（OpenCode/DeepSeek，最多 6 个）、**OLED 屏幕（`#cfgOledAddr` I2C 地址、`#cfgOledSda`、`#cfgOledScl`，留空用默认 0x3C/GPIO4/GPIO5，VCC/GND 不配置；`#cfgFlip` 显示翻转 180°）**、语言、时区、刷新/轮换间隔、LED 模式与亮度、主屏显示（`#cfgScreenMode`：用量页面/仅时钟/仅表情）、待机显示、对比度、待机/息屏时间、**显示内容复选（`#cfgDispOverview/Trend/Rolling/Weekly/Monthly/Dsb`）**、**待机表情复选（`#cfgFaceHappy/Idle/Worried/Stressed/Dizzy/Sleepy/Racing`，默认全选，至少保留一种；`racing` 既是独立可轮播表情，也是开心情绪中的彩蛋；固件待机时按 开心→飙车→好奇→担心→紧张→晕头转向→睡着 顺序轮换已启用表情）**），全部可选、留空表示使用设备默认值。账号行由 `flasher.js` 动态增删（`#cfgAccList` / `#cfgAddAcc`）。显示内容六项默认全选：全选时不写入 `display`（沿用固件默认）；取消任意项时写入完整 `display{overview,trend,rolling,weekly,monthly,ds_breakdown}`；三个 OpenCode 窗口全不选时阻止烧录并提示（`flasher.js` 在请求串口前完成校验）。
- `provision.js` 的 `buildProvisionBlob(obj)` 输出与固件 `main/provision.c` 完全一致的二进制布局：`0..3 "OCPV"`、`4 version=1`、`5..7 保留`、`8..11 payload 长度 u32 LE`、`12..15 JSON 的 CRC-32（zlib/ISO-HDLC，小端）`、`16.. UTF-8 JSON`。JSON 结构同设备 LAN 页 `POST /save`：`wifi{ssid,pass}`、`oled{addr,sda,scl}`（地址 0x08–0x77，引脚 GPIO2–8 / GPIO20–21（保留 GPIO0/1/9/10），SDA≠SCL，`flasher.js` 在选串口前校验并报错）、`face{idle,happy,worried,stressed,dizzy,sleepy,racing}`（与设备网页 `face` 结构一致；仅任一未勾选时才写入 `face`，六种情绪全不选时阻止烧录）、`lang`、`refresh`、`rotate`、`led{mode,brightness}`、`screen{contrast,flip,mode,clock,standby,off,tz}`、`display{...}`、`accounts[{type,name,key}]`（空 key 忽略）。
- 烧录流程：拉取合并固件并校验 SHA-256 → 收集表单生成 blob（大小 ≤ `manifest.provision_size`）→ **把 blob 合并进单份镜像**（不足部分用 `0xFF` 扩展到 `provision_offset + blob.length`，再写入 blob）→ 以单个文件写入 `0x0`（避免多段 `fileArray` 的兼容性问题）→ 成功后清空密码/Key 输入框。`manifest.json` 的 `provision_offset` / `provision_size` 由 `scripts/sync-firmware.sh` 从固件仓库 `partitions.csv` 自动解析。
- **安全规则**：配置只在浏览器本地打包并直接写入 USB 设备，**绝不上传服务器、不写入 D1、不发送到 `/api/*`**（仅上报烧录成功/失败状态）；不得把密码/Key 写入 localStorage 或日志；烧录成功后清空敏感输入；修改格式时必须与固件 `main/provision.c` 同步并更新版本号/文档。

## 浏览器烧录逻辑（`public/assets/flasher.js`，仅烧录页/首页加载）

- Web Serial 支持：最新版桌面 **Chrome、Edge、Firefox**（Firefox 已支持 Web Serial）；Safari 不支持。
  用 `'serial' in navigator` 检测，不按 UA 判断；不支持时显示 `#serialNotice` 提示并保留本地下载。
- 流程：点击按钮 → `navigator.serial.requestPort()`（必须在用户手势内最先调用）→ `POST /api/flash/start`
  → `fetch` 固件并校验 SHA-256（对比 `manifest.json`）→ `new Transport(port, true)` + `new ESPLoader({transport, baudrate: 921600, terminal})`
  → `await loader.main()` → `loader.writeFlash({fileArray:[{data, address: manifest.flash_address ?? 0}], flashMode, flashFreq, flashSize, eraseAll:false, compress:true, reportProgress})`
  → 复位：采用官方 esp-web-tools 的时序 `transport.setRTS(true)` → 延时 150ms → `loader.after('hard_reset')`（其内部释放 RTS；单独调用 `after('hard_reset')` 只释放 RTS 不拉高，ESP32-C3 原生 USB-Serial/JTAG 不会重启）→ 延时 250ms 后在 `finally` 中 `transport.disconnect()` 并 `POST /api/flash/finish`。
- 取消（未选择端口 / 用户取消）记为 `cancelled`，异常记为 `failed` 并带 240 字以内 `error`。
- 文案双语：`flasher.js` 根据 `<html lang>` 选择 `zh`/`en` 字典；新增提示词必须两种语言同时加。
- 下载链接（`#downloadLink`、`#downloadLinkBottom`）点击时用 `sendBeacon` 上报 `download` 事件。
- 统计卡片（`#statFlashes/#statDownloads/#statViews/#statVisitors`）从 `/api/stats` 填充，失败时保留 `—`。

## SEO 规则

- 站点 origin 由本地 `site.config.json` 的 `origin` 决定（`scripts/build-pages.py` 读取后替换模板里的占位域名）：canonical、hreflang（`zh-CN` → `/`，`en` → `/en/`，`x-default` → `/`）、`og:url`、`og:image`、`sitemap.xml`、`robots.txt` 必须一致；生成页面不入库；新增页面同步更新 `sitemap.xml` 与两页导航。
- 中英文页面必须成对修改：`<title>`、`meta description`、`keywords`、OG/Twitter 文案、JSON-LD（WebSite /
  WebApplication / FAQPage）以及可见 FAQ 内容要保持一致（FAQ 结构化数据必须与页面可见问答对应）。
- 页面结构保持语义化：单一 `<h1>`，`h2` 分节，`main/header/footer/nav`，链接有可读文本，图片有 alt（如有）。
- 避免会阻塞索引的做法：不要给 HTML 设长缓存（`_headers` 中 HTML 为 `max-age=0, must-revalidate`），
  不要求 JS 才能看到正文内容（正文与 FAQ 为静态 HTML）。
- 更新固件版本号时同步 `JSON-LD` 的 `softwareVersion`（可选，由 manifest 版本决定，手动保持一致）。

## 修改后验证清单

1. `node --check` 检查 `theme.js`/`site.js`，`node --input-type=module --check < public/assets/flasher.js` 检查模块语法。
2. `npm run pages` 后再校验：6 个 HTML 的 JSON-LD 可被 `JSON.parse`；页面无内联 `<script>`（除 `ld+json`）、无 `style=""`、无 `on*=` 属性；`style.css`/`theme.js`/`site.js`/`flasher.js`/`admin.js` 引用均带 `?v=` 哈希；admin 页含 `noindex` 且不加载 `flasher.js`/`site.js`。`provision.js` 用 `node --input-type=module --check` 检查，CRC32 需通过标准向量 `crc32("123456789") == 0xcbf43926`，生成的 blob 需能与固件 `provision.c` 的宿主单测互通。
3. 本地 `npx wrangler d1 migrations apply DB --local` + `npm run dev`，用 curl 验证：
   6 个页面（`/`、`/faq/`、`/admin/`、`/en/`、`/en/faq/`、`/en/admin/`）200；旧地址 `/flash/`、`/download/`、`/wiring/`（及 `/en/...`）301 跳到首页对应锚点；`/api/stats` 已移除返回 404；`/api/health`、`POST /api/event`、`POST /api/flash/start` + `/finish`、`/sitemap.xml`（4 条）、`/robots.txt`（含 Disallow `/admin/`）、未知路径 404、HTML 响应头 `Cache-Control: public, max-age=0, must-revalidate`。
   管理员流程：初始密码登录返回 `must_reset:true` → `/api/admin/data` 同样要求改密 → 弱密码 400 → 设置新密码成功 → 可读取统计 → 旧密码登录 401 → 新密码登录 `must_reset:false` → 退出后旧 Cookie 请求 `/api/admin/data` 返回 401。
4. 用 headless 浏览器（Puppeteer 或手工）验证：明暗主题按钮按 自动→浅色→深色 循环并写入 `localStorage['c3-theme']`；
   `auto` 下模拟 `prefers-color-scheme: light/dark` 时背景色分别切换；无 CSP/控制台错误；
   首页 `[data-fw]` 信息被 manifest 填充、`a[data-download]` 链接带版本文件名；`/admin/` 登录后仪表盘与两张记录表正常渲染。
5. 改页面时检查桌面/移动视口与接线图 SVG（文字不压线、LED/模块不与文字重叠）。
6. 改固件同步逻辑后重新运行 `./scripts/sync-firmware.sh` 并核对 `manifest.json` 的 size/sha256/version。
6b. **提交前脱敏检查**：`git status` 中不得出现 `wrangler.toml`、`site.config.json`、生成的 HTML / sitemap / robots、`public/firmware/*.bin` / `manifest.json`；`git grep` 检查被跟踪文件不含真实域名、真实 `database_id`、账号 ID、明文/真实密码哈希（仅 `.example` 占位符）。在临时目录按 README「首次配置」用 `.example` 模板 + 假值走一遍 `npm run pages` 与 `wrangler dev --local`，确认全新库首次访问 `/admin/` 出现初始化密码表单、设置后可查看统计。
7. 文档（本文件与 `README.md`）同步更新；不写入任何账号/密钥/个人隐私信息。

## 禁止事项

- 不要在 `public/` 下引入内联脚本/内联样式/外部 CDN 资源（CSP 会拦截，也影响离线可用性）。
- 不要存储原始 IP、完整 UA 之外的个人信息；不要记录任何用户凭据或固件配置。
- 不要把 Cloudflare API Token、账号 ID、D1 database_id 之外的凭据写进仓库；`database_id` 需由用户创建 D1 后填入。
- 不要在未获用户确认时执行任何会触发 Cloudflare 登录/账号变更的交互命令。
- 不要改动 `../` 固件仓库（本目录已被其 `.gitignore` 忽略）。
