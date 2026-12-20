#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Generates the static HTML pages into public/.

Site-specific values (origin, repository URL) come from site.config.json
(git-ignored, copy site.config.example.json) so the published repository does
not contain the real domain.

Pages (zh / en):
  /            home  (online flash + firmware download + wiring guide on one page)
  /faq/        FAQ
  /admin/      admin backend (noindex): visitor + flash statistics

Every generated page gets:
  * canonical + hreflang + Open Graph / Twitter + JSON-LD metadata
  * cache-busted asset URLs (/assets/xxx?v=<sha256 prefix>)
Remember to re-run this script (`npm run pages`) after editing CSS/JS/HTML.
"""
import hashlib
import re
import json
import os
import urllib.parse

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.join(HERE, "public")


def _load_site_config():
    for name in ("site.config.json", "site.config.example.json"):
        path = os.path.join(HERE, name)
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                return json.load(f)
    return {"origin": "https://example.com", "repo_url": "https://example.com/repo"}


_CFG = _load_site_config()
def _load_app_version():
    path = os.path.join(os.path.dirname(HERE), "main", "config.h")
    try:
        src = open(path, encoding="utf-8").read()
        m = re.search(r'#define APP_VERSION "([^"]+)"', src)
        return m.group(1) if m else "0.0.0"
    except OSError:
        return "0.0.0"


FW_VERSION = _load_app_version()

ORIGIN = str(_CFG.get("origin", "https://example.com")).rstrip("/")
REPO_URL = str(_CFG.get("repo_url", "https://example.com/repo")).rstrip("/")
SITE_HOST = urllib.parse.urlparse(ORIGIN).netloc or "example.com"
# Placeholders used inside the templates below; replaced with the configured
# values in write_page() so no real domain / repo URL is hard-coded in the repo.
PLACEHOLDER_HOST = "__SITE_HOST__"
PLACEHOLDER_REPO = "https://github.com/wrtx-dev/esp32-quota-monitor"
GH = PLACEHOLDER_REPO
WS_DOC = "https://docs.waveshare.com/ESP32-C3-Zero"

PATHS = {
    "zh": {"home": "/", "faq": "/faq/", "admin": "/admin/"},
    "en": {"home": "/en/", "faq": "/en/faq/", "admin": "/en/admin/"},
}
FILE_PATH = {
    "zh": {"home": "index.html", "faq": "faq/index.html", "admin": "admin/index.html"},
    "en": {"home": "en/index.html", "faq": "en/faq/index.html", "admin": "en/admin/index.html"},
}

UI = {
    "zh": {
        "lang_attr": "zh-CN",
        "brand": "ESP32-C3 在线烧录",
        "nav": {"home": "首页", "flash": "在线烧录", "download": "下载固件", "wiring": "接线图", "bom": "物料清单", "faq": "常见问题"},
        "lang_switch": "EN",
        "lang_switch_hreflang": "en",
        "theme": {"auto": "◐ 自动", "light": "☀ 浅色", "dark": "☾ 深色"},
        "theme_title": "切换主题（跟随系统 / 浅色 / 深色）",
        "nav_aria": "主导航",
        "home_crumb": "首页",
        "footer_left": "© 2026 __SITE_HOST__ — ESP32-C3 在线烧录工具",
        "footer_right": f'<a href="{GH}" rel="noopener" target="_blank">固件源码</a> · MIT License · <a href="/sitemap.xml">Sitemap</a>',
        "og_locale": "zh_CN",
        "og_locale_alt": "en_US",
        "og_image": "/assets/og-image.png",
    },
    "en": {
        "lang_attr": "en",
        "brand": "ESP32-C3 Web Flasher",
        "nav": {"home": "Home", "flash": "Flash", "download": "Download", "wiring": "Wiring", "bom": "BOM", "faq": "FAQ"},
        "lang_switch": "中文",
        "lang_switch_hreflang": "zh-CN",
        "theme": {"auto": "◐ Auto", "light": "☀ Light", "dark": "☾ Dark"},
        "theme_title": "Toggle theme (follow system / light / dark)",
        "nav_aria": "Main navigation",
        "home_crumb": "Home",
        "footer_left": "© 2026 __SITE_HOST__ — ESP32-C3 Web Flasher",
        "footer_right": f'<a href="{GH}" rel="noopener" target="_blank">Firmware source</a> · MIT License · <a href="/sitemap.xml">Sitemap</a>',
        "og_locale": "en_US",
        "og_locale_alt": "zh_CN",
        "og_image": "/assets/og-image-en.png",
    },
}


def asset_url(name):
    """Return /name?v=<content hash prefix> for cache busting."""
    path = os.path.join(ROOT, name)
    with open(path, "rb") as f:
        h = hashlib.sha256(f.read()).hexdigest()[:8]
    return f"/{name}?v={h}"


def head(lang, page, title, desc, keywords, jsonld=None, robots="index, follow, max-image-preview:large"):
    u = UI[lang]
    p_zh, p_en = PATHS["zh"][page], PATHS["en"][page]
    cur = PATHS[lang][page]
    ld = ""
    if jsonld is not None:
        ld = ('<script type="application/ld+json">\n'
              + json.dumps(jsonld, ensure_ascii=False, indent=2)
              + "\n</script>\n")
    return f'''<!DOCTYPE html>
<html lang="{u["lang_attr"]}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title>
<meta name="description" content="{desc}">
<meta name="keywords" content="{keywords}">
<meta name="author" content="wrx-dev">
<meta name="robots" content="{robots}">
<meta name="theme-color" content="#4f46e5">
<link rel="canonical" href="{ORIGIN}{cur}">
<link rel="alternate" hreflang="zh-CN" href="{ORIGIN}{p_zh}">
<link rel="alternate" hreflang="en" href="{ORIGIN}{p_en}">
<link rel="alternate" hreflang="x-default" href="{ORIGIN}{p_zh}">
<link rel="icon" href="/favicon.svg" type="image/svg+xml">
<link rel="stylesheet" href="{asset_url("assets/style.css")}">
<script src="{asset_url("assets/theme.js")}"></script>
<meta property="og:type" content="website">
<meta property="og:site_name" content="__SITE_HOST__">
<meta property="og:title" content="{title}">
<meta property="og:description" content="{desc}">
<meta property="og:url" content="{ORIGIN}{cur}">
<meta property="og:locale" content="{u["og_locale"]}">
<meta property="og:locale:alternate" content="{u["og_locale_alt"]}">
<meta property="og:image" content="{ORIGIN}{u["og_image"]}">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta name="twitter:card" content="summary_large_image">
<meta name="twitter:title" content="{title}">
<meta name="twitter:description" content="{desc}">
<meta name="twitter:image" content="{ORIGIN}{u["og_image"]}">
{ld}</head>
<body>
'''


def header(lang, active, admin=False):
    u = UI[lang]
    th = u["theme"]
    lang_alt = "en" if lang == "zh" else "zh"
    if admin:
        nav = (
            f'<a href="{PATHS[lang]["home"]}">{u["nav"]["home"]}</a>'
            f'<a href="{PATHS[lang_alt]["admin"]}" hreflang="{u["lang_switch_hreflang"]}">{u["lang_switch"]}</a>'
            f'<button type="button" class="theme-btn" data-theme-toggle data-label-auto="{th["auto"]}" '
            f'data-label-light="{th["light"]}" data-label-dark="{th["dark"]}" title="{u["theme_title"]}" '
            f'aria-label="{u["theme_title"]}">{th["auto"]}</button>'
        )
    else:
        home = PATHS[lang]["home"]
        faq = PATHS[lang]["faq"]
        items = [
            (home, u["nav"]["home"], active == "home"),
            (home + "#flash", u["nav"]["flash"], False),
            (home + "#download", u["nav"]["download"], False),
            (home + "#wiring", u["nav"]["wiring"], False),
            (home + "#bom", u["nav"]["bom"], False),
            (faq, u["nav"]["faq"], active == "faq"),
        ]
        links = "".join(
            f'<a href="{href}"{" class=\"active\"" if act else ""}>{label}</a>'
            for href, label, act in items
        )
        nav = (
            links
            + f'<a href="{PATHS[lang_alt][active]}" hreflang="{u["lang_switch_hreflang"]}">{u["lang_switch"]}</a>'
            + f'<button type="button" class="theme-btn" data-theme-toggle data-label-auto="{th["auto"]}" '
              f'data-label-light="{th["light"]}" data-label-dark="{th["dark"]}" title="{u["theme_title"]}" '
              f'aria-label="{u["theme_title"]}">{th["auto"]}</button>'
            + f'<a href="{GH}" rel="noopener" target="_blank">GitHub</a>'
        )
    return f'''<header class="site-header">
  <div class="container">
    <a class="brand" href="{PATHS[lang]["home"]}">
      <span class="logo">C3</span>
      <span>{u["brand"]}</span>
    </a>
    <nav class="nav" aria-label="{u["nav_aria"]}">
      {nav}
    </nav>
  </div>
</header>
'''


def footer(lang, scripts):
    u = UI[lang]
    tail = "".join(f'\n<script src="{asset_url(s)}"{" defer" if defer else ""}></script>'
                   if not is_module else f'\n<script type="module" src="{asset_url(s)}"></script>'
                   for s, defer, is_module in scripts)
    return f'''<footer class="site-footer">
  <div class="container">
    <span>{u["footer_left"]}</span>
    <span>{u["footer_right"]}</span>
  </div>
</footer>
{tail}
</body>
</html>
'''


def breadcrumb(lang, page, label):
    u = UI[lang]
    home = PATHS[lang]["home"]
    return f'<p class="breadcrumb"><a href="{home}">{u["home_crumb"]}</a> › <span>{label}</span></p>'


def write_page(lang, page, body_html, title, desc, keywords, jsonld=None,
               scripts=(("assets/site.js", True, False),), robots="index, follow, max-image-preview:large",
               include_footer=True):
    html = head(lang, page, title, desc, keywords, jsonld, robots)
    html += header(lang, page, admin=(page == "admin"))
    html += "<main>\n" + body_html + "\n</main>\n"
    if include_footer:
        html += footer(lang, scripts)
    else:
        html += "".join(
            (f'\n<script type="module" src="{asset_url(s)}"></script>' if is_module else
             f'\n<script src="{asset_url(s)}"{" defer" if defer else ""}></script>')
            for s, defer, is_module in scripts
        ) + "\n</body>\n</html>\n"
    html = html.replace(PLACEHOLDER_HOST, SITE_HOST).replace(PLACEHOLDER_REPO, REPO_URL)
    html = html.replace("__FW_VERSION__", FW_VERSION)
    path = os.path.join(ROOT, FILE_PATH[lang][page])
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(html)
    print("wrote", FILE_PATH[lang][page])


def crumbs_ld(lang, page, label):
    home = PATHS[lang]["home"]
    cur = PATHS[lang][page]
    return {
        "@type": "BreadcrumbList",
        "itemListElement": [
            {"@type": "ListItem", "position": 1, "name": UI[lang]["nav"]["home"], "item": ORIGIN + home},
            {"@type": "ListItem", "position": 2, "name": label, "item": ORIGIN + cur},
        ],
    }


# ---------------------------------------------------------------------------
# Wiring SVG — real Waveshare ESP32-C3-Zero pin order, only the OLED is wired
# ---------------------------------------------------------------------------
SVG = '''<svg class="wiring-svg" viewBox="0 0 1200 500" role="img" aria-labelledby="wiringTitle" xmlns="http://www.w3.org/2000/svg">
  <title id="wiringTitle">Waveshare ESP32-C3-Zero pinout wiring: OLED SSD1306 on GPIO4/GPIO5 (pads 8/9); onboard LED and BOOT need no wiring</title>

  <!-- ===== Waveshare ESP32-C3-Zero (pads 1-18, anticlockwise from USB-C) ===== -->
  <rect class="board" x="380" y="40" width="320" height="400" rx="18"/>
  <rect class="usb" x="488" y="12" width="104" height="40" rx="9"/>
  <text class="sub" x="540" y="37" text-anchor="middle">USB-C</text>
  <rect class="board" x="447" y="66" width="44" height="22" rx="6"/>
  <text class="sub" x="469" y="104" text-anchor="middle">BOOT</text>
  <rect class="board" x="589" y="66" width="44" height="22" rx="6"/>
  <text class="sub" x="611" y="104" text-anchor="middle">RESET</text>
  <rect class="board" x="497" y="150" width="86" height="86" rx="9"/>
  <text class="pin-strong" x="540" y="190" text-anchor="middle">ESP32-C3</text>
  <text class="sub" x="540" y="210" text-anchor="middle">FH4</text>
  <circle class="led-glow" cx="540" cy="288" r="16"/>
  <circle cx="540" cy="288" r="8" fill="var(--w-din)"/>
  <text class="sub" x="540" y="322" text-anchor="middle">RGB LED · GPIO10</text>
  <rect class="board" x="478" y="380" width="124" height="36" rx="7"/>
  <path d="M490 390 H590 M490 398 H590 M490 406 H590" stroke="var(--border)" stroke-width="3" fill="none"/>
  <text class="sub" x="540" y="432" text-anchor="middle">2.4G Antenna</text>

  <!-- left pads 1-9 (top to bottom) -->
  <circle cx="380" cy="112" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="380" cy="144" r="6" fill="var(--w-gnd)"/>
  <circle cx="380" cy="176" r="6" fill="var(--w-vcc)"/>
  <circle cx="380" cy="208" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="380" cy="240" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="380" cy="272" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="380" cy="304" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="380" cy="336" r="6" fill="var(--w-sda)"/>
  <circle cx="380" cy="368" r="6" fill="var(--w-scl)"/>
  <g>
    <text class="pin" x="392" y="116">5V · 1</text>
    <text class="pin-strong" x="392" y="148">GND · 2</text>
    <text class="pin-strong" x="392" y="180">3V3 · 3</text>
    <text class="pin" x="392" y="212">GPIO0 · 4</text>
    <text class="pin" x="392" y="244">GPIO1 · 5</text>
    <text class="pin" x="392" y="276">GPIO2 · 6</text>
    <text class="pin" x="392" y="308">GPIO3 · 7</text>
    <text class="pin-strong" x="392" y="340">GPIO4 · 8</text>
    <text class="pin-strong" x="392" y="372">GPIO5 · 9</text>
  </g>

  <!-- right pads 18-10 (top to bottom) -->
  <circle cx="700" cy="112" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="144" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="176" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="208" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="240" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="272" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="304" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="336" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <circle cx="700" cy="368" r="6" fill="var(--bg-soft)" stroke="var(--border)"/>
  <g>
    <text class="pin" x="688" y="116" text-anchor="end">GPIO21 · 18</text>
    <text class="pin" x="688" y="148" text-anchor="end">GPIO20 · 17</text>
    <text class="pin" x="688" y="180" text-anchor="end">GPIO19 · 16</text>
    <text class="pin" x="688" y="212" text-anchor="end">GPIO18 · 15</text>
    <text class="pin" x="688" y="244" text-anchor="end">GPIO10 · 14</text>
    <text class="pin" x="688" y="276" text-anchor="end">GPIO9 · 13</text>
    <text class="pin" x="688" y="308" text-anchor="end">GPIO8 · 12</text>
    <text class="pin" x="688" y="340" text-anchor="end">GPIO7 · 11</text>
    <text class="pin" x="688" y="372" text-anchor="end">GPIO6 · 10</text>
  </g>

  <!-- ===== OLED SSD1306 (left side: all four wires land on left pads) ===== -->
  <rect class="module" x="20" y="100" width="290" height="310" rx="16"/>
  <text class="title" x="165" y="132" text-anchor="middle">OLED SSD1306 128×64</text>
  <text class="sub" x="165" y="152" text-anchor="middle">I2C 0x3C · 3.3V</text>
  <rect class="oled-screen" x="58" y="168" width="184" height="104" rx="10"/>
  <rect x="104" y="194" width="34" height="38" rx="13" class="oled-dot"/>
  <rect x="172" y="194" width="34" height="38" rx="13" class="oled-dot"/>
  <path d="M128 246 Q148 262 168 246" fill="none" stroke="var(--ok)" stroke-width="4" stroke-linecap="round"/>
  <circle class="dot" cx="304" cy="144" r="4.5"/>
  <text class="pin-strong" x="296" y="148" text-anchor="end">GND</text>
  <circle class="dot" cx="304" cy="176" r="4.5"/>
  <text class="pin-strong" x="296" y="180" text-anchor="end">VCC</text>
  <circle class="dot" cx="304" cy="336" r="4.5"/>
  <text class="pin-strong" x="296" y="340" text-anchor="end">SDA</text>
  <circle class="dot" cx="304" cy="368" r="4.5"/>
  <text class="pin-strong" x="296" y="372" text-anchor="end">SCL</text>
  <text class="sub" x="165" y="394" text-anchor="middle">3V3→VCC · GND→GND · GPIO4→SDA · GPIO5→SCL</text>

  <!-- ===== onboard resources: no wiring needed ===== -->
  <rect class="module" x="880" y="90" width="300" height="230" rx="16"/>
  <text class="title" x="1030" y="124" text-anchor="middle">板载资源 · 无需接线</text>
  <circle class="led-glow" cx="1036" cy="176" r="15"/>
  <circle cx="1036" cy="176" r="7" fill="var(--w-din)"/>
  <text class="pin" x="904" y="181">板载 WS2812 RGB LED</text>
  <text class="pin-strong" x="904" y="212">GPIO10 · 焊盘 14（已连接）</text>
  <text class="pin" x="904" y="252">板载 BOOT 按键</text>
  <text class="pin-strong" x="904" y="283">GPIO9 · 焊盘 13（已连接）</text>

  <rect class="module" x="880" y="340" width="300" height="112" rx="14"/>
  <text class="sub" x="1030" y="372" text-anchor="middle">OLED 仅 3.3V · 默认地址 0x3C</text>
  <text class="sub" x="1030" y="398" text-anchor="middle">默认 SDA=GPIO4 · SCL=GPIO5（可配置）</text>
  <text class="sub" x="1030" y="424" text-anchor="middle">接线前断电 · I2C 线 ≤ 20cm</text>

  <!-- ===== wires: OLED only ===== -->
  <path class="wire w-gnd" d="M304 144 H374"/>
  <path class="wire w-vcc" d="M304 176 H374"/>
  <path class="wire w-sda" d="M304 336 H374"/>
  <path class="wire w-scl" d="M304 368 H374"/>

  <!-- ===== legend ===== -->
  <g>
    <circle cx="44" cy="476" r="6" fill="var(--w-vcc)"/>
    <text class="sub" x="56" y="480">3V3 → VCC（焊盘 3）</text>
    <circle cx="266" cy="476" r="6" fill="var(--w-gnd)"/>
    <text class="sub" x="278" y="480">GND（焊盘 2）</text>
    <circle cx="460" cy="476" r="6" fill="var(--w-sda)"/>
    <text class="sub" x="472" y="480">GPIO4 → SDA（焊盘 8）</text>
    <circle cx="746" cy="476" r="6" fill="var(--w-scl)"/>
    <text class="sub" x="758" y="480">GPIO5 → SCL（焊盘 9）</text>
    <circle cx="1002" cy="476" r="6" fill="var(--w-din)"/>
    <text class="sub" x="1014" y="480">板载 LED（无需接线）</text>
  </g>
</svg>'''

# ---------------------------------------------------------------------------
# Chinese pages
# ---------------------------------------------------------------------------
ZH_HOME = dict(
    title="ESP32-C3 在线烧录工具 — 烧录 / 固件下载 / 接线图 | __SITE_HOST__",
    desc="免安装的 ESP32-C3 在线烧录工具：浏览器 Web Serial 直接烧录 OpenCode / DeepSeek 用量监视器固件，支持 Chrome、Edge、Firefox；同页提供合并固件下载、esptool 命令与 Waveshare ESP32-C3-Zero 真实引脚接线图。",
    keywords="ESP32-C3, 在线烧录, Web Serial, ESP32-C3 Zero, OpenCode Go 用量, DeepSeek 余额, OLED 监视器, esptool-js, 固件下载, esp32 web flasher, 接线图",
    body='''  <section class="hero">
    <div class="container">
      <h1>ESP32-C3 在线烧录工具</h1>
      <p class="lead">在浏览器里通过 USB 串口直接给 ESP32-C3 烧录 <strong>OpenCode / DeepSeek 用量监视器</strong>固件——无需安装 Python 或 esptool。烧录、固件下载与接线图都在本页，按顺序操作即可。</p>
      <div class="badges">
        <span class="badge green">免安装 · 浏览器直连</span>
        <span class="badge">Chrome / Edge / Firefox</span>
        <span class="badge">ESP32-C3 · 4MB Flash</span>
        <span class="badge">开源 MIT</span>
      </div>
    </div>
  </section>

  <div class="container">
    <section class="card" id="flash">
      <h2>在线烧录固件</h2>
      <div class="fw-meta">
        <div><span class="k">固件版本</span><span class="v" data-fw="version">v__FW_VERSION__</span></div>
        <div><span class="k">目标芯片</span><span class="v" data-fw="chip">ESP32-C3</span></div>
        <div><span class="k">固件大小</span><span class="v" data-fw="size">—</span></div>
        <div><span class="k">SHA-256</span><span class="v" data-fw="sha">—</span></div>
      </div>
      <div class="fw-channel">
        <label for="fwChannel">固件通道</label>
        <select id="fwChannel">
          <option value="stable">正式版（稳定 / OTA 推送）</option>
          <option value="test">测试版（仅网站/USB 手动刷写）</option>
        </select>
      </div>
      <p class="hint" id="fwChannelNotice"></p>
      <p class="hint">正式版用于设备 OTA 升级通道；测试版仅供网站或 USB 手动刷写。设备 OTA 永远只检查正式版；若当前测试版版本号低于正式版，也会提示并允许升级到正式版。</p>

      <div class="notice" id="serialNotice" hidden>
        当前浏览器不支持 <strong>Web Serial</strong>。请使用最新版桌面 Chrome、Edge 或 Firefox 打开本页，或<a href="#download">下载固件</a>到本地烧录。
      </div>

      <p class="hint">支持 <strong>Chrome、Edge 以及最新版 Firefox</strong>（Web Serial API，需 HTTPS；Safari 暂不支持）。请使用带数据传输功能的 USB-C 数据线。首次使用先按<a href="#wiring">接线图</a>连接 OLED 模块（板载 LED 与按键无需接线）。可在下方展开「烧录时写入配置」，预填 WiFi、账号 API Key、OLED 地址/引脚、待机表情与设备设置。</p>

      <details class="cfg-details">
        <summary>烧录时写入配置（可选 · 仅在浏览器本地生成，不上传服务器）</summary>
        <div class="cfg-body">
          <h3>WiFi 网络</h3>
          <div class="cfg-grid">
            <div><label for="cfgSsid">WiFi 名称（SSID）</label><input type="text" id="cfgSsid" maxlength="32" placeholder="留空则烧录后在设备上配网" autocomplete="off"></div>
            <div><label for="cfgPass">WiFi 密码</label><input type="password" id="cfgPass" maxlength="64" placeholder="开放网络留空" autocomplete="off"></div>
          </div>
          <h3>账号与 API Key</h3>
          <div id="cfgAccList"></div>
          <button type="button" class="btn secondary small" id="cfgAddAcc">+ 添加账号</button>
          <h3>OLED 屏幕（可选 · 留空使用默认：地址 0x3C、SDA=GPIO4、SCL=GPIO5）</h3>
          <div class="cfg-grid">
            <div><label for="cfgOledAddr">I2C 地址</label><input type="text" id="cfgOledAddr" maxlength="6" placeholder="0x3C" autocomplete="off"></div>
            <div><label for="cfgOledSda">SDA 引脚（GPIO）</label><input type="number" id="cfgOledSda" min="2" max="21" step="1" placeholder="4"></div>
            <div><label for="cfgOledScl">SCL 引脚（GPIO）</label><input type="number" id="cfgOledScl" min="2" max="21" step="1" placeholder="5"></div>
          </div>
          <p class="hint">VCC 接 3V3、GND 接 GND，无需配置。可用引脚 GPIO2–8、GPIO20–21（GPIO0/GPIO1 为 PCB2 触摸焊盘、GPIO9 为 BOOT、GPIO10 为板载 LED，均已保留）；地址范围 0x08–0x77。</p>
          <div class="cfg-checks">
            <label><input type="checkbox" id="cfgFlip"> 显示翻转 180°（适配倒装 OLED 屏幕）</label>
          </div>
          <h3>设备设置</h3>
          <div class="cfg-grid">
            <div><label for="cfgLang">界面语言</label><select id="cfgLang"><option value="">默认（中文）</option><option value="zh">中文</option><option value="en">English</option></select></div>
            <div><label for="cfgTz">时区（UTC 偏移小时）</label><input type="number" id="cfgTz" min="-12" max="14" step="1" placeholder="默认 8"></div>
            <div><label for="cfgRefresh">数据刷新间隔（秒）</label><input type="number" id="cfgRefresh" min="15" max="3600" step="1" placeholder="默认 60"></div>
            <div><label for="cfgRotate">OLED 轮换间隔（秒）</label><input type="number" id="cfgRotate" min="5" max="120" step="1" placeholder="默认 10"></div>
            <div><label for="cfgLedMode">板载 LED</label><select id="cfgLedMode"><option value="">默认（状态指示）</option><option value="status">状态指示</option><option value="off">关闭</option><option value="red">红色常亮</option><option value="green">绿色常亮</option><option value="rainbow">多色闪烁</option></select></div>
            <div><label for="cfgLedBright">LED 亮度（5–100%）</label><input type="number" id="cfgLedBright" min="5" max="100" step="5" placeholder="默认 50"></div>
            <div><label for="cfgScreenMode">主屏显示</label><select id="cfgScreenMode"><option value="">默认（用量页面）</option><option value="usage">用量页面</option><option value="clock">仅时钟</option><option value="face">仅表情</option></select></div>
            <div><label for="cfgStandby">待机显示</label><select id="cfgStandby"><option value="">默认（时钟与表情轮播）</option><option value="clock">仅时钟</option><option value="face">仅表情</option><option value="both">时钟与表情轮播</option></select></div>
            <div><label for="cfgContrast">屏幕对比度（20–255）</label><input type="number" id="cfgContrast" min="20" max="255" step="1" placeholder="默认 207"></div>
            <div><label for="cfgClock">待机时间（秒）</label><input type="number" id="cfgClock" min="0" max="3600" step="5" placeholder="默认 30"></div>
            <div><label for="cfgOff">息屏时间（秒，0=不熄屏）</label><input type="number" id="cfgOff" min="0" max="3600" step="5" placeholder="默认 0"></div>
          </div>
          <p class="hint">主屏显示选「仅时钟」或「仅表情」后，屏幕平时始终只显示该内容，不显示用量页面、不自动轮播，也不再进入「待机显示」；后台抓取、LED、息屏超时和长按 BOOT 配网照常工作；短按 BOOT 或触摸只唤醒屏幕/立即刷新数据，不翻页。</p>
          <h3>显示内容（OLED 页面与字段）</h3>
          <div class="cfg-checks">
            <label><input type="checkbox" id="cfgDispOverview" checked> 汇总页（多账号总览）</label>
            <label><input type="checkbox" id="cfgDispTrend" checked> 趋势页（折线图 + 耗尽预测）</label>
            <label><input type="checkbox" id="cfgDispRolling" checked> OpenCode：5 小时窗口</label>
            <label><input type="checkbox" id="cfgDispWeekly" checked> OpenCode：每周</label>
            <label><input type="checkbox" id="cfgDispMonthly" checked> OpenCode：每月</label>
            <label><input type="checkbox" id="cfgDispDsb" checked> DeepSeek：赠金/充值明细</label>
          </div>
          <h3>待机表情（可多选）</h3>
          <div class="cfg-checks">
            <label><input type="checkbox" id="cfgFaceHappy" checked> 开心</label>
            <label><input type="checkbox" id="cfgFaceIdle" checked> 好奇 / 平静</label>
            <label><input type="checkbox" id="cfgFaceWorried" checked> 担心</label>
            <label><input type="checkbox" id="cfgFaceStressed" checked> 紧张</label>
            <label><input type="checkbox" id="cfgFaceDizzy" checked> 晕头转向</label>
            <label><input type="checkbox" id="cfgFaceSleepy" checked> 睡着</label>
            <label><input type="checkbox" id="cfgFaceRacing" checked> 飙车（可轮播；开心时也会偶尔出现）</label>
          </div>
          <p class="hint">待机时每「轮换间隔」在已启用的表情间循环切换（按 开心→飙车→好奇→担心→紧张→晕头转向→睡着 顺序；进入待机先按当前状态选择初始表情；只启用一种则固定）。飙车既参与轮播，也作为开心表情中的彩蛋偶尔出现；至少保留一种；修改仅影响待机表情页。</p>
          <p class="hint">以上内容只在浏览器本地打包并随固件写入设备，不会发送到本站或任何服务器。固件首次启动后导入 NVS 并擦除该分区；留空的项使用默认值或保持设备当前设置。不填任何内容也可以正常烧录（设备进入配网模式）。</p>
        </div>
      </details>

      <div class="actions">
        <button class="btn primary" id="flashBtn" type="button">连接设备并开始烧录</button>
        <a class="btn secondary" href="#download">下载固件到本地</a>
        <a class="btn secondary" href="#wiring">查看接线图</a>
      </div>

      <div class="progress-row">
        <span>烧录进度</span>
        <span id="flashPercent">0%</span>
      </div>
      <div class="progress" role="progressbar" aria-label="烧录进度" aria-valuemin="0" aria-valuemax="100">
        <span id="flashProgress"></span>
      </div>
      <div class="notice" id="flashStatus" role="status" aria-live="polite">准备就绪：点击「连接设备并开始烧录」，在弹窗中选择串口。</div>
      <pre class="log" id="flashLog" aria-label="烧录日志"></pre>
      <noscript>
        <div class="notice warn">烧录功能需要启用 JavaScript；也可以<a href="#download">下载固件</a>后本地烧录。</div>
      </noscript>

      <h3>烧录步骤</h3>
      <ol class="steps">
        <li><strong>连接开发板</strong>用支持数据传输的 USB-C 线把 ESP32-C3（ESP32-C3 Zero）接到电脑，无需安装额外驱动（使用芯片原生 USB 串口）。</li>
        <li><strong>选择串口</strong>点击「连接设备并开始烧录」，在浏览器弹出的列表里选择对应串口并允许访问。若列表为空或连接失败，按住 BOOT 键后重新插拔再试。</li>
        <li><strong>等待完成</strong>烧录约 10–20 秒，完成后设备自动重启：屏幕显示「配置模式」热点 <code>OpenCode-Mon-XXX</code>（随机后缀见屏幕，密码 <code>12345678</code>），或直接连接已保存的 WiFi。</li>
      </ol>
    </section>

    <section class="card" id="download">
      <h2>下载固件到本地</h2>
      <p class="hint">下载从 <code>0x0</code> 起始的合并固件（包含 bootloader、分区表与应用），适合用 <code>esptool.py</code> 或 ESP-IDF 离线烧录。烧录会清空 NVS，完成后需重新配网。</p>
      <div class="actions">
        <a class="btn primary" href="/firmware/esp32-quota-monitor.bin" download data-download>下载 esp32-quota-monitor.bin</a>
        <a class="btn secondary" href="/firmware/manifest.json" data-manifest-link target="_blank" rel="noopener">查看 manifest.json</a>
      </div>
      <h3>使用 esptool.py 本地烧录</h3>
      <pre><code>python -m esptool --chip esp32c3 -b 460800 write_flash 0x0 esp32-quota-monitor.bin</code></pre>
      <h3>从源码构建（ESP-IDF）</h3>
      <p class="hint">源码托管在 <a href="https://github.com/wrtx-dev/esp32-quota-monitor" rel="noopener" target="_blank">github.com/wrtx-dev/esp32-quota-monitor</a>（ESP-IDF v5.5，MIT 协议）：</p>
      <pre><code>idf.py set-target esp32c3
idf.py build
idf.py -p /dev/cu.usbmodem* flash monitor</code></pre>
    </section>

    <section class="card" id="wiring">
      <h2>接线图</h2>
      <p class="hint">按 Waveshare ESP32-C3-Zero 真实引脚顺序绘制（焊盘 1–18 从 USB-C 一端起逆时针编号）。只需外接一块 I2C OLED 模块；板载 WS2812 RGB LED（GPIO10）与 BOOT 按键（GPIO9）无需接线。</p>
      <p class="hint"><strong>默认接法</strong>：焊盘 3（3V3）→ VCC、焊盘 2（GND）→ GND、焊盘 8（GPIO4）→ SDA、焊盘 9（GPIO5）→ SCL，OLED 地址 <code>0x3C</code>。VCC / GND 固定接 3V3 / GND，无需配置。</p>
      <figure class="wiring-figure">
        ''' + SVG + '''
      </figure>
      <p class="hint">板子左列焊盘自上而下为 1–9（5V、GND、3V3、GPIO0~GPIO5），右列自上而下为 18–10（GPIO21、GPIO20、GPIO19、GPIO18、GPIO10、GPIO9、GPIO8、GPIO7、GPIO6），与官方引脚图一致；彩色焊盘为本项目接线用到的引脚。引脚顺序参考 Waveshare 官方文档：<a href="https://docs.waveshare.com/ESP32-C3-Zero" rel="noopener" target="_blank">docs.waveshare.com/ESP32-C3-Zero</a>。选购屏幕前请先看<a href="#oled-guide">OLED 屏幕选购指南</a>。</p>

      <div class="table-wrap">
        <table class="pin-table">
          <thead>
            <tr><th>模块 / 外设</th><th>模块引脚</th><th>焊盘编号</th><th>ESP32-C3 管脚</th><th>说明</th></tr>
          </thead>
          <tbody>
            <tr><td rowspan="4">OLED SSD1306 128×64（I2C）</td><td><span class="swatch vcc"></span>VCC</td><td>3</td><td>3V3</td><td>3.3V 供电，勿接 5V</td></tr>
            <tr><td><span class="swatch gnd"></span>GND</td><td>2</td><td>GND</td><td>共地</td></tr>
            <tr><td><span class="swatch sda"></span>SDA</td><td>8</td><td>GPIO4（可配置）</td><td>I2C 数据，默认 OLED 地址 0x3C（可配置）</td></tr>
            <tr><td><span class="swatch scl"></span>SCL</td><td>9</td><td>GPIO5（可配置）</td><td>I2C 时钟，400 kHz</td></tr>
          </tbody>
        </table>
      </div>
      <p class="hint">表中为<strong>默认接法</strong>（焊盘编号对应默认引脚）。该板没有固定硬件 I2C 引脚，固件默认把 GPIO4/GPIO5 用作 I2C；GPIO12~GPIO17 未引出（内置 4MB Flash）。板载 WS2812 使用 GPIO10（焊盘 14）、板载 BOOT 使用 GPIO9（焊盘 13），均已在板上连接。</p>
      <div class="notice">
        <strong>自定义 OLED 引脚 / 地址：</strong>在「在线烧录 → 烧录时写入配置 → OLED 屏幕」或设备局域网网页的「屏幕」区修改 I2C 地址（<code>0x08–0x77</code>）与 SDA / SCL 引脚。可用引脚为 GPIO2–8、GPIO20–21（GPIO0/GPIO1 为触摸焊盘、GPIO9 为 BOOT、GPIO10 为板载 LED，均已保留），且 SDA ≠ SCL；修改后请把模块 SDA / SCL 改接到对应 GPIO 焊盘，VCC / GND 仍接 3V3 / GND。地址需与模块实际一致（常见 0x3C，部分模块为 0x3D 或背面跳线可选）；不确定时保持默认即可，配置地址无响应时固件启动会自动扫描并保存实际地址。改引脚后设备会自动重启并以新配置初始化屏幕；留空 / 不修改则使用默认 0x3C / GPIO4 / GPIO5。
      </div>

      <h3>接线步骤</h3>
      <ol class="steps">
        <li><strong>断电准备</strong>接线前先断开 USB 电源，准备一块 SSD1306 128×64 I2C OLED 模块与 4 根杜邦线。</li>
        <li><strong>连接 OLED（默认接法，左侧焊盘）</strong>焊盘 3（3V3）→ VCC、焊盘 2（GND）→ GND、焊盘 8（GPIO4）→ SDA、焊盘 9（GPIO5）→ SCL，注意不要接反电源（若自定义引脚，改接所选 GPIO 对应焊盘）。</li>
        <li><strong>检查后上电</strong>核对连线与 I2C 地址（默认 0x3C），插上 USB-C 后即可<a href="#flash">在线烧录</a>——在烧录配置的「OLED 屏幕」里可一并写入自定义地址 / SDA / SCL，留空则使用默认值。烧录完成后 OLED 显示配网信息，板载 LED 与按键无需任何接线。</li>
      </ol>
      <div class="notice warn">注意：OLED 模块只能使用 3.3V 供电；I2C 连线尽量短（≤ 20 cm）。若屏幕无显示，先检查 3V3/GND 与 SDA/SCL 是否接反或虚接；排针需自行焊接（ESP32-C3-Zero-M 为预焊排针版本）。</div>
    </section>


    <section class="card" id="bom">
      <h2>物料清单（BOM）</h2>
      <p class="ssd1306-emphasis">⚠️ OLED 屏必须使用 <strong>SSD1306 驱动芯片</strong>（0.96 英寸 / 128×64 / 4 针 I2C）</p>
      <div class="table-wrap">
        <table class="pin-table">
          <thead>
            <tr><th>物料</th><th>数量</th><th>规格 / 要求</th><th>备注</th></tr>
          </thead>
          <tbody>
            <tr><td>ESP32-C3-Zero 开发板</td><td>1 块</td><td>Waveshare ESP32-C3-Zero，ESP32-C3，4MB Flash，原生 USB-C</td><td>推荐预焊排针版本；配支持数据传输的 USB-C 线</td></tr>
            <tr><td><strong>0.96" OLED 模块</strong></td><td>1 块</td><td><strong>必须 SSD1306 驱动</strong>；128×64；4 针 I2C（IIC）；3.3V；常见地址 0x3C / 0x3D（固件支持自动检测）</td><td><strong>不要买 SH1106 / SSD1309 / 7 针 SPI / 0.91" 128×32</strong></td></tr>
            <tr><td>杜邦线（母对母）或 4P 连接线</td><td>4 根</td><td>2.54 mm，长度尽量 ≤20 cm</td><td>按接线图连接 VCC / GND / SDA / SCL</td></tr>
            <tr><td>USB-C 数据线</td><td>1 根</td><td>支持数据传输（非仅充电线）</td><td>用于供电与在线烧录</td></tr>
            <tr><td>2.54 mm 4P 排针 / 排母（按需）</td><td>1 组</td><td>直针或弯针，视安装方式而定</td><td>OLED 模块若未预焊排针需自行焊接</td></tr>
            <tr><td>4.7 kΩ 电阻（可选）</td><td>2 个</td><td>仅当 OLED 模块不带 I2C 上拉时</td><td>SDA / SCL 各接 3V3；多数模块已自带</td></tr>
            <tr><td>PCB1 / PCB2 转接板（可选）</td><td>1 块</td><td>仓库 hardware 工程；PCB2 带两个裸铜触摸焊盘</td><td>不用转接板也可用杜邦线直连</td></tr>
          </tbody>
        </table>
      </div>
      <p class="hint">以上为单台设备所需物料（不含焊接工具）。购买 OLED 时请以商品页或模块背面丝印确认 <strong>SSD1306</strong>，并核对模块引脚顺序（常见 GND/VCC/SCL/SDA 或 VCC/GND/SCL/SDA）。</p>
    </section>

    <section class="card" id="oled-guide">
      <h2>OLED 屏幕选购指南</h2>
      <p class="hint">本项目只使用 <strong>0.96 英寸、128×64、SSD1306 控制器、4 针 I2C（IIC）</strong> 的 OLED 模块。购买前按下面清单核对，可避免买错或不显示。</p>
      <div class="table-wrap">
        <table class="pin-table">
          <thead>
            <tr><th>项目</th><th>要求</th><th>说明 / 避坑</th></tr>
          </thead>
          <tbody>
            <tr><td>尺寸 / 分辨率</td><td>0.96"、128×64</td><td>不要买 0.91" 128×32（分辨率不同）、1.3" SH1106（控制器/显存偏移不同）或 1.54" 等其它尺寸；0.96" 标准模块 PCB 约 27.3×27.8 mm</td></tr>
            <tr><td>驱动芯片</td><td>SSD1306</td><td>商品页或模块背面确认 <strong>SSD1306</strong>；SH1106 / SSD1309 等与本固件默认初始化不兼容</td></tr>
            <tr><td>接口 / 针数</td><td>4 pin I2C（IIC），2.54 mm 排针</td><td>不要买 7 pin SPI 版本（引脚定义不同，本固件不支持）；6 pin 模块也不是本项目的 4P 直插接口</td></tr>
            <tr><td>供电</td><td>3.3V 可用</td><td>模块标 3.3–5V 通常可用 3V3；本机 VCC 固定接 3V3，信号脚不能接 5V，切勿反接电源</td></tr>
            <tr><td>I2C 地址</td><td>0x3C（或可改）</td><td>多数模块 0x3C，少数 0x3D（背面电阻/跳线可选）；设备网页和烧录配置可改 OLED 地址（0x08–0x77）；不确定时保持默认，配置地址无响应时启动会自动扫描并保存实际地址</td></tr>
            <tr><td>引脚顺序</td><td>以模块丝印为准</td><td>常见 <code>GND / VCC / SCL / SDA</code> 与 <code>VCC / GND / SCL / SDA</code> 两种，<strong>不要凭颜色或记忆盲插</strong>；必须核对模块丝印与转接板 J3 丝印 1 脚对齐。PCB1 的 J3 为 GND/VCC/SCL/SDA；PCB2 因 OLED 旋转 180° 安装，J3 板面丝印从左到右为 SDA/SCL/VCC/GND，模块自身引脚顺序仍按模块丝印</td></tr>
            <tr><td>I2C 上拉</td><td>模块自带 4.7k–10k 上拉</td><td>常见模块已在 SDA/SCL 与 VCC 间集成上拉；若屏幕不亮/模块无上拉，在 SDA、SCL 与 3V3 间各加 4.7 kΩ；I2C 连线尽量 ≤ 20 cm</td></tr>
            <tr><td>排针 / 安装</td><td>2.54 mm 4P 直排针</td><td>排针焊在 OLED 背面（朝排母方向）；PCB2 竖直安装后屏幕高约 27.8 mm，注意外壳/摆放空间与 90° 弯针排母高度；预焊排针模块需确认方向与长度</td></tr>
            <tr><td>显示颜色</td><td>单色白/蓝 或 黄蓝双色</td><td>同为 128×64 SSD1306 4P I2C 即可；黄蓝双色为分区配色，不影响固件显示内容，建议选对比度高的白色/蓝色</td></tr>
          </tbody>
        </table>
      </div>
      <p class="hint">PCB2 触摸焊盘使用 GPIO0/GPIO1；若自定义 OLED SDA/SCL，<strong>不要把 I2C 改到 GPIO0/GPIO1</strong>（会与触摸焊盘冲突），并避开 BOOT=GPIO9、板载 LED=GPIO10。OLED 模块一般自带 I2C 上拉；若你的模块没有，需自行补 4.7 kΩ。</p>
    </section>
    <section class="card">
      <h2>关于本固件</h2>
      <div class="feature-grid">
        <div class="feature"><strong>OpenCode Go 用量</strong><span>5 小时 / 每周 / 每月三级额度百分比、重置倒计时与限流提示。</span></div>
        <div class="feature"><strong>DeepSeek 余额</strong><span>官方 API 余额、赠金与充值拆分，支持 CNY / USD。</span></div>
        <div class="feature"><strong>多账号轮换</strong><span>汇总页、用量页、趋势 sparkline 与耗尽预测，滑动切页动画。</span></div>
        <div class="feature"><strong>待机时钟 / 表情</strong><span>空闲进入待机时钟或 Mochi 风格动态表情，可轮播与自动息屏。</span></div>
        <div class="feature"><strong>纯时钟 / 表情模式</strong><span>主屏可设为用量页面、仅时钟或仅表情；纯显示时后台抓取、LED、息屏与长按配网照常。</span></div>
        <div class="feature"><strong>WiFi 配网 + 网页设置</strong><span>Captive Portal 配网，局域网页面配置账号、LED、屏幕与刷新间隔。</span></div>
        <div class="feature"><strong>板载 RGB LED</strong><span>状态指示 / 关闭 / 红绿常亮 / 多色闪烁，网页可切换。</span></div>
        <div class="feature"><strong>触摸焊盘（PCB2）</strong><span>两个裸铜触摸焊盘（GPIO0/GPIO1）支持左右翻页、单页刷新与待机唤醒。</span></div>
      </div>
      <p class="hint">浏览器兼容、烧录失败排查与隐私说明见<a href="/faq/">常见问题</a>。</p>
    </section>
  </div>''',
    jsonld=lambda: {
        "@context": "https://schema.org",
        "@graph": [
            {"@type": "WebSite", "@id": ORIGIN + "/#website", "url": ORIGIN + "/", "name": "__SITE_HOST__ — ESP32-C3 在线烧录工具", "inLanguage": ["zh-CN", "en"]},
            {
                "@type": "WebApplication",
                "name": "ESP32-C3 在线烧录工具",
                "url": ORIGIN + "/",
                "applicationCategory": "DeveloperApplication",
                "operatingSystem": "Web Browser",
                "browserRequirements": "Requires Web Serial API (latest Chrome, Edge or Firefox on desktop)",
                "softwareVersion": "__FW_VERSION__",
                "offers": {"@type": "Offer", "price": "0", "priceCurrency": "CNY"},
                "downloadUrl": ORIGIN + "/firmware/esp32-quota-monitor.bin",
                "codeRepository": GH,
                "license": "https://opensource.org/licenses/MIT",
                "description": "使用浏览器 Web Serial 在线烧录 ESP32-C3（OpenCode / DeepSeek 用量监视器）固件，也支持下载固件到本地与接线图。",
            },
            {
                "@type": "HowTo",
                "name": "如何在线烧录 ESP32-C3 固件",
                "totalTime": "PT1M",
                "tool": [{"@type": "HowToTool", "name": "Chrome / Edge / Firefox 桌面浏览器"}, {"@type": "HowToTool", "name": "支持数据传输的 USB-C 数据线"}],
                "step": [
                    {"@type": "HowToStep", "name": "连接开发板", "text": "用支持数据传输的 USB-C 线把 ESP32-C3 接到电脑。"},
                    {"@type": "HowToStep", "name": "选择串口", "text": "点击「连接设备并开始烧录」，在浏览器弹窗中选择对应串口。"},
                    {"@type": "HowToStep", "name": "等待烧录完成", "text": "等待约 10-20 秒，烧录完成后设备自动重启。"},
                ],
            },
        ],
    },
)

ZH_FAQ = dict(
    title="常见问题 — ESP32-C3 在线烧录（浏览器支持 / 烧录失败 / 隐私） | __SITE_HOST__",
    desc="ESP32-C3 在线烧录常见问题：支持哪些浏览器（Chrome、Edge、Firefox）、找不到串口怎么办、烧录会否清空配置、支持哪些芯片、如何选购 0.96 英寸 OLED 屏幕、如何离线烧录以及站点会记录哪些匿名信息。",
    keywords="ESP32-C3 烧录失败, Web Serial 浏览器支持, Firefox Web Serial, esptool 离线烧录, ESP32-C3 串口找不到",
    body='''  <section class="hero page-hero">
    <div class="container">
      <h1>常见问题</h1>
      <p class="lead">关于浏览器支持、串口连接、烧录行为、离线烧录与隐私统计的说明。</p>
      ''' + breadcrumb("zh", "faq", "常见问题") + '''
    </div>
  </section>

  <div class="container">
    <section class="card">
      <details open>
        <summary>支持哪些浏览器进行在线烧录？</summary>
        <p>需要支持 Web Serial 的桌面浏览器：最新版 Chrome、Edge 以及 Firefox 均可（Firefox 已支持 Web Serial）；Safari 暂不支持。页面必须通过 HTTPS 访问（本站即为 HTTPS）。</p>
      </details>
      <details>
        <summary>烧录会清空 ESP32-C3 上的配置吗？</summary>
        <p>会。在线烧录写入从 0x0 开始的合并固件（bootloader、分区表、应用），覆盖应用并擦除 NVS，因此 WiFi、账号与显示设置需要重新配置。</p>
      </details>
      <details>
        <summary>找不到串口或连接失败怎么办？</summary>
        <p>请使用支持数据传输的 USB-C 数据线，关闭占用串口的串口监视器；按住开发板 BOOT 键后重新插拔进入下载模式，再重试并选择对应串口。部分系统首次使用需在系统弹窗中允许串口访问。接线问题可参考<a href="/#wiring">接线图</a>。</p>
      </details>
      <details>
        <summary>支持哪些芯片和开发板？</summary>
        <p>固件面向 ESP32-C3（4MB Flash），例如 Waveshare ESP32-C3 Zero；Flash 模式为 DIO、80MHz，合并固件从地址 0x0 写入。</p>
      </details>
      <details>
        <summary>可以下载固件离线烧录吗？</summary>
        <p>可以。在<a href="/#download">首页「下载固件」</a>获取合并固件 .bin，之后可用 <code>python -m esptool --chip esp32c3 write_flash 0x0 esp32-quota-monitor.bin</code> 或 ESP-IDF 在本地烧录。</p>
      </details>
      <details>
        <summary>如何选购 0.96 英寸 OLED 屏幕？</summary>
        <p>必须选择 <strong>0.96 英寸、128×64、SSD1306 控制器、4 针 I2C（IIC）</strong> 模块（PCB 约 27.3×27.8 mm）。不要买 0.91 英寸 128×32、1.3 英寸 SH1106 或 7 针 SPI 版本。购买前核对模块丝印引脚顺序（常见 GND/VCC/SCL/SDA 或 VCC/GND/SCL/SDA），必须与转接板 J3 的 1 脚对齐；模块一般自带 4.7k–10k I2C 上拉，若没有需在 SDA/SCL 与 3V3 间各加 4.7 kΩ。完整清单见<a href="/#oled-guide">OLED 屏幕选购指南</a>。</p>
      </details>
      <details>
        <summary>站点会记录哪些信息？</summary>
        <p>仅记录匿名统计：访问页面、下载固件与烧录成功/失败的时间、国家/地区、浏览器标识及 IP 的加盐哈希，不保存原始 IP 地址。在线烧录页填写的 WiFi、API Key 等配置只在浏览器本地打包并直接写入 USB 设备，不会发送到本站或任何服务器（服务器只收到烧录成功/失败状态）。统计信息仅在站长后台查看，不在公开页面展示。</p>
      </details>
    </section>
  </div>''',
    jsonld=lambda: {
        "@context": "https://schema.org",
        "@graph": [
            {
                "@type": "FAQPage",
                "mainEntity": [
                    {"@type": "Question", "name": "支持哪些浏览器进行在线烧录？", "acceptedAnswer": {"@type": "Answer", "text": "需要支持 Web Serial 的桌面浏览器：最新版 Chrome、Edge 以及 Firefox 均可（Firefox 已支持 Web Serial）；Safari 暂不支持。页面必须通过 HTTPS 访问。"}},
                    {"@type": "Question", "name": "烧录会清空 ESP32-C3 上的配置吗？", "acceptedAnswer": {"@type": "Answer", "text": "会。在线烧录写入从 0x0 开始的合并固件（bootloader、分区表、应用），覆盖应用并擦除 NVS，因此 WiFi、账号与显示设置需要重新配置。"}},
                    {"@type": "Question", "name": "找不到串口或连接失败怎么办？", "acceptedAnswer": {"@type": "Answer", "text": "请使用支持数据传输的 USB-C 数据线，关闭占用串口的串口监视器，按住开发板 BOOT 键后重新插拔，再重试并选择对应串口。"}},
                    {"@type": "Question", "name": "支持哪些芯片和开发板？", "acceptedAnswer": {"@type": "Answer", "text": "固件面向 ESP32-C3（4MB Flash），例如 Waveshare ESP32-C3 Zero；Flash 模式为 DIO、80MHz。"}},
                    {"@type": "Question", "name": "可以下载固件离线烧录吗？", "acceptedAnswer": {"@type": "Answer", "text": "可以。首页「下载固件」提供合并固件 .bin，下载后可用 esptool.py --chip esp32c3 write_flash 0x0 或 ESP-IDF 本地烧录。"}},
                    {"@type": "Question", "name": "如何选购 0.96 英寸 OLED 屏幕？", "acceptedAnswer": {"@type": "Answer", "text": "选择 0.96 英寸 128×64、SSD1306 控制器、4 针 I2C 模块（约 27.3×27.8 mm）；不要买 0.91 英寸 128×32、1.3 英寸 SH1106 或 7 针 SPI 版本。核对模块丝印引脚顺序与转接板 J3 的 1 脚对齐；模块通常自带 4.7k–10k I2C 上拉，否则在 SDA/SCL 与 3V3 间各加 4.7 kΩ；默认地址 0x3C（部分 0x3D 可配置）。"}},
                    {"@type": "Question", "name": "站点会记录哪些信息？", "acceptedAnswer": {"@type": "Answer", "text": "仅记录匿名统计：访问页面、下载固件与烧录成功/失败的时间、国家/地区、浏览器标识及 IP 的加盐哈希，不保存原始 IP 地址。在线烧录时填写的 WiFi/API Key 配置只在浏览器本地生成并直接写入 USB 设备，不会发送到服务器；统计仅在站长后台查看。"}},
                ],
            },
            crumbs_ld("zh", "faq", "常见问题"),
        ],
    },
)

ZH_ADMIN = dict(
    title="管理员后台 | __SITE_HOST__",
    desc="站点管理员后台：查看访客与烧录统计。",
    keywords="管理员后台",
    body='''  <section class="hero page-hero">
    <div class="container">
      <h1>管理员后台</h1>
      <p class="lead">查看站点访客统计与烧录记录（仅管理员可见）。</p>
    </div>
  </section>

  <div class="container admin-wrap">
    <section class="card" id="adminLogin">
      <h2>管理员登录</h2>
      <p class="hint">请输入管理员密码。首次使用初始密码登录后会被要求重设密码。</p>
      <label for="adminPass">管理员密码</label>
      <input type="password" id="adminPass" autocomplete="current-password" placeholder="输入密码">
      <div class="actions">
        <button class="btn primary" id="loginBtn" type="button">登录</button>
      </div>
      <div class="notice" id="loginMsg" hidden></div>
    </section>

    <section class="card" id="adminReset" hidden>
      <h2 id="resetTitle">首次登录：请重置管理员密码</h2>
      <p class="hint" id="resetHint">初始密码只能使用一次。设置新密码（至少 8 位）后立即生效，之后请使用新密码登录。</p>
      <label for="newPass">新密码（至少 8 位）</label>
      <input type="password" id="newPass" autocomplete="new-password" placeholder="新密码">
      <label for="newPass2">确认新密码</label>
      <input type="password" id="newPass2" autocomplete="new-password" placeholder="再次输入新密码">
      <div class="actions">
        <button class="btn primary" id="resetBtn" type="button">保存新密码</button>
      </div>
      <div class="notice" id="resetMsg" hidden></div>
    </section>

    <section id="adminDash" hidden>
      <div class="card">
        <h2>数据概览</h2>
        <div class="stats admin-stats">
          <div class="stat"><b id="stViews">—</b><span>页面访问量（非爬虫）</span></div>
          <div class="stat"><b id="stVisitors">—</b><span>独立访客</span></div>
          <div class="stat"><b id="stDownloads">—</b><span>固件下载次数</span></div>
          <div class="stat"><b id="stFlashClicks">—</b><span>点击烧录次数</span></div>
          <div class="stat"><b id="stFlashOk">—</b><span>烧录成功</span></div>
          <div class="stat"><b id="stFlashFail">—</b><span>烧录失败 / 取消</span></div>
        </div>
        <div class="actions">
          <button class="btn secondary" id="refreshBtn" type="button">刷新数据</button>
          <button class="btn secondary" id="logoutBtn" type="button">退出登录</button>
        </div>
        <div class="notice" id="dashMsg" hidden></div>
      </div>

      <div class="card">
        <h2>最近烧录记录</h2>
        <div class="table-wrap">
          <table class="pin-table data-table">
            <thead><tr><th>时间</th><th>状态</th><th>固件</th><th>芯片</th><th>耗时</th><th>错误</th><th>地区</th></tr></thead>
            <tbody id="flashRows"><tr><td colspan="7">加载中…</td></tr></tbody>
          </table>
        </div>
      </div>

      <div class="card">
        <h2>最近访问记录</h2>
        <div class="table-wrap">
          <table class="pin-table data-table">
            <thead><tr><th>时间</th><th>事件</th><th>路径</th><th>地区 / 机房</th><th>浏览器标识</th></tr></thead>
            <tbody id="visitRows"><tr><td colspan="5">加载中…</td></tr></tbody>
          </table>
        </div>
      </div>
    </section>
  </div>''',
    jsonld=None,
)

# ---------------------------------------------------------------------------
# English pages
# ---------------------------------------------------------------------------
EN_HOME = dict(
    title="ESP32-C3 Web Flasher — Flash, Download & Wiring Guide | __SITE_HOST__",
    desc="Install-free ESP32-C3 web flasher: flash the OpenCode / DeepSeek usage monitor firmware over USB with Web Serial (Chrome, Edge, Firefox), download the merged .bin for local flashing and follow the real Waveshare ESP32-C3-Zero pinout wiring guide — all on one page.",
    keywords="ESP32-C3, web flasher, Web Serial, ESP32-C3 Zero, OpenCode Go usage, DeepSeek balance, OLED monitor, esptool-js, firmware download, esp32 online flasher, wiring diagram",
    body='''  <section class="hero">
    <div class="container">
      <h1>ESP32-C3 Web Flasher</h1>
      <p class="lead">Flash the <strong>OpenCode / DeepSeek usage monitor</strong> firmware straight from your browser over USB — no Python or esptool needed. Flashing, firmware download and the wiring guide are all on this page.</p>
      <div class="badges">
        <span class="badge green">No install · Browser over USB</span>
        <span class="badge">Chrome / Edge / Firefox</span>
        <span class="badge">ESP32-C3 · 4MB flash</span>
        <span class="badge">Open source MIT</span>
      </div>
    </div>
  </section>

  <div class="container">
    <section class="card" id="flash">
      <h2>Flash firmware online</h2>
      <div class="fw-meta">
        <div><span class="k">Firmware version</span><span class="v" data-fw="version">v__FW_VERSION__</span></div>
        <div><span class="k">Target chip</span><span class="v" data-fw="chip">ESP32-C3</span></div>
        <div><span class="k">Firmware size</span><span class="v" data-fw="size">—</span></div>
        <div><span class="k">SHA-256</span><span class="v" data-fw="sha">—</span></div>
      </div>
      <div class="fw-channel">
        <label for="fwChannel">Firmware channel</label>
        <select id="fwChannel">
          <option value="stable">Stable (OTA channel)</option>
          <option value="test">Test / beta (manual flash only)</option>
        </select>
      </div>
      <p class="hint" id="fwChannelNotice"></p>
      <p class="hint">Stable is used for device OTA updates; test builds are only available for website/USB flashing. Devices only OTA-check the stable channel — a test build with a lower version than stable is still offered the stable update.</p>

      <div class="notice" id="serialNotice" hidden>
        This browser does not support <strong>Web Serial</strong>. Use the latest desktop Chrome, Edge or Firefox,
        or <a href="#download">download the firmware</a> and flash it locally.
      </div>

      <p class="hint">Works in <strong>Chrome, Edge and the latest Firefox</strong> (Web Serial API over HTTPS; Safari is not supported). Use a USB-C cable that supports data transfer. Wire the OLED module first using the <a href="#wiring">wiring guide</a> — the onboard LED and BOOT button need no wiring. Expand "Provision settings while flashing" below to pre-fill WiFi, account API keys, OLED address/pins, standby expressions and device settings.</p>

      <details class="cfg-details">
        <summary>Provision settings while flashing (optional · generated locally, never uploaded)</summary>
        <div class="cfg-body">
          <h3>WiFi</h3>
          <div class="cfg-grid">
            <div><label for="cfgSsid">WiFi name (SSID)</label><input type="text" id="cfgSsid" maxlength="32" placeholder="Leave empty to use the setup hotspot" autocomplete="off"></div>
            <div><label for="cfgPass">WiFi password</label><input type="password" id="cfgPass" maxlength="64" placeholder="Empty for open networks" autocomplete="off"></div>
          </div>
          <h3>Accounts &amp; API keys</h3>
          <div id="cfgAccList"></div>
          <button type="button" class="btn secondary small" id="cfgAddAcc">+ Add account</button>
          <h3>OLED display (optional · leave empty for defaults: address 0x3C, SDA=GPIO4, SCL=GPIO5)</h3>
          <div class="cfg-grid">
            <div><label for="cfgOledAddr">I2C address</label><input type="text" id="cfgOledAddr" maxlength="6" placeholder="0x3C" autocomplete="off"></div>
            <div><label for="cfgOledSda">SDA pin (GPIO)</label><input type="number" id="cfgOledSda" min="2" max="21" step="1" placeholder="4"></div>
            <div><label for="cfgOledScl">SCL pin (GPIO)</label><input type="number" id="cfgOledScl" min="2" max="21" step="1" placeholder="5"></div>
          </div>
          <p class="hint">VCC goes to 3V3 and GND to GND — nothing to configure here. Usable pins: GPIO2–8, GPIO20–21 (GPIO0/GPIO1 are PCB2 touch pads, GPIO9 is BOOT and GPIO10 is the onboard LED — all reserved); address range 0x08–0x77.</p>
          <div class="cfg-checks">
            <label><input type="checkbox" id="cfgFlip"> Flip display 180° (for inverted OLED mounting)</label>
          </div>
          <h3>Device settings</h3>
          <div class="cfg-grid">
            <div><label for="cfgLang">Language</label><select id="cfgLang"><option value="">Default (Chinese)</option><option value="zh">中文</option><option value="en">English</option></select></div>
            <div><label for="cfgTz">Timezone (UTC offset hours)</label><input type="number" id="cfgTz" min="-12" max="14" step="1" placeholder="Default 8"></div>
            <div><label for="cfgRefresh">Data refresh interval (s)</label><input type="number" id="cfgRefresh" min="15" max="3600" step="1" placeholder="Default 60"></div>
            <div><label for="cfgRotate">OLED rotation interval (s)</label><input type="number" id="cfgRotate" min="5" max="120" step="1" placeholder="Default 10"></div>
            <div><label for="cfgLedMode">Onboard LED</label><select id="cfgLedMode"><option value="">Default (status)</option><option value="status">Status indicator</option><option value="off">Off</option><option value="red">Steady red</option><option value="green">Steady green</option><option value="rainbow">Multi-colour blink</option></select></div>
            <div><label for="cfgLedBright">LED brightness (5–100%)</label><input type="number" id="cfgLedBright" min="5" max="100" step="5" placeholder="Default 50"></div>
            <div><label for="cfgScreenMode">Main display</label><select id="cfgScreenMode"><option value="">Default (usage pages)</option><option value="usage">Usage pages</option><option value="clock">Clock only</option><option value="face">Mascot face only</option></select></div>
            <div><label for="cfgStandby">Standby display</label><select id="cfgStandby"><option value="">Default (rotate clock &amp; face)</option><option value="clock">Clock only</option><option value="face">Mascot face only</option><option value="both">Rotate clock &amp; face</option></select></div>
            <div><label for="cfgContrast">Screen contrast (20–255)</label><input type="number" id="cfgContrast" min="20" max="255" step="1" placeholder="Default 207"></div>
            <div><label for="cfgClock">Standby after (seconds)</label><input type="number" id="cfgClock" min="0" max="3600" step="5" placeholder="Default 30"></div>
            <div><label for="cfgOff">Screen off after (seconds, 0=never)</label><input type="number" id="cfgOff" min="0" max="3600" step="5" placeholder="Default 0"></div>
          </div>
          <p class="hint">With “Clock only” or “Mascot face only” selected under Main display, the OLED always shows that content in normal operation instead of usage pages, with no auto page rotation and no standby display switching. Background fetching, LED, screen-off timeout and BOOT long-press provisioning still work; short-press BOOT or touch only wakes the screen / refreshes data and never changes page.</p>
          <h3>Display content (OLED pages &amp; fields)</h3>
          <div class="cfg-checks">
            <label><input type="checkbox" id="cfgDispOverview" checked> Overview page (multi-account summary)</label>
            <label><input type="checkbox" id="cfgDispTrend" checked> Trend page (sparkline + prediction)</label>
            <label><input type="checkbox" id="cfgDispRolling" checked> OpenCode: 5-hour window</label>
            <label><input type="checkbox" id="cfgDispWeekly" checked> OpenCode: weekly</label>
            <label><input type="checkbox" id="cfgDispMonthly" checked> OpenCode: monthly</label>
            <label><input type="checkbox" id="cfgDispDsb" checked> DeepSeek: granted/top-up split</label>
          </div>
          <h3>Standby expressions (multi-select)</h3>
          <div class="cfg-checks">
            <label><input type="checkbox" id="cfgFaceHappy" checked> Happy</label>
            <label><input type="checkbox" id="cfgFaceIdle" checked> Curious / idle</label>
            <label><input type="checkbox" id="cfgFaceWorried" checked> Worried</label>
            <label><input type="checkbox" id="cfgFaceStressed" checked> Stressed</label>
            <label><input type="checkbox" id="cfgFaceDizzy" checked> Dizzy</label>
            <label><input type="checkbox" id="cfgFaceSleepy" checked> Sleepy</label>
            <label><input type="checkbox" id="cfgFaceRacing" checked> Racing (rotates; also an easter egg in happy)</label>
          </div>
          <p class="hint">In standby the face cycles through the enabled expressions every rotation interval (order: happy → racing → curious → worried → stressed → dizzy → sleepy; the current state picks the initial expression; a single enabled expression stays fixed). Racing rotates as a standalone expression and also appears as an occasional easter egg in happy; keep at least one. Only affects the standby mascot face.</p>
          <p class="hint">Everything above is packed in your browser and written to the device together with the firmware — nothing is sent to this site or any server. The firmware imports it into NVS on first boot and erases the partition. Empty fields keep device defaults / current settings. You can also flash with nothing filled in (the device opens the setup hotspot).</p>
        </div>
      </details>

      <div class="actions">
        <button class="btn primary" id="flashBtn" type="button">Connect &amp; flash</button>
        <a class="btn secondary" href="#download">Download firmware</a>
        <a class="btn secondary" href="#wiring">Wiring diagram</a>
      </div>

      <div class="progress-row">
        <span>Flash progress</span>
        <span id="flashPercent">0%</span>
      </div>
      <div class="progress" role="progressbar" aria-label="Flash progress" aria-valuemin="0" aria-valuemax="100">
        <span id="flashProgress"></span>
      </div>
      <div class="notice" id="flashStatus" role="status" aria-live="polite">Ready: click "Connect &amp; flash" and choose the serial port in the dialog.</div>
      <pre class="log" id="flashLog" aria-label="Flash log"></pre>
      <noscript>
        <div class="notice warn">Flashing needs JavaScript; you can still <a href="#download">download the firmware</a> and flash it locally.</div>
      </noscript>

      <h3>How to flash</h3>
      <ol class="steps">
        <li><strong>Connect the board</strong>Plug the ESP32-C3 (ESP32-C3 Zero) into the computer with a data-capable USB-C cable. No extra drivers are required for the native USB serial port.</li>
        <li><strong>Pick the serial port</strong>Click "Connect &amp; flash" and choose the device in the browser's port picker. If nothing appears or connecting fails, hold BOOT while re-plugging, then retry.</li>
        <li><strong>Wait for completion</strong>Flashing takes about 10–20 seconds; the board restarts automatically and opens the <code>OpenCode-Mon-XXX</code> setup hotspot (random suffix shown on screen, password <code>12345678</code>) or joins the saved WiFi.</li>
      </ol>
    </section>

    <section class="card" id="download">
      <h2>Download firmware</h2>
      <p class="hint">The download is a merged image starting at <code>0x0</code> (bootloader, partition table and application), ready for <code>esptool.py</code> or ESP-IDF. Flashing erases NVS, so WiFi and settings must be configured again afterwards.</p>
      <div class="actions">
        <a class="btn primary" href="/firmware/esp32-quota-monitor.bin" download data-download>Download esp32-quota-monitor.bin</a>
        <a class="btn secondary" href="/firmware/manifest.json" data-manifest-link target="_blank" rel="noopener">View manifest.json</a>
      </div>
      <h3>Flash locally with esptool.py</h3>
      <pre><code>python -m esptool --chip esp32c3 -b 460800 write_flash 0x0 esp32-quota-monitor.bin</code></pre>
      <h3>Build from source (ESP-IDF)</h3>
      <p class="hint">Source code lives at <a href="https://github.com/wrtx-dev/esp32-quota-monitor" rel="noopener" target="_blank">github.com/wrtx-dev/esp32-quota-monitor</a> (ESP-IDF v5.5, MIT license):</p>
      <pre><code>idf.py set-target esp32c3
idf.py build
idf.py -p /dev/cu.usbmodem* flash monitor</code></pre>
    </section>

    <section class="card" id="wiring">
      <h2>Wiring diagram</h2>
      <p class="hint">Drawn with the real Waveshare ESP32-C3-Zero pin order (pads 1–18 numbered anticlockwise from the USB-C end). Only an external I2C OLED module is needed; the onboard WS2812 RGB LED (GPIO10) and BOOT button (GPIO9) need no wiring.</p>
      <p class="hint"><strong>Default wiring</strong>: pad 3 (3V3) → VCC, pad 2 (GND) → GND, pad 8 (GPIO4) → SDA, pad 9 (GPIO5) → SCL, OLED address <code>0x3C</code>. VCC / GND are fixed to 3V3 / GND — nothing to configure.</p>
      <figure class="wiring-figure">
        ''' + SVG + '''
      </figure>
      <p class="hint">Left-side pads (top to bottom) are 1–9: 5V, GND, 3V3, GPIO0–GPIO5. Right-side pads (top to bottom) are 18–10: GPIO21, GPIO20, GPIO19, GPIO18, GPIO10, GPIO9, GPIO8, GPIO7, GPIO6 — matching the official pinout. Coloured pads are the pins used by this project. Reference: <a href="https://docs.waveshare.com/ESP32-C3-Zero" rel="noopener" target="_blank">docs.waveshare.com/ESP32-C3-Zero</a>. See the <a href="#oled-guide">OLED display buying guide</a> before ordering a screen.</p>

      <div class="table-wrap">
        <table class="pin-table">
          <thead>
            <tr><th>Module / part</th><th>Module pin</th><th>Pad</th><th>ESP32-C3 pin</th><th>Notes</th></tr>
          </thead>
          <tbody>
            <tr><td rowspan="4">OLED SSD1306 128×64 (I2C)</td><td><span class="swatch vcc"></span>VCC</td><td>3</td><td>3V3</td><td>3.3V only — do not use 5V</td></tr>
            <tr><td><span class="swatch gnd"></span>GND</td><td>2</td><td>GND</td><td>Common ground</td></tr>
            <tr><td><span class="swatch sda"></span>SDA</td><td>8</td><td>GPIO4 (configurable)</td><td>I2C data, default OLED address 0x3C (configurable)</td></tr>
            <tr><td><span class="swatch scl"></span>SCL</td><td>9</td><td>GPIO5 (configurable)</td><td>I2C clock, 400 kHz</td></tr>
          </tbody>
        </table>
      </div>
      <p class="hint">The table shows the <strong>default wiring</strong> (pad numbers match the default pins). The ESP32-C3-Zero has no dedicated hardware I2C pins; the firmware uses GPIO4/GPIO5 as I2C by default. GPIO12–GPIO17 are not broken out (stacked 4MB flash). The onboard WS2812 uses GPIO10 (pad 14) and the onboard BOOT button uses GPIO9 (pad 13) — both are already connected on the board.</p>
      <div class="notice">
        <strong>Custom OLED pins / address:</strong> change the I2C address (<code>0x08–0x77</code>) and SDA / SCL pins under “Flash settings → OLED display” or on the device LAN page’s screen section. Usable pins are GPIO2–8 and GPIO20–21 (GPIO0/GPIO1 are touch pads, GPIO9 BOOT and GPIO10 the onboard LED — all reserved), and SDA must differ from SCL. Rewire the module’s SDA / SCL to the chosen GPIO pads; VCC / GND stay on 3V3 / GND. The address must match the module (usually 0x3C, some are 0x3D or selectable via a solder jumper); if unsure keep the default — on boot the firmware auto-scans and saves the actual address when the configured one does not respond. After changing pins the device restarts automatically to re-initialise the display; leaving the fields empty keeps the defaults 0x3C / GPIO4 / GPIO5.
      </div>

      <h3>Wiring steps</h3>
      <ol class="steps">
        <li><strong>Power off</strong>Disconnect USB power before wiring; prepare an SSD1306 128×64 I2C OLED module and four jumper wires.</li>
        <li><strong>Connect the OLED (default wiring, left pads)</strong>Pad 3 (3V3) → VCC, pad 2 (GND) → GND, pad 8 (GPIO4) → SDA, pad 9 (GPIO5) → SCL. Double-check polarity (for custom pins, use the corresponding GPIO pads instead).</li>
        <li><strong>Check and power up</strong>Verify the wiring and I2C address (default 0x3C), plug in USB-C and <a href="#flash">flash online</a> — the “OLED display” section of the flash settings also writes a custom address / SDA / SCL; leave them empty for defaults. The OLED shows setup info when finished; the onboard LED and button need no wiring.</li>
      </ol>
      <div class="notice warn">Note: the OLED module is 3.3V only, and I2C wires should stay short (≤ 20 cm). If the display stays dark, re-check 3V3/GND and SDA/SCL for swapped or loose wires. Pin headers must be soldered (ESP32-C3-Zero-M comes with pre-soldered headers).</div>
    </section>


    <section class="card" id="bom">
      <h2>Bill of Materials (BOM)</h2>
      <p class="ssd1306-emphasis">⚠️ The OLED display must use an <strong>SSD1306 controller</strong> (0.96", 128×64, 4-pin I2C)</p>
      <div class="table-wrap">
        <table class="pin-table">
          <thead>
            <tr><th>Part</th><th>Qty</th><th>Spec / requirement</th><th>Notes</th></tr>
          </thead>
          <tbody>
            <tr><td>ESP32-C3-Zero board</td><td>1</td><td>Waveshare ESP32-C3-Zero, ESP32-C3, 4MB Flash, native USB-C</td><td>Pre-soldered headers recommended; use a data-capable USB-C cable</td></tr>
            <tr><td><strong>0.96" OLED module</strong></td><td>1</td><td><strong>Must use an SSD1306 controller</strong>; 128×64; 4-pin I2C (IIC); 3.3V; common address 0x3C / 0x3D (firmware auto-detects)</td><td><strong>Do not buy SH1106 / SSD1309 / 7-pin SPI / 0.91" 128×32</strong></td></tr>
            <tr><td>Female-to-female jumper wires or 4P cable</td><td>4</td><td>2.54 mm, keep length ≤20 cm where possible</td><td>Wire VCC / GND / SDA / SCL per the wiring diagram</td></tr>
            <tr><td>USB-C data cable</td><td>1</td><td>Supports data (not charge-only)</td><td>For power and web flashing</td></tr>
            <tr><td>2.54 mm 4P pin header / socket (as needed)</td><td>1 set</td><td>Straight or right-angle depending on mounting</td><td>Solder it yourself if the OLED module comes without a header</td></tr>
            <tr><td>4.7 kΩ resistors (optional)</td><td>2</td><td>Only if the OLED module has no I2C pull-ups</td><td>Pull SDA / SCL to 3V3; most modules include them</td></tr>
            <tr><td>PCB1 / PCB2 adapter board (optional)</td><td>1</td><td>From the repository hardware project; PCB2 includes two bare touch pads</td><td>Jumper wires work fine without an adapter</td></tr>
          </tbody>
        </table>
      </div>
      <p class="hint">This is the bill of materials for one device (tools/solder not included). Confirm <strong>SSD1306</strong> on the listing or module silkscreen when buying the OLED, and check the module pin order (common orders: GND/VCC/SCL/SDA or VCC/GND/SCL/SDA).</p>
    </section>

    <section class="card" id="oled-guide">
      <h2>OLED display buying guide</h2>
      <p class="hint">This project only uses <strong>0.96-inch, 128×64, SSD1306 controller, 4-pin I2C (IIC)</strong> OLED modules. Check the list below before buying to avoid incompatible or non-working parts.</p>
      <div class="table-wrap">
        <table class="pin-table">
          <thead>
            <tr><th>Item</th><th>Requirement</th><th>Notes / pitfalls</th></tr>
          </thead>
          <tbody>
            <tr><td>Size / resolution</td><td>0.96", 128×64</td><td>Do not buy 0.91" 128×32 (different resolution), 1.3" SH1106 (different controller/offset) or other sizes such as 1.54"; typical 0.96" module PCB is about 27.3×27.8 mm</td></tr>
            <tr><td>Controller</td><td>SSD1306</td><td>Confirm <strong>SSD1306</strong> on the listing or module back; SH1106 / SSD1309 and similar are not compatible with the firmware's default init</td></tr>
            <tr><td>Interface / pins</td><td>4-pin I2C (IIC), 2.54 mm header</td><td>Do not buy 7-pin SPI modules (different pinout, not supported); 6-pin modules are not the 4P direct-plug interface</td></tr>
            <tr><td>Supply</td><td>3.3V capable</td><td>Modules rated 3.3–5V normally work at 3V3; this project ties VCC to 3V3, never feed 5V into signal pins, and never reverse polarity</td></tr>
            <tr><td>I2C address</td><td>0x3C (or configurable)</td><td>Most modules are 0x3C, some are 0x3D (back resistor/jumper); the device LAN page and flash-time provision form can change the OLED address (0x08–0x77); if unsure keep the default — boot auto-scans and saves the actual address when the configured one does not respond</td></tr>
            <tr><td>Pin order</td><td>Follow the module silkscreen</td><td>Common orders are <code>GND / VCC / SCL / SDA</code> and <code>VCC / GND / SCL / SDA</code> — <strong>never plug in by wire colour or memory</strong>. Match module silkscreen to adapter J3 pin 1. PCB1 J3 is GND/VCC/SCL/SDA; PCB2 mounts the OLED rotated 180°, so its J3 silkscreen reads SDA/SCL/VCC/GND left to right while the module's own order still follows its silkscreen</td></tr>
            <tr><td>I2C pull-ups</td><td>Onboard 4.7k–10k typically</td><td>Most modules include pull-ups from SDA/SCL to VCC; if the display stays dark or your module lacks them, add 4.7 kΩ from SDA and SCL to 3V3; keep I2C wires ≤ 20 cm</td></tr>
            <tr><td>Header / mounting</td><td>2.54 mm 4P straight header</td><td>Solder the header on the OLED back facing the socket; on PCB2 the vertical screen rises about 27.8 mm above the board — check enclosure/desk clearance and the 90° right-angle socket height; pre-soldered modules need the right pin direction/length</td></tr>
            <tr><td>Colour</td><td>Monochrome white/blue or yellow/blue</td><td>Any SSD1306 128×64 4P I2C module works; yellow/blue modules just have a split colour zone and do not change displayed content; high-contrast white/blue is recommended</td></tr>
          </tbody>
        </table>
      </div>
      <p class="hint">PCB2 touch pads use GPIO0/GPIO1; if you customise OLED SDA/SCL, <strong>do not move I2C to GPIO0/GPIO1</strong> (it conflicts with the touch pads), and avoid BOOT=GPIO9 and onboard LED=GPIO10. OLED modules normally include I2C pull-ups; add 4.7 kΩ yourself if yours does not.</p>
    </section>
    <section class="card">
      <h2>About the firmware</h2>
      <div class="feature-grid">
        <div class="feature"><strong>OpenCode Go usage</strong><span>5-hour / weekly / monthly quota percentages, reset countdowns and limit screen.</span></div>
        <div class="feature"><strong>DeepSeek balance</strong><span>Official API balance with granted / topped-up split, CNY or USD.</span></div>
        <div class="feature"><strong>Multi-account rotation</strong><span>Overview, usage and trend pages with sparkline, prediction and slide animation.</span></div>
        <div class="feature"><strong>Standby clock / mascot</strong><span>Idle clock or lively animated mascot face, selectable rotation and screen-off.</span></div>
        <div class="feature"><strong>Clock-only / face-only mode</strong><span>Main display can be usage pages, clock only or mascot face only; fetching, LED, screen-off and provisioning keep working.</span></div>
        <div class="feature"><strong>WiFi setup + web UI</strong><span>Captive portal provisioning; configure accounts, LED, screen and intervals on your LAN.</span></div>
        <div class="feature"><strong>Onboard RGB LED</strong><span>Status / off / steady red / steady green / multi-colour blink modes.</span></div>
        <div class="feature"><strong>Touch pads (PCB2)</strong><span>Two bare copper pads (GPIO0/GPIO1) for previous/next page, single-page refresh and standby wake.</span></div>
      </div>
      <p class="hint">Browser support, flashing troubleshooting and privacy notes are in the <a href="/en/faq/">FAQ</a>.</p>
    </section>
  </div>''',
    jsonld=lambda: {
        "@context": "https://schema.org",
        "@graph": [
            {"@type": "WebSite", "@id": ORIGIN + "/#website", "url": ORIGIN + "/", "name": "__SITE_HOST__ — ESP32-C3 Web Flasher", "inLanguage": ["zh-CN", "en"]},
            {
                "@type": "WebApplication",
                "name": "ESP32-C3 Web Flasher",
                "url": ORIGIN + "/en/",
                "applicationCategory": "DeveloperApplication",
                "operatingSystem": "Web Browser",
                "browserRequirements": "Requires Web Serial API (latest Chrome, Edge or Firefox on desktop)",
                "softwareVersion": "__FW_VERSION__",
                "offers": {"@type": "Offer", "price": "0", "priceCurrency": "USD"},
                "downloadUrl": ORIGIN + "/firmware/esp32-quota-monitor.bin",
                "codeRepository": GH,
                "license": "https://opensource.org/licenses/MIT",
                "description": "Flash ESP32-C3 (OpenCode / DeepSeek usage monitor) firmware from the browser using Web Serial, download it for local flashing, and follow the real ESP32-C3-Zero wiring guide.",
            },
            {
                "@type": "HowTo",
                "name": "How to flash ESP32-C3 firmware from the browser",
                "totalTime": "PT1M",
                "tool": [{"@type": "HowToTool", "name": "Desktop Chrome / Edge / Firefox"}, {"@type": "HowToTool", "name": "Data-capable USB-C cable"}],
                "step": [
                    {"@type": "HowToStep", "name": "Connect the board", "text": "Plug the ESP32-C3 into the computer with a data-capable USB-C cable."},
                    {"@type": "HowToStep", "name": "Pick the serial port", "text": "Click Connect & flash and choose the device in the browser port picker."},
                    {"@type": "HowToStep", "name": "Wait for completion", "text": "After about 10-20 seconds the device restarts automatically."},
                ],
            },
        ],
    },
)

EN_FAQ = dict(
    title="FAQ — ESP32-C3 Web Flasher (Browser Support / Troubleshooting / Privacy) | __SITE_HOST__",
    desc="Frequently asked questions about the ESP32-C3 web flasher: supported browsers (Chrome, Edge, Firefox), serial port troubleshooting, whether flashing erases settings, how to choose a 0.96-inch OLED display, offline flashing and the anonymous statistics recorded.",
    keywords="ESP32-C3 flash failed, Web Serial browser support, Firefox Web Serial, esptool offline flash, ESP32-C3 serial port not found",
    body='''  <section class="hero page-hero">
    <div class="container">
      <h1>FAQ</h1>
      <p class="lead">Browser support, serial connection, flashing behaviour, offline flashing and privacy notes.</p>
      ''' + breadcrumb("en", "faq", "FAQ") + '''
    </div>
  </section>

  <div class="container">
    <section class="card">
      <details open>
        <summary>Which browsers support web flashing here?</summary>
        <p>Any desktop browser with the Web Serial API: the latest Chrome, Edge and Firefox (Firefox now supports Web Serial). Safari is not supported, and the page must be served over HTTPS.</p>
      </details>
      <details>
        <summary>Does flashing erase the configuration on my ESP32-C3?</summary>
        <p>Yes. The merged image from 0x0 covers bootloader, partition table and application, and erases NVS, so WiFi, accounts and display settings need to be configured again.</p>
      </details>
      <details>
        <summary>No serial port shows up or connecting fails — what now?</summary>
        <p>Use a data-capable USB-C cable and close any serial monitor holding the port. Hold the BOOT button while re-plugging to enter download mode, then retry and select the right port. See the <a href="/en/#wiring">wiring diagram</a> for connection issues.</p>
      </details>
      <details>
        <summary>Which chips and boards are supported?</summary>
        <p>ESP32-C3 with 4MB flash (e.g. Waveshare ESP32-C3 Zero); flash mode DIO at 80MHz, written at address 0x0.</p>
      </details>
      <details>
        <summary>Can I download the firmware and flash it locally?</summary>
        <p>Yes. Get the merged .bin from <a href="/en/#download">the download section</a> and run <code>python -m esptool --chip esp32c3 write_flash 0x0 esp32-quota-monitor.bin</code>, or use ESP-IDF.</p>
      </details>
      <details>
        <summary>How do I choose a 0.96-inch OLED display?</summary>
        <p>Use a <strong>0.96-inch, 128×64, SSD1306, 4-pin I2C (IIC)</strong> module (PCB about 27.3×27.8 mm). Do not buy 0.91-inch 128×32, 1.3-inch SH1106 or 7-pin SPI versions. Check the module silkscreen pin order (common orders: GND/VCC/SCL/SDA or VCC/GND/SCL/SDA) and align pin 1 with the adapter J3 marking; modules normally include 4.7k–10k I2C pull-ups, otherwise add 4.7 kΩ from SDA/SCL to 3V3. See the <a href="/en/#oled-guide">OLED display buying guide</a> for the full checklist.</p>
      </details>
      <details>
        <summary>What information does the site record?</summary>
        <p>Anonymous statistics only: page views, download events and flash success/failure with time, country, browser identifier and a salted hash of the IP. Raw IP addresses are never stored. WiFi and API keys entered on the flash page are packed in your browser and written straight to the USB device — they are never sent to this site or any server (only the flash success/failure status is reported). The statistics are visible only in the site owner's admin backend.</p>
      </details>
    </section>
  </div>''',
    jsonld=lambda: {
        "@context": "https://schema.org",
        "@graph": [
            {
                "@type": "FAQPage",
                "mainEntity": [
                    {"@type": "Question", "name": "Which browsers support web flashing here?", "acceptedAnswer": {"@type": "Answer", "text": "Any desktop browser with the Web Serial API: the latest Chrome, Edge and Firefox (Firefox now supports Web Serial). Safari is not supported. The page must be served over HTTPS."}},
                    {"@type": "Question", "name": "Does flashing erase the configuration on my ESP32-C3?", "acceptedAnswer": {"@type": "Answer", "text": "Yes. Web flashing writes the merged image from address 0x0 (bootloader, partition table, application) and erases NVS, so WiFi, accounts and display settings need to be configured again."}},
                    {"@type": "Question", "name": "No serial port shows up or connecting fails — what now?", "acceptedAnswer": {"@type": "Answer", "text": "Use a USB-C cable that supports data, close any serial monitor holding the port, hold the BOOT button while re-plugging the board to enter download mode, then retry and pick the right port."}},
                    {"@type": "Question", "name": "Which chips and boards are supported?", "acceptedAnswer": {"@type": "Answer", "text": "The firmware targets ESP32-C3 with 4MB flash (e.g. Waveshare ESP32-C3 Zero); flash mode DIO at 80MHz, written at address 0x0."}},
                    {"@type": "Question", "name": "Can I download the firmware and flash it locally?", "acceptedAnswer": {"@type": "Answer", "text": "Yes. A merged .bin is available in the download section and can be written with esptool.py --chip esp32c3 write_flash 0x0 or with ESP-IDF."}},
                    {"@type": "Question", "name": "How do I choose a 0.96-inch OLED display?", "acceptedAnswer": {"@type": "Answer", "text": "Use a 0.96-inch 128×64 SSD1306 4-pin I2C module (PCB about 27.3×27.8 mm). Avoid 0.91-inch 128×32, 1.3-inch SH1106 and 7-pin SPI versions. Match the module silkscreen pin order to adapter J3 pin 1; modules usually include 4.7k–10k I2C pull-ups, otherwise add 4.7 kΩ from SDA/SCL to 3V3; default address is 0x3C (some 0x3D, configurable)."}},
                    {"@type": "Question", "name": "What information does the site record?", "acceptedAnswer": {"@type": "Answer", "text": "Only anonymous statistics: page views, download events and flash success/failure with time, country, browser identifier and a salted hash of the IP. Raw IP addresses are never stored. WiFi and API keys entered on the flash page are packed in the browser and written directly to the USB device, never sent to any server; statistics are visible only in the site owner's admin backend."}},
                ],
            },
            crumbs_ld("en", "faq", "FAQ"),
        ],
    },
)

EN_ADMIN = dict(
    title="Admin | __SITE_HOST__",
    desc="Site admin backend: visitor and flash statistics.",
    keywords="admin",
    body='''  <section class="hero page-hero">
    <div class="container">
      <h1>Admin</h1>
      <p class="lead">Visitor statistics and flashing records (administrators only).</p>
    </div>
  </section>

  <div class="container admin-wrap">
    <section class="card" id="adminLogin">
      <h2>Admin login</h2>
      <p class="hint">Enter the admin password. When logging in with the initial password you will be asked to set a new one.</p>
      <label for="adminPass">Admin password</label>
      <input type="password" id="adminPass" autocomplete="current-password" placeholder="Password">
      <div class="actions">
        <button class="btn primary" id="loginBtn" type="button">Log in</button>
      </div>
      <div class="notice" id="loginMsg" hidden></div>
    </section>

    <section class="card" id="adminReset" hidden>
      <h2 id="resetTitle">First login: set a new admin password</h2>
      <p class="hint" id="resetHint">The initial password can be used only once. Choose a new password (at least 8 characters); it takes effect immediately.</p>
      <label for="newPass">New password (at least 8 characters)</label>
      <input type="password" id="newPass" autocomplete="new-password" placeholder="New password">
      <label for="newPass2">Confirm new password</label>
      <input type="password" id="newPass2" autocomplete="new-password" placeholder="Repeat new password">
      <div class="actions">
        <button class="btn primary" id="resetBtn" type="button">Save new password</button>
      </div>
      <div class="notice" id="resetMsg" hidden></div>
    </section>

    <section id="adminDash" hidden>
      <div class="card">
        <h2>Overview</h2>
        <div class="stats admin-stats">
          <div class="stat"><b id="stViews">—</b><span>Page views (non-bot)</span></div>
          <div class="stat"><b id="stVisitors">—</b><span>Unique visitors</span></div>
          <div class="stat"><b id="stDownloads">—</b><span>Firmware downloads</span></div>
          <div class="stat"><b id="stFlashClicks">—</b><span>Flash button clicks</span></div>
          <div class="stat"><b id="stFlashOk">—</b><span>Successful flashes</span></div>
          <div class="stat"><b id="stFlashFail">—</b><span>Failed / cancelled</span></div>
        </div>
        <div class="actions">
          <button class="btn secondary" id="refreshBtn" type="button">Refresh</button>
          <button class="btn secondary" id="logoutBtn" type="button">Log out</button>
        </div>
        <div class="notice" id="dashMsg" hidden></div>
      </div>

      <div class="card">
        <h2>Recent flash records</h2>
        <div class="table-wrap">
          <table class="pin-table data-table">
            <thead><tr><th>Time</th><th>Status</th><th>Firmware</th><th>Chip</th><th>Duration</th><th>Error</th><th>Country</th></tr></thead>
            <tbody id="flashRows"><tr><td colspan="7">Loading…</td></tr></tbody>
          </table>
        </div>
      </div>

      <div class="card">
        <h2>Recent visits</h2>
        <div class="table-wrap">
          <table class="pin-table data-table">
            <thead><tr><th>Time</th><th>Event</th><th>Path</th><th>Country / colo</th><th>User agent</th></tr></thead>
            <tbody id="visitRows"><tr><td colspan="5">Loading…</td></tr></tbody>
          </table>
        </div>
      </div>
    </section>
  </div>''',
    jsonld=None,
)

HOME_SCRIPTS = (("assets/site.js", True, False), ("assets/flasher.js", False, True))
FAQ_SCRIPTS = (("assets/site.js", True, False),)
ADMIN_SCRIPTS = (("assets/admin.js", True, False),)

for lang, data in (("zh", {"home": ZH_HOME, "faq": ZH_FAQ, "admin": ZH_ADMIN}),
                   ("en", {"home": EN_HOME, "faq": EN_FAQ, "admin": EN_ADMIN})):
    for page in ("home", "faq", "admin"):
        d = data[page]
        if page == "home":
            scripts = HOME_SCRIPTS
        elif page == "faq":
            scripts = FAQ_SCRIPTS
        else:
            scripts = ADMIN_SCRIPTS
        robots = "noindex, nofollow" if page == "admin" else "index, follow, max-image-preview:large"
        write_page(lang, page, d["body"], d["title"], d["desc"], d["keywords"],
                   d["jsonld"]() if d["jsonld"] else None,
                   scripts=scripts, robots=robots)


def write_sitemap():
    pairs = [("/", "/en/"), ("/faq/", "/en/faq/")]
    out = ['<?xml version="1.0" encoding="UTF-8"?>',
           '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9"',
           '        xmlns:xhtml="http://www.w3.org/1999/xhtml">']
    for zh_path, en_path in pairs:
        for loc, pri in ((zh_path, "1.0" if zh_path == "/" else "0.6"),
                         (en_path, "0.9" if en_path == "/en/" else "0.5")):
            out += [
                "  <url>",
                f"    <loc>{ORIGIN}{loc}</loc>",
                f'    <xhtml:link rel="alternate" hreflang="zh-CN" href="{ORIGIN}{zh_path}"/>',
                f'    <xhtml:link rel="alternate" hreflang="en" href="{ORIGIN}{en_path}"/>',
                f'    <xhtml:link rel="alternate" hreflang="x-default" href="{ORIGIN}{zh_path}"/>',
                "    <changefreq>weekly</changefreq>",
                f"    <priority>{pri}</priority>",
                "  </url>",
            ]
    out.append("</urlset>")
    with open(os.path.join(ROOT, "sitemap.xml"), "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print("wrote sitemap.xml")


def write_robots():
    content = (
        "User-agent: *\n"
        "Allow: /\n"
        "Disallow: /api/\n"
        "Disallow: /admin/\n"
        "Disallow: /en/admin/\n"
        "\n"
        f"Sitemap: {ORIGIN}/sitemap.xml\n"
    )
    with open(os.path.join(ROOT, "robots.txt"), "w", encoding="utf-8") as f:
        f.write(content)
    print("wrote robots.txt")


write_sitemap()
write_robots()
print("done")
