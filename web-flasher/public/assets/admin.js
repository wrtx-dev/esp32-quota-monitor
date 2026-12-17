// Admin backend for the flasher site (login, forced first-login password
// reset, statistics tables). Loaded only on /admin/ pages.
(function () {
  var LANG = (document.documentElement.lang || 'zh').toLowerCase().startsWith('zh') ? 'zh' : 'en';
  var T = {
    zh: {
      badPass: '密码错误，请重试。',
      netErr: '网络错误，请稍后重试。',
      mismatch: '两次输入的新密码不一致。',
      tooShort: '新密码至少需要 8 位。',
      resetOk: '新密码已保存，正在加载数据…',
      setupTitle: '首次初始化管理员密码',
      setupHint: '数据库尚未设置管理员密码。请设置一个密码（至少 8 位），保存后即可进入后台查看统计。',
      loading: '加载中…',
      noData: '暂无记录',
      events: { pageview: '页面访问', download: '固件下载', flash_click: '点击烧录' },
      status: { success: '成功', failed: '失败', cancelled: '已取消', started: '进行中' },
      bot: '爬虫',
      dashErr: '加载数据失败，请重新登录。',
    },
    en: {
      badPass: 'Wrong password, please try again.',
      netErr: 'Network error, please retry later.',
      mismatch: 'The new passwords do not match.',
      tooShort: 'The new password must be at least 8 characters.',
      resetOk: 'New password saved, loading data…',
      setupTitle: 'Set up the admin password',
      setupHint: 'No admin password is configured yet. Choose one (at least 8 characters); after saving you can view the statistics.',
      loading: 'Loading…',
      noData: 'No records yet',
      events: { pageview: 'Page view', download: 'Firmware download', flash_click: 'Flash click' },
      status: { success: 'Success', failed: 'Failed', cancelled: 'Cancelled', started: 'Started' },
      bot: 'bot',
      dashErr: 'Failed to load data, please log in again.',
    },
  };
  var t = T[LANG];
  var $ = function (id) { return document.getElementById(id); };
  var resetMode = 'reset'; // 'reset' (forced change) or 'setup' (fresh database)

  function show(el, text, kind) {
    if (!el) return;
    if (!text) { el.hidden = true; return; }
    el.hidden = false;
    el.textContent = text;
    el.className = 'notice' + (kind ? ' ' + kind : '');
  }

  function esc(s) {
    return String(s == null ? '' : s).replace(/[&<>"']/g, function (c) {
      return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c];
    });
  }

  function fmtTime(ts) {
    if (!ts) return '—';
    try {
      return new Date(ts).toLocaleString([], { hour12: false });
    } catch (e) {
      return String(ts);
    }
  }

  function fmtDuration(ms) {
    if (!Number.isFinite(ms) || ms <= 0) return '—';
    if (ms < 1000) return ms + ' ms';
    var s = ms / 1000;
    if (s < 60) return s.toFixed(1) + ' s';
    return Math.floor(s / 60) + 'm ' + Math.round(s % 60) + 's';
  }

  async function post(url, body) {
    var res = await fetch(url, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body || {}),
    });
    var j = null;
    try { j = await res.json(); } catch (e) { /* ignore */ }
    return { status: res.status, data: j };
  }

  function showLogin(msg) {
    $('adminLogin').hidden = false;
    $('adminReset').hidden = true;
    $('adminDash').hidden = true;
    show($('loginMsg'), msg || '', msg ? 'err' : '');
  }

  function showReset() {
    resetMode = 'reset';
    if ($('resetTitle')) $('resetTitle').textContent = LANG === 'zh' ? '首次登录：请重置管理员密码' : 'First login: set a new admin password';
    if ($('resetHint')) {
      $('resetHint').textContent = LANG === 'zh'
        ? '初始密码只能使用一次。设置新密码（至少 8 位）后立即生效，之后请使用新密码登录。'
        : 'The initial password can be used only once. Choose a new password (at least 8 characters); it takes effect immediately.';
    }
    $('adminLogin').hidden = true;
    $('adminReset').hidden = false;
    $('adminDash').hidden = true;
    $('newPass').value = '';
    $('newPass2').value = '';
  }

  function showSetup() {
    resetMode = 'setup';
    if ($('resetTitle')) $('resetTitle').textContent = t.setupTitle;
    if ($('resetHint')) $('resetHint').textContent = t.setupHint;
    $('adminLogin').hidden = true;
    $('adminReset').hidden = false;
    $('adminDash').hidden = true;
    $('newPass').value = '';
    $('newPass2').value = '';
  }

  function renderRows(tbody, rows) {
    if (!rows.length) {
      tbody.innerHTML = '<tr><td colspan="8">' + esc(t.noData) + '</td></tr>';
      return;
    }
    tbody.innerHTML = rows.map(function (r) { return '<tr>' + r.join('') + '</tr>'; }).join('');
  }

  function renderData(d) {
    $('adminLogin').hidden = true;
    $('adminReset').hidden = true;
    $('adminDash').hidden = false;

    var s = d.stats || {};
    var f = s.flashes || {};
    $('stViews').textContent = Number(s.views || 0).toLocaleString();
    $('stVisitors').textContent = Number(s.visitors || 0).toLocaleString();
    $('stDownloads').textContent = Number(s.downloads || 0).toLocaleString();
    $('stFlashClicks').textContent = Number(s.flash_clicks || 0).toLocaleString();
    $('stFlashOk').textContent = Number(f.success || 0).toLocaleString();
    $('stFlashFail').textContent = (Number(f.failed || 0) + Number(f.cancelled || 0)).toLocaleString();

    var flashRows = (d.flashes || []).map(function (r) {
      var st = r.status || 'failed';
      var cls = st === 'success' ? 'ok' : (st === 'started' ? 'warn' : 'bad');
      return [
        '<td>' + esc(fmtTime(r.ts)) + '</td>',
        '<td><span class="status-pill ' + cls + '">' + esc(t.status[st] || st) + '</span></td>',
        '<td>' + esc(r.firmware || '—') + '</td>',
        '<td>' + esc(r.chip || '—') + '</td>',
        '<td>' + esc(fmtDuration(r.duration_ms)) + '</td>',
        '<td>' + esc(r.error || '') + '</td>',
        '<td>' + esc(r.country || '—') + '</td>',
      ];
    });
    renderRows($('flashRows'), flashRows);

    var visitRows = (d.visits || []).map(function (r) {
      var ev = r.event || 'pageview';
      return [
        '<td>' + esc(fmtTime(r.ts)) + '</td>',
        '<td>' + esc(t.events[ev] || ev) + '</td>',
        '<td>' + esc(r.path || '') + '</td>',
        '<td>' + esc((r.country || '—') + (r.colo ? ' / ' + r.colo : '')) + '</td>',
        '<td class="ua-cell">' + (r.is_bot ? '<span class="status-pill warn">' + esc(t.bot) + '</span> ' : '') + esc(r.ua || '') + '</td>',
      ];
    });
    renderRows($('visitRows'), visitRows);
  }

  async function loadData() {
    try {
      var res = await fetch('/api/admin/data', { cache: 'no-store' });
      var d = await res.json();
      if (res.status === 401) { showLogin(''); return; }
      if (!d.ok) { showLogin(t.dashErr); return; }
      if (d.needs_setup) { showSetup(); return; }
      if (d.must_reset) { showReset(); return; }
      renderData(d);
    } catch (e) {
      showLogin(t.netErr);
    }
  }

  async function doLogin() {
    var pw = $('adminPass').value;
    if (!pw) { show($('loginMsg'), t.badPass, 'err'); return; }
    $('loginBtn').disabled = true;
    try {
      var r = await post('/api/admin/login', { password: pw });
      if (r.status === 200 && r.data && r.data.ok) {
        $('adminPass').value = '';
        show($('loginMsg'), '', '');
        if (r.data.must_reset) showReset();
        else await loadData();
      } else {
        show($('loginMsg'), t.badPass, 'err');
      }
    } catch (e) {
      show($('loginMsg'), t.netErr, 'err');
    }
    $('loginBtn').disabled = false;
  }

  async function doReset() {
    var p1 = $('newPass').value;
    var p2 = $('newPass2').value;
    if (p1.length < 8) { show($('resetMsg'), t.tooShort, 'err'); return; }
    if (p1 !== p2) { show($('resetMsg'), t.mismatch, 'err'); return; }
    $('resetBtn').disabled = true;
    try {
      var url = resetMode === 'setup' ? '/api/admin/setup' : '/api/admin/password';
      var r = await post(url, { new_password: p1 });
      if (r.status === 200 && r.data && r.data.ok) {
        show($('resetMsg'), t.resetOk, 'ok');
        $('newPass').value = '';
        $('newPass2').value = '';
        await loadData();
        show($('resetMsg'), '', '');
      } else if (r.status === 401) {
        showReset();
        show($('loginMsg'), t.dashErr, 'err');
      } else {
        show($('resetMsg'), t.netErr, 'err');
      }
    } catch (e) {
      show($('resetMsg'), t.netErr, 'err');
    }
    $('resetBtn').disabled = false;
  }

  async function doLogout() {
    try { await post('/api/admin/logout', {}); } catch (e) { /* ignore */ }
    showLogin('');
  }

  function init() {
    if (!$('adminLogin')) return;
    $('loginBtn').addEventListener('click', doLogin);
    $('resetBtn').addEventListener('click', doReset);
    $('logoutBtn').addEventListener('click', doLogout);
    $('refreshBtn').addEventListener('click', loadData);
    $('adminPass').addEventListener('keydown', function (e) {
      if (e.key === 'Enter') doLogin();
    });
    $('newPass2').addEventListener('keydown', function (e) {
      if (e.key === 'Enter') doReset();
    });
    loadData();
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init);
  else init();
})();
