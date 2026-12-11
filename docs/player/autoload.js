/* Preload the game ROM into the vendored melonDS player.
 *
 * Same-origin fetch (no CORS dance): grab ../christmas.nds, wrap it in a File
 * and hand it to the player's hidden <input id="romInput">, exactly like a user
 * picking it from the file dialog.
 *
 * The player boots its wasm core asynchronously and only then attaches the
 * change listener, so we wait for the input to be enabled, inject, and then
 * verify the canvas actually got pixels — retrying a few times if not.
 *
 * If anything fails, the player is left on its normal "choose ROM" screen.
 */
(async () => {
  /* which build to boot: ?rom=<file> (filename only, no paths), default the game */
  const ALLOWED = ['christmas.nds', 'fieldtest.nds', 'platformer_chase.nds', 'platformer_side.nds', 'shapes3d.nds'];
  const wanted = new URLSearchParams(location.search).get('rom');
  const ROM_NAME = ALLOWED.includes(wanted) ? wanted : 'christmas.nds';
  const ROM_URL = new URL('../' + ROM_NAME, location.href).href;
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

  const input = () => document.getElementById('romInput');
  const canvas = () => document.querySelector('canvas');

  /* does the canvas have anything but black/near-black in it? */
  function canvasHasPicture() {
    const c = canvas();
    if (!c || !c.width || !c.height) return false;
    try {
      const ctx = c.getContext('2d');
      if (!ctx) return false;
      const d = ctx.getImageData(0, 0, c.width, c.height).data;
      let lit = 0;
      for (let i = 0; i < d.length; i += 4 * 211) {
        if (d[i] + d[i + 1] + d[i + 2] > 60) lit++;
        if (lit > 12) return true;
      }
      return false;
    } catch (e) {
      return false;      // tainted / wrong context type: just assume not ready
    }
  }

  let blob = null;
  try {
    const res = await fetch(ROM_URL, { cache: 'no-store' });
    if (!res.ok) throw new Error('HTTP ' + res.status);
    blob = await res.blob();
  } catch (err) {
    console.warn('[autoload] ROM fetch failed:', err);
    const s = document.getElementById('statusText');
    if (s) s.textContent = 'Pick a ROM to start';
    return;
  }

  function inject() {
    const el = input();
    if (!el) return false;
    const file = new File([blob], ROM_NAME, { type: 'application/octet-stream' });
    const dt = new DataTransfer();
    dt.items.add(file);
    el.files = dt.files;
    el.dispatchEvent(new Event('change', { bubbles: true }));
    return true;
  }

  /* wait for the core to finish booting (the player disables the input until then) */
  for (let i = 0; i < 80; i++) {
    const el = input();
    if (el && !el.disabled) break;
    await sleep(150);
  }

  for (let attempt = 0; attempt < 10; attempt++) {
    if (canvasHasPicture()) {
      const s = document.getElementById('statusText');
      if (s) s.textContent = ROM_NAME + ' loaded';
      return;
    }
    inject();
    for (let i = 0; i < 12; i++) {
      await sleep(250);
      if (canvasHasPicture()) {
        const s = document.getElementById('statusText');
        if (s) s.textContent = ROM_NAME + ' loaded';
        return;
      }
    }
  }

  const s = document.getElementById('statusText');
  if (s) s.textContent = 'Ready — pick a ROM if the game does not start';
})();
