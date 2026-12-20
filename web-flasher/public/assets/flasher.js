// Browser-side ESP32-C3 online flasher (flash page only).
// Uses the Web Serial API (Chrome / Edge / latest Firefox) via the vendored esptool-js build.

import { ESPLoader, Transport } from '/vendor/esptool-js.js';
import { buildProvisionBlob } from '/assets/provision.js';

const LANG = (document.documentElement.lang || 'zh').toLowerCase().startsWith('zh') ? 'zh' : 'en';

const T = {
  zh: {
    fetch: '正在获取固件…',
    verify: '正在校验固件 SHA-256…',
    verifyOk: '固件校验通过。',
    verifyFail: '固件校验失败（SHA-256 不匹配），已中止烧录。',
    selectPort: '请在弹出的串口列表中选择设备（ESP32-C3 原生 USB 串口）…',
    connect: '正在连接芯片…（如失败请按住 BOOT 键后重试）',
    connected: '已连接：',
    flashing: '正在写入固件，请勿断开 USB 数据线…',
    success: '烧录完成，设备已自动重启。',
    failed: '烧录失败：',
    cancelled: '已取消烧录。',
    noSerial: '当前浏览器不支持 Web Serial，请使用最新版桌面 Chrome、Edge 或 Firefox，或下载固件到本地烧录。',
    size: '固件大小：',
    ready: '准备就绪：点击「连接设备并开始烧录」，在弹窗中选择串口。',
    cfgApplied: '已生成本地烧录配置，将随固件写入设备',
    cfgTooBig: '配置数据过大，无法写入 provision 分区。',
    cfgEmpty: '未填写烧录配置，烧录后使用默认设置（设备将进入配网模式）。',
    cfgNoWifi: '提示：未填写 WiFi，烧录后设备会开启 OpenCode-Mon-XXX 配网热点（随机后缀见 OLED）。',
    resetting: '正在复位设备（ESP32-C3 原生 USB 串口使用 USB-JTAG 复位序列）…',
    resetFail: '自动复位失败，请手动拔插 USB 或按一下 RESET 键。',
    dispMeterRequired: '显示内容里至少保留一个 OpenCode 窗口（5 小时 / 每周 / 每月）。',
    oledInvalid: 'OLED 参数无效：地址需在 0x08–0x77，引脚可用 GPIO2–8、GPIO20–21，且 SDA ≠ SCL。',
    faceRequired: '待机表情至少选择一种。',
    noFirmware: '所选通道暂无可刷写固件，请切换通道后重试。',
    noProvisionInfo: '固件 manifest 缺少有效的 provision 分区信息。',
  },
  en: {
    fetch: 'Fetching firmware…',
    verify: 'Verifying firmware SHA-256…',
    verifyOk: 'Firmware checksum verified.',
    verifyFail: 'Firmware checksum mismatch (SHA-256); flashing aborted.',
    selectPort: 'Select the device in the serial port picker (ESP32-C3 native USB serial)…',
    connect: 'Connecting to the chip… (hold BOOT and retry if it fails)',
    connected: 'Connected: ',
    flashing: 'Writing firmware — do not unplug the USB cable…',
    success: 'Flash complete. The device restarts automatically.',
    failed: 'Flash failed: ',
    cancelled: 'Flashing cancelled.',
    noSerial: 'This browser does not support Web Serial. Use the latest desktop Chrome, Edge or Firefox, or download the firmware and flash it locally.',
    size: 'Firmware size: ',
    ready: 'Ready: click "Connect & flash" and pick the serial port in the dialog.',
    cfgApplied: 'Local provisioning config prepared (written to the device with the firmware)',
    cfgTooBig: 'Provisioning config is too large for the provision partition.',
    cfgEmpty: 'No provisioning config filled in — the device boots with defaults (setup hotspot).',
    cfgNoWifi: 'Note: no WiFi configured — the device will open the OpenCode-Mon-XXX setup hotspot (random suffix shown on OLED) after flashing.',
    resetting: 'Resetting the device (USB-JTAG reset sequence for the ESP32-C3 native USB port)…',
    resetFail: 'Automatic reset failed — unplug/replug USB or press the RESET button.',
    dispMeterRequired: 'Keep at least one OpenCode window (5-hour / weekly / monthly) enabled.',
    oledInvalid: 'Invalid OLED settings: address 0x08–0x77, pins GPIO2–8 or GPIO20–21, and SDA ≠ SCL.',
    faceRequired: 'Keep at least one standby expression enabled.',
    noFirmware: 'No firmware is available for the selected channel. Try another channel.',
    noProvisionInfo: 'The firmware manifest has no valid provision partition info.',
  },
};

const $ = (id) => document.getElementById(id);
const t = T[LANG];

let manifest = {
  version: '',
  file: '',
  channel: 'stable',
  sha256: '',
  flash_address: 0,
  flash_mode: 'dio',
  flash_freq: '80m',
  flash_size: '4MB',
};

let busy = false;

function logLine(msg) {
  const el = $('flashLog');
  if (!el) return;
  const clean = String(msg).replace(/\u001b\[[0-9;]*m/g, '').trimEnd();
  if (!clean) return;
  const time = new Date().toLocaleTimeString([], { hour12: false });
  el.textContent += `[${time}] ${clean}\n`;
  el.scrollTop = el.scrollHeight;
}

function setStatus(text, kind) {
  const el = $('flashStatus');
  if (!el) return;
  el.textContent = text;
  el.className = 'notice' + (kind ? ' ' + kind : '');
}

function setProgress(pct) {
  const p = Math.max(0, Math.min(100, Math.round(pct)));
  const bar = $('flashProgress');
  const label = $('flashPercent');
  if (bar) bar.style.width = p + '%';
  if (label) label.textContent = p + '%';
}

async function postJson(url, data, beacon) {
  const body = JSON.stringify(data);
  if (beacon && navigator.sendBeacon) {
    try {
      navigator.sendBeacon(url, new Blob([body], { type: 'application/json' }));
      return null;
    } catch {
      /* fall through to fetch */
    }
  }
  const res = await fetch(url, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body,
    keepalive: !!beacon,
  });
  if (!res.ok) return null;
  try {
    return await res.json();
  } catch {
    return null;
  }
}

function formatBytes(n) {
  if (!Number.isFinite(n)) return '—';
  if (n >= 1048576) return (n / 1048576).toFixed(2) + ' MB';
  return (n / 1024).toFixed(0) + ' KB';
}

async function sha256Hex(bytes) {
  const digest = await crypto.subtle.digest('SHA-256', bytes);
  return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

function selectedChannel() {
  const el = $('fwChannel');
  return el && el.value === 'test' ? 'test' : 'stable';
}

function manifestPath(channel) {
  return channel === 'test' ? '/firmware/test/manifest.json' : '/firmware/manifest.json';
}

function firmwareBasePath(channel) {
  return channel === 'test' ? '/firmware/test/' : '/firmware/';
}

let manifestSeq = 0;

async function loadManifest() {
  const seq = ++manifestSeq;
  const channel = selectedChannel();
  const empty = {
    version: '', file: '', channel, sha256: '', size: 0,
    flash_address: 0, flash_mode: 'dio', flash_freq: '80m', flash_size: '4MB',
    provision_offset: 0, provision_size: 0,
  };
  try {
    const res = await fetch(manifestPath(channel), { cache: 'no-store' });
    if (seq !== manifestSeq) return;
    if (res.ok) {
      const data = await res.json();
      if (seq !== manifestSeq) return;
      manifest = { ...empty, ...data, channel };
    } else {
      manifest = empty;
    }
  } catch {
    if (seq !== manifestSeq) return;
    manifest = empty;
  }
}

const fwChannelEl = $('fwChannel');
if (fwChannelEl) fwChannelEl.addEventListener('change', () => { loadManifest(); });

function numValue(id) {
  const el = $(id);
  if (!el) return null;
  const raw = String(el.value).trim();
  if (!raw) return null;
  const n = Number(raw);
  return Number.isFinite(n) ? n : null;
}

function addCfgAccountRow() {
  const box = $('cfgAccList');
  if (!box) return;
  if (box.querySelectorAll('.accRow').length >= 6) {
    logLine(LANG === 'zh' ? '最多 6 个账号' : 'Up to 6 accounts');
    return;
  }
  const row = document.createElement('div');
  row.className = 'accRow';
  row.innerHTML =
    '<div class="cfg-grid">' +
      '<div><label>' + (LANG === 'zh' ? '类型' : 'Type') + '</label>' +
        '<select class="aType">' +
          '<option value="opencode">OpenCode Go</option>' +
          '<option value="deepseek">DeepSeek</option>' +
        '</select></div>' +
      '<div><label>' + (LANG === 'zh' ? '显示名称（可选）' : 'Name (optional)') + '</label>' +
        '<input type="text" class="aName" maxlength="23" placeholder="' +
        (LANG === 'zh' ? '英文/数字' : 'ASCII') + '" autocomplete="off"></div>' +
    '</div>' +
    '<div class="cfg-grid">' +
      '<div><label>API Key</label>' +
        '<input type="password" class="aKey" maxlength="159" placeholder="' +
        (LANG === 'zh' ? 'oc_sk_... / sk-...' : 'oc_sk_... / sk-...') + '" autocomplete="off"></div>' +
    '</div>' +
    '<div class="actions"><button type="button" class="btn secondary small removeRow">' +
      (LANG === 'zh' ? '删除此账号' : 'Remove') + '</button></div>';
  row.querySelector('.removeRow').addEventListener('click', function () { row.remove(); });
  box.appendChild(row);
}

function collectProvisionConfig() {
  const cfg = {};

  const ssid = ($('cfgSsid') ? $('cfgSsid').value : '').trim();
  const pass = $('cfgPass') ? $('cfgPass').value : '';
  if (ssid) cfg.wifi = { ssid: ssid, pass: pass };

  const lang = $('cfgLang') ? $('cfgLang').value : '';
  if (lang) cfg.lang = lang;

  const refresh = numValue('cfgRefresh');
  if (refresh !== null) cfg.refresh = refresh;
  const rotate = numValue('cfgRotate');
  if (rotate !== null) cfg.rotate = rotate;

  const ledMode = $('cfgLedMode') ? $('cfgLedMode').value : '';
  const ledBright = numValue('cfgLedBright');
  if (ledMode || ledBright !== null) {
    cfg.led = {};
    if (ledMode) cfg.led.mode = ledMode;
    if (ledBright !== null) cfg.led.brightness = ledBright;
  }

  const screen = {};
  const contrast = numValue('cfgContrast');
  if (contrast !== null) screen.contrast = contrast;
  const clock = numValue('cfgClock');
  if (clock !== null) screen.clock = clock;
  const screenMode = $('cfgScreenMode') ? $('cfgScreenMode').value : '';
  if (screenMode) screen.mode = screenMode;
  const standby = $('cfgStandby') ? $('cfgStandby').value : '';
  if (standby) screen.standby = standby;
  const off = numValue('cfgOff');
  if (off !== null) screen.off = off;
  const tz = numValue('cfgTz');
  if (tz !== null) screen.tz = tz;
  if ($('cfgFlip') && $('cfgFlip').checked) screen.flip = true;
  if (Object.keys(screen).length) cfg.screen = screen;

  // Optional OLED address / I2C pins (blank = firmware defaults 0x3C / GPIO4 / GPIO5).
  const oledRaw = {
    addr: $('cfgOledAddr') ? $('cfgOledAddr').value.trim() : '',
    sda: $('cfgOledSda') ? $('cfgOledSda').value.trim() : '',
    scl: $('cfgOledScl') ? $('cfgOledScl').value.trim() : '',
  };
  if (oledRaw.addr || oledRaw.sda || oledRaw.scl) {
    const oled = {};
    let addr = 0x3c;
    let sda = 4;
    let scl = 5;
    if (oledRaw.addr) {
      addr = /^0x/i.test(oledRaw.addr) ? parseInt(oledRaw.addr, 16) : Number(oledRaw.addr);
      oled.addr = addr;
    }
    if (oledRaw.sda) { sda = Number(oledRaw.sda); oled.sda = sda; }
    if (oledRaw.scl) { scl = Number(oledRaw.scl); oled.scl = scl; }
    const pinOk = (p) => Number.isInteger(p) && ((p >= 2 && p <= 8) || p === 20 || p === 21);
    if (!Number.isInteger(addr) || addr < 0x08 || addr > 0x77 || !pinOk(sda) || !pinOk(scl) || sda === scl) {
      throw new Error(t.oledInvalid);
    }
    cfg.oled = oled;
  }

  // Standby expression picker (all enabled by default; only sent when changed).
  const faceEls = {
    happy: $('cfgFaceHappy'),
    idle: $('cfgFaceIdle'),
    worried: $('cfgFaceWorried'),
    stressed: $('cfgFaceStressed'),
    dizzy: $('cfgFaceDizzy'),
    sleepy: $('cfgFaceSleepy'),
    racing: $('cfgFaceRacing'),
  };
  const face = {};
  let faceChanged = false;
  Object.keys(faceEls).forEach(function (k) {
    const el = faceEls[k];
    const val = el ? !!el.checked : true;
    face[k] = val;
    if (!val) faceChanged = true;
  });
  if (!(face.happy || face.idle || face.worried || face.stressed || face.dizzy || face.sleepy || face.racing)) {
    throw new Error(t.faceRequired);
  }
  if (faceChanged) cfg.face = face;

  const displayEls = {
    overview: $('cfgDispOverview'),
    trend: $('cfgDispTrend'),
    rolling: $('cfgDispRolling'),
    weekly: $('cfgDispWeekly'),
    monthly: $('cfgDispMonthly'),
    ds_breakdown: $('cfgDispDsb'),
  };
  const display = {};
  let displayChanged = false;
  Object.keys(displayEls).forEach(function (k) {
    const el = displayEls[k];
    const val = el ? !!el.checked : true;
    display[k] = val;
    if (!val) displayChanged = true;
  });
  if (!display.rolling && !display.weekly && !display.monthly) {
    throw new Error(t.dispMeterRequired);
  }
  if (displayChanged) cfg.display = display;

  const accounts = [];
  document.querySelectorAll('#cfgAccList .accRow').forEach(function (row) {
    const keyEl = row.querySelector('.aKey');
    const key = keyEl ? keyEl.value.trim() : '';
    if (!key) return;
    const a = { type: row.querySelector('.aType').value === 'deepseek' ? 'deepseek' : 'opencode', key: key };
    const name = row.querySelector('.aName') ? row.querySelector('.aName').value.trim() : '';
    if (name) a.name = name;
    accounts.push(a);
  });
  if (accounts.length) cfg.accounts = accounts;

  return Object.keys(cfg).length ? cfg : null;
}

function clearSensitiveConfig() {
  if ($('cfgPass')) $('cfgPass').value = '';
  document.querySelectorAll('#cfgAccList .aKey').forEach(function (el) { el.value = ''; });
}

async function startFlash() {
  if (busy) return;
  if (!('serial' in navigator)) {
    setStatus(t.noSerial, 'err');
    return;
  }
  let cfgObj = null;
  try {
    cfgObj = collectProvisionConfig();
  } catch (cfgErr) {
    const msg = String((cfgErr && cfgErr.message) || cfgErr);
    setStatus(msg, 'err');
    logLine(msg);
    return;
  }
  const channelNow = selectedChannel();
  if (manifest.channel !== channelNow || !manifest.file || !manifest.version) {
    await loadManifest();
  }
  const mf = manifest;
  if (mf.channel !== channelNow || !mf.file || !mf.version) {
    setStatus(t.noFirmware, 'err');
    return;
  }
  busy = true;
  const btn = $('flashBtn');
  if (btn) btn.disabled = true;
  const logEl = $('flashLog');
  if (logEl) logEl.textContent = '';
  setProgress(0);

  postJson('/api/event', { event: 'flash_click', path: location.pathname }, true).catch(() => {});

  const started = performance.now();
  let sessionId = null;
  let status = 'failed';
  let errorMsg = '';
  let chip = '';
  let transport = null;

  try {
    setStatus(t.selectPort, '');
    logLine(t.selectPort);
    const port = await navigator.serial.requestPort();

    const startedRes = await postJson('/api/flash/start', { firmware: mf.version || '' }).catch(() => null);
    if (startedRes && startedRes.id) sessionId = startedRes.id;

    logLine(t.fetch);
    const fwRes = await fetch(firmwareBasePath(channelNow) + mf.file, { cache: 'no-store' });
    if (!fwRes.ok) throw new Error('Firmware download failed: HTTP ' + fwRes.status);
    const data = new Uint8Array(await fwRes.arrayBuffer());
    logLine(t.size + formatBytes(data.length));

    if (mf.sha256) {
      logLine(t.verify);
      const actual = await sha256Hex(data);
      if (actual !== mf.sha256) throw new Error(t.verifyFail);
      logLine(t.verifyOk);
    }

    // Optional provisioning blob written to the dedicated provision partition.
    let cfgBlob = null;
    let cfgOffset = 0;
    if (cfgObj) {
      cfgBlob = buildProvisionBlob(cfgObj);
      cfgOffset = Number(mf.provision_offset);
      const provSize = Number(mf.provision_size);
      if (!cfgBlob || !Number.isFinite(cfgOffset) || !Number.isFinite(provSize) ||
          cfgOffset < 0x10000 || provSize <= 0) {
        throw new Error(t.noProvisionInfo);
      }
      if (cfgBlob.length > provSize) throw new Error(t.cfgTooBig);
      logLine(t.cfgApplied + ' (' + cfgBlob.length + ' B)');
      if (!(cfgObj.wifi && cfgObj.wifi.ssid)) logLine(t.cfgNoWifi);
    } else {
      logLine(t.cfgEmpty);
    }

    transport = new Transport(port, true);
    const terminal = {
      clean() {},
      writeLine(s) {
        logLine(s);
      },
      write(s) {
        logLine(s);
      },
    };
    const loader = new ESPLoader({
      transport,
      baudrate: 921600,
      terminal,
      debugLogging: false,
    });

    logLine(t.connect);
    chip = String((await loader.main()) || '').slice(0, 64);
    logLine(t.connected + chip);

    // Bake the provisioning blob into the image itself and flash one
    // contiguous file at 0x0 (single-file flashing is the well-tested path).
    let flashData = data;
    if (cfgBlob) {
      const end = cfgOffset + cfgBlob.length;
      if (end > data.length) {
        flashData = new Uint8Array(end);
        flashData.fill(0xff);
        flashData.set(data, 0);
      }
      flashData.set(cfgBlob, cfgOffset);
    }

    logLine(t.flashing);
    await loader.writeFlash({
      fileArray: [{ data: flashData, address: mf.flash_address ?? 0 }],
      flashMode: mf.flash_mode || 'dio',
      flashFreq: mf.flash_freq || '80m',
      flashSize: mf.flash_size || '4MB',
      eraseAll: false,
      compress: true,
      reportProgress: (_fileIndex, written, total) => {
        if (total > 0) setProgress((written / total) * 100);
      },
    });

    // Reset the chip. esptool-js' after("hard_reset") only releases RTS, so on
    // the ESP32-C3 native USB-Serial/JTAG port nothing happens unless RTS is
    // asserted first. This is the same sequence used by Espressif's official
    // esp-web-tools: setRTS(true) -> short delay -> esploader.after().
    try {
      logLine(t.resetting);
      await transport.setRTS(true);
      await new Promise((resolve) => setTimeout(resolve, 150));
      await loader.after('hard_reset');
      await new Promise((resolve) => setTimeout(resolve, 250));
    } catch (resetErr) {
      logLine(t.resetFail + ' ' + String((resetErr && resetErr.message) || resetErr));
    }

    setProgress(100);
    status = 'success';
    clearSensitiveConfig();
    logLine(t.success);
    setStatus(t.success, 'ok');
  } catch (err) {
    errorMsg = String((err && (err.message || err)) || 'unknown').slice(0, 240);
    if (/cancel|no port selected|notfounderror|user aborted|the user aborted|no device selected/i.test(errorMsg)) {
      status = 'cancelled';
      logLine(t.cancelled);
      setStatus(t.cancelled, 'warn');
    } else {
      logLine(t.failed + errorMsg);
      setStatus(t.failed + errorMsg, 'err');
    }
  } finally {
    try {
      if (transport) await transport.disconnect();
    } catch {
      /* ignore */
    }
    try {
      await postJson('/api/flash/finish', {
        id: sessionId,
        status,
        firmware: mf.version || '',
        chip,
        duration_ms: Math.round(performance.now() - started),
        error: status === 'success' ? '' : errorMsg,
      });
    } catch {
      /* logging must not block the UI */
    }
    busy = false;
    if (btn) btn.disabled = false;
  }
}

function initFlasher() {
  if (!$('flashBtn')) return;
  loadManifest();

  const serialNotice = $('serialNotice');
  const supported = 'serial' in navigator;
  if (serialNotice) serialNotice.hidden = supported;

  const btn = $('flashBtn');
  btn.addEventListener('click', (e) => {
    e.preventDefault();
    startFlash();
  });
  const addAcc = $('cfgAddAcc');
  if (addAcc) addAcc.addEventListener('click', addCfgAccountRow);
  if ($('cfgAccList') && !$('cfgAccList').querySelector('.accRow')) addCfgAccountRow();
  setStatus(supported ? t.ready : t.noSerial, supported ? '' : 'warn');
}

if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', initFlasher);
else initFlasher();
