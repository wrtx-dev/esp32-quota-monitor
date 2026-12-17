// Applies the saved colour theme (auto / light / dark) before first paint and
// wires up the header theme toggle button. Loaded synchronously in <head>.
(function () {
  var KEY = 'c3-theme';
  var MODES = ['auto', 'light', 'dark'];

  function stored() {
    try {
      var v = localStorage.getItem(KEY);
      return MODES.indexOf(v) >= 0 ? v : 'auto';
    } catch (e) {
      return 'auto';
    }
  }

  function apply(mode) {
    var root = document.documentElement;
    if (mode === 'light' || mode === 'dark') root.setAttribute('data-theme', mode);
    else root.removeAttribute('data-theme');
    root.style.colorScheme = mode === 'auto' ? 'light dark' : mode;
  }

  apply(stored());

  function labelFor(btn, mode) {
    return btn.getAttribute('data-label-' + mode) || mode;
  }

  function updateButtons() {
    var mode = stored();
    var btns = document.querySelectorAll('[data-theme-toggle]');
    for (var i = 0; i < btns.length; i++) {
      var b = btns[i];
      b.textContent = labelFor(b, mode);
      b.setAttribute('data-mode', mode);
      b.setAttribute('title', labelFor(b, mode));
    }
  }

  window.c3Theme = {
    get: stored,
    set: function (mode) {
      if (MODES.indexOf(mode) < 0) mode = 'auto';
      try {
        localStorage.setItem(KEY, mode);
      } catch (e) {
        /* storage may be unavailable in private mode */
      }
      apply(mode);
      updateButtons();
    },
    cycle: function () {
      var cur = stored();
      var next = MODES[(MODES.indexOf(cur) + 1) % MODES.length];
      this.set(next);
    },
  };

  function bind() {
    var btns = document.querySelectorAll('[data-theme-toggle]');
    for (var i = 0; i < btns.length; i++) {
      btns[i].addEventListener('click', function () {
        window.c3Theme.cycle();
      });
    }
    updateButtons();
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', bind);
  else bind();
})();
