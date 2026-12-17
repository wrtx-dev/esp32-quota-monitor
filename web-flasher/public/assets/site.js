// Shared site behaviour for public pages: firmware metadata and download
// tracking. (Theme switching lives in theme.js; stats live in admin.js.)
(function () {
  var manifest = {
    version: '',
    file: 'esp32-quota-monitor.bin',
    sha256: '',
    size: 0,
    chip: 'ESP32-C3',
  };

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
    setText('[data-fw="version"]', manifest.version ? 'v' + manifest.version : '—');
    setText('[data-fw="chip"]', manifest.chip || 'ESP32-C3');
    setText('[data-fw="size"]', formatBytes(manifest.size));
    var shas = document.querySelectorAll('[data-fw="sha"]');
    for (var i = 0; i < shas.length; i++) {
      shas[i].textContent = manifest.sha256 ? manifest.sha256.slice(0, 16) + '…' : '—';
      if (manifest.sha256) shas[i].title = manifest.sha256;
    }
    var links = document.querySelectorAll('a[data-download]');
    for (var j = 0; j < links.length; j++) {
      links[j].href = '/firmware/' + (manifest.file || 'esp32-quota-monitor.bin');
      links[j].setAttribute('download', 'esp32-quota-monitor-v' + (manifest.version || 'latest') + '.bin');
    }
  }

  function trackDownload() {
    var payload = JSON.stringify({
      event: 'download',
      path: '/firmware/' + (manifest.file || 'esp32-quota-monitor.bin'),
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

  function loadManifest() {
    return fetch('/firmware/manifest.json', { cache: 'no-store' })
      .then(function (r) {
        return r.ok ? r.json() : null;
      })
      .then(function (data) {
        if (data && typeof data === 'object') {
          for (var k in data) if (Object.prototype.hasOwnProperty.call(data, k)) manifest[k] = data[k];
        }
        window.c3Manifest = manifest;
        fillManifest();
      })
      .catch(function () {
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
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init);
  else init();
})();
