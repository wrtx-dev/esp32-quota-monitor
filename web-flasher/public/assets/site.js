// Shared site behaviour for public pages: firmware metadata and download
// tracking. (Theme switching lives in theme.js; stats live in admin.js.)
(function () {
  var manifest = {
    version: '',
    file: '',
    channel: 'stable',
    sha256: '',
    size: 0,
    chip: 'ESP32-C3',
  };

  function selectedChannel() {
    var el = document.getElementById('fwChannel');
    return el && el.value === 'test' ? 'test' : 'stable';
  }

  function manifestPath(channel) {
    return channel === 'test' ? '/firmware/test/manifest.json' : '/firmware/manifest.json';
  }

  function firmwareBasePath(channel) {
    return channel === 'test' ? '/firmware/test/' : '/firmware/';
  }

  function formatBytes(n) {
    if (!n || !isFinite(n)) return '—';
    if (n >= 1048576) return (n / 1048576).toFixed(2) + ' MB';
    return (n / 1024).toFixed(0) + ' KB';
  }

  function setText(selector, text) {
    var nodes = document.querySelectorAll(selector);
    for (var i = 0; i < nodes.length; i++) nodes[i].textContent = text;
  }

  function fillManifest() {
    var ch = selectedChannel();
    setText('[data-fw="version"]', manifest.version ? 'v' + manifest.version : '—');
    setText('[data-fw="chip"]', manifest.chip || 'ESP32-C3');
    setText('[data-fw="size"]', manifest.size ? formatBytes(manifest.size) : '—');
    var shas = document.querySelectorAll('[data-fw="sha"]');
    for (var i = 0; i < shas.length; i++) {
      shas[i].textContent = manifest.sha256 ? manifest.sha256.slice(0, 16) + '…' : '—';
      if (manifest.sha256) shas[i].title = manifest.sha256;
    }
    var links = document.querySelectorAll('a[data-download]');
    for (var j = 0; j < links.length; j++) {
      if (manifest.file && manifest.version) {
        links[j].href = firmwareBasePath(ch) + manifest.file;
        links[j].removeAttribute('aria-disabled');
      } else {
        links[j].href = '#download';
        links[j].setAttribute('aria-disabled', 'true');
      }
      links[j].setAttribute('download', 'esp32-quota-monitor-v' + (manifest.version || 'latest') + '.bin');
    }
    var mlinks = document.querySelectorAll('[data-manifest-link]');
    for (var k = 0; k < mlinks.length; k++) mlinks[k].href = manifestPath(ch);
    var fb = document.getElementById('flashBtn');
    if (fb) fb.disabled = !(manifest.file && manifest.version);
    var notice = document.getElementById('fwChannelNotice');
    if (notice) {
      var isZh = (document.documentElement.lang || '').toLowerCase().indexOf('zh') === 0;
      notice.textContent = (manifest.file && manifest.version) ? '' :
        (isZh ? '该通道暂未发布固件（测试版需先同步构建产物）。' : 'No firmware published for this channel yet.');
    }
  }

  function trackDownload(e) {
    if (!manifest.file || !manifest.version) {
      if (e) e.preventDefault();
      return;
    }
    var payload = JSON.stringify({
      event: 'download',
      path: firmwareBasePath(selectedChannel()) + manifest.file,
    });
    try {
      if (navigator.sendBeacon) {
        navigator.sendBeacon('/api/event', new Blob([payload], { type: 'application/json' }));
        return;
      }
      fetch('/api/event', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: payload,
        keepalive: true,
      }).catch(function () {});
    } catch (e) {
      /* statistics are optional */
    }
  }

  var manifestSeq = 0;
  function loadManifest() {
    var ch = selectedChannel();
    var seq = ++manifestSeq;
    var empty = { version: '', file: '', channel: ch, sha256: '', size: 0, chip: 'ESP32-C3' };
    return fetch(manifestPath(ch), { cache: 'no-store' })
      .then(function (r) {
        return r.ok ? r.json() : null;
      })
      .then(function (data) {
        if (seq !== manifestSeq) return;
        if (data && typeof data === 'object') {
          manifest = empty;
          for (var k in data) if (Object.prototype.hasOwnProperty.call(data, k)) manifest[k] = data[k];
          manifest.channel = ch;
        } else {
          manifest = empty;
        }
        window.c3Manifest = manifest;
        fillManifest();
      })
      .catch(function () {
        if (seq !== manifestSeq) return;
        manifest = empty;
        window.c3Manifest = manifest;
        fillManifest();
      });
  }

  function init() {
    loadManifest();
    var links = document.querySelectorAll('a[data-download]');
    for (var i = 0; i < links.length; i++) {
      links[i].addEventListener('click', trackDownload);
    }
    var ch = document.getElementById('fwChannel');
    if (ch) ch.addEventListener('change', loadManifest);
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init);
  else init();
})();
