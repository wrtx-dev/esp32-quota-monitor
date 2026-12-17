# ESP32-C3 在线烧录站（Cloudflare Worker）

Cloudflare Workers 项目：为固件仓库（ESP32-C3 Zero 用量监视器）提供浏览器在线烧录、固件下载、
接线图与 FAQ 页面，以及管理员后台（访客/烧录统计）。**真实域名、D1 ID 与生成页面不入库**，
克隆后按下方步骤填入你自己的配置即可本地运行与部署。

- **在线烧录 / 固件下载 / 接线图合并首页**：`/`（中文）与 `/en/`（英文）单页包含 `#flash` 在线烧录
  （Web Serial + 本地打包 esptool-js，Chrome / Edge / Firefox，SHA-256 校验、`0x0` 合并镜像、dio/80m/4MB）、
  `#download` 固件下载（合并镜像 + esptool / ESP-IDF 命令）、`#wiring` 接线图（按 Waveshare ESP32-C3-Zero
  真实引脚顺序重绘，只接 OLED；板载 WS2812/BOOT 无需接线）。旧 `/flash/`、`/download/`、`/wiring/` 301 到首页锚点。
- **烧录时写入配置（可选）**：WiFi、账号 API Key、语言、时区、LED / 屏幕 / 显示内容 / 刷新间隔等，
  在浏览器本地打包为 `provision` 分区 blob 随固件写入设备（不经过服务器），固件首启导入 NVS 后擦除该分区。
- **独立 FAQ 页**：`/faq/` 与 `/en/faq/`。
- **管理员后台**：`/admin/` 与 `/en/admin/`（noindex，不加入 sitemap）：访客与烧录统计、最近烧录/访问记录。
  密码以 PBKDF2-SHA256 哈希保存在 D1；**全新数据库首次访问后台时在页面里初始化管理员密码**；
  已有初始密码的库首次登录强制改密；会话为 HttpOnly HMAC Cookie（8 小时，改密/退出后旧会话立即失效）。
- **明暗主题**：跟随系统 / 浅色 / 深色，首帧前应用无闪烁。
- **访客与烧录记录**：D1 记录页面访问、下载、点击烧录与烧录结果（不保存原始 IP，仅加盐哈希）。
- **SEO**：canonical / hreflang / Open Graph / Twitter Card / JSON-LD（WebSite、WebApplication、HowTo、
  BreadcrumbList、FAQPage）、`robots.txt`、`sitemap.xml`（首页与 FAQ 共 4 条）。

## 首次配置（克隆后）

```bash
cd web-flasher
npm install

# 1) 真实配置（已 git-ignore，不会入库）
cp wrangler.toml.example wrangler.toml              # 填自定义域名 route 与 D1 database_id
cp site.config.example.json site.config.json        # 填 origin（站点地址）与 repo_url（固件仓库）

# 2) 登录 Cloudflare 并创建 D1（把输出的 database_id 填进 wrangler.toml）
npx wrangler login
npx wrangler d1 create c3-flasher

# 3) 初始化表结构（本地 / 线上）
npx wrangler d1 migrations apply DB --local
npx wrangler d1 migrations apply DB --remote

# 4) 生成页面与固件（两者均不入库）
./scripts/sync-firmware.sh      # 从 ../build/merged-binary.bin 复制固件并生成 public/firmware/manifest.json
npm run pages                   # 生成 6 个 HTML 页面 + sitemap.xml + robots.txt，并给 CSS/JS 加 ?v= 哈希

# 5) 可选但推荐：设置 IP 哈希盐
npx wrangler secret put IP_SALT

# 6) 本地预览 / 部署
npm run dev                     # http://localhost:8787
npm run deploy                  # 部署到 wrangler.toml 中配置的自定义域名
```

部署后打开 `/admin/`，首次访问会要求**初始化管理员密码**（至少 8 位），之后用它登录后台查看统计。

## 更新固件

```bash
# 在固件仓库根目录
source <ESP-IDF 目录>/export.sh
idf.py build && idf.py merge-bin

# 回到本目录
./scripts/sync-firmware.sh      # 复制 merged-binary.bin 并生成 manifest.json
npm run deploy
```

## 仓库中哪些内容不入库

`web-flasher/.gitignore` 已排除：

- `wrangler.toml`、`site.config.json`（真实域名 / D1 ID / 仓库地址；仓库只保留 `.example` 模板）
- 生成页面：`public/index.html`、`public/faq/`、`public/en/`、`public/admin/`、`public/sitemap.xml`、`public/robots.txt`
- 生成固件：`public/firmware/*.bin`、`public/firmware/manifest.json`
- `node_modules/`、`.wrangler/`、`.dev.vars`、`.env*`

更多约定见 [AGENTS.md](AGENTS.md)。
