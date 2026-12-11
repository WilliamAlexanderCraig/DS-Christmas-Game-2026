/* Boot the player with a ROM.
 *
 * The player has its own loader: ?rom=<url> fetches the file and starts it —
 * no file-input poking and no guessing whether it worked. This file only makes
 * sure that parameter exists, defaulting to the gift game.
 *
 * Why it is this small: an earlier version injected the ROM into the hidden
 * file input and then polled a 2D canvas to confirm it had worked. The player
 * renders through WebGPU, so getContext('2d') returns null, the check could
 * never pass, and the poll re-injected the ROM every ~3 s — the game restarted
 * in an endless loop. One code path, owned by the player, avoids all of that.
 */
(() => {
  const params = new URLSearchParams(location.search);
  if (params.get('rom')) return;              /* player's loader handles it */

  params.set('rom', '../fieldtest.nds');      /* default build: the one being worked on */
  location.replace(location.pathname + '?' + params.toString());
})();
