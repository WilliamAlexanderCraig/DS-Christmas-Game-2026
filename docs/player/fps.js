/* Frame-rate readout for the vendored melonDS player.
 *
 * The player already measures emulated frames per second (#fpsValue) and speed
 * relative to a real DS (#speedValue), but only inside "Advanced options",
 * which nobody opens. This mirrors those two numbers onto the screen itself.
 *
 *   "60 fps  100%"   emulated frames per second, and speed vs a real DS.
 *
 * Colour: green >= 95% of real-DS speed, amber >= 70%, red below.
 * Click the badge to hide it; the choice is remembered. ?fps=0 starts hidden.
 *
 * Note: this is the EMULATOR's rate. If a game overruns a frame, the DS itself
 * still refreshes at 60, so this stays at 60 while the game updates at 30.
 * fieldtest.nds therefore also prints its own measured game fps ("fps NN" on the
 * bottom line of the bottom screen), which is the number that matters for the
 * polygon-budget tests.
 */
(() => {
  const KEY = 'hermes.fps.hidden';
  const q = new URLSearchParams(location.search).get('fps');
  let hidden = q === '0' ? true : q === '1' ? false : localStorage.getItem(KEY) === '1';

  const ready = (fn) => {
    const tick = () => {
      if (document.querySelector('.stage') && document.getElementById('fpsValue')) fn();
      else setTimeout(tick, 150);
    };
    tick();
  };

  ready(() => {
    const stage = document.querySelector('.stage');
    if (getComputedStyle(stage).position === 'static') stage.style.position = 'relative';

    const style = document.createElement('style');
    style.textContent = `
      #hermesFps { position: absolute; top: 8px; left: 8px; z-index: 20; white-space: nowrap; padding: 3px 8px;
        font: 600 13px/1.3 ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
        color: #3fb950; background: rgba(0,0,0,.62); border: 1px solid rgba(255,255,255,.18);
        border-radius: 6px; cursor: pointer; user-select: none; letter-spacing: .02em; }
      #hermesFps.warn { color: #d29922; } #hermesFps.bad { color: #f85149; }
      #hermesFps.off { opacity: .35; }
    `;
    document.head.appendChild(style);

    const badge = document.createElement('div');
    badge.id = 'hermesFps';
    badge.title = 'Emulated frames per second, and speed relative to a real DS. Click to hide.';
    stage.appendChild(badge);

    /* anchor to the top-left corner of the game canvas (it is centred in .stage) */
    const canvas = document.getElementById('screenCanvas');
    const place = () => {
      if (!canvas) return;
      badge.style.left = (canvas.offsetLeft + 8) + 'px';
      badge.style.top = (canvas.offsetTop + 8) + 'px';
    };
    if (canvas) {
      new ResizeObserver(place).observe(canvas);
      window.addEventListener('resize', place);
      place();
    }

    const fps = document.getElementById('fpsValue');
    const speed = document.getElementById('speedValue');

    const render = () => {
      if (hidden) {
        badge.textContent = 'fps';
        badge.className = 'off';
        return;
      }
      const f = fps.textContent.trim();
      const s = speed ? speed.textContent.trim() : '';
      const pct = parseInt(s, 10);
      badge.textContent = `${f} fps  ${s}`;
      badge.className = isNaN(pct) || pct >= 95 ? '' : pct >= 70 ? 'warn' : 'bad';
    };

    badge.addEventListener('click', () => {
      hidden = !hidden;
      localStorage.setItem(KEY, hidden ? '1' : '0');
      render();
    });

    const obs = new MutationObserver(render);
    obs.observe(fps, { childList: true, characterData: true, subtree: true });
    if (speed) obs.observe(speed, { childList: true, characterData: true, subtree: true });
    render();
  });
})();
