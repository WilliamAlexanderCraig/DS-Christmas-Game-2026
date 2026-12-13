/* Controls helper for the vendored melonDS player.
 *
 * The player ships its own key-binding editor (click a button name, press the
 * key you want, it persists in localStorage) but it lives behind "Advanced
 * options", which nobody finds. This adds a visible Controls button, opens the
 * panel, and highlights the binding list.
 *
 * Also honours ?controls=1 so a link can drop straight into the editor.
 */
(() => {
  if (new URLSearchParams(location.search).get('embed') === '1') return;   /* the duo page has its own controls */
  const PANEL = '#bindingsPanel';
  const ADV_TOGGLE = '#advancedToggleBtn';
  const ADV_CONTENT = '#advancedContent';

  const ready = (fn) => {
    const tick = () => {
      if (document.querySelector(ADV_TOGGLE)) fn();
      else setTimeout(tick, 150);
    };
    tick();
  };

  function openBindings() {
    const content = document.querySelector(ADV_CONTENT);
    const toggle = document.querySelector(ADV_TOGGLE);
    if (content && content.hidden && toggle) toggle.click();
    const panel = document.querySelector(PANEL);
    if (!panel) return;
    panel.scrollIntoView({ behavior: 'smooth', block: 'center' });
    panel.classList.add('hermes-flash');
    setTimeout(() => panel.classList.remove('hermes-flash'), 1800);
  }

  ready(() => {
    /* button */
    const btn = document.createElement('button');
    btn.id = 'hermesControlsBtn';
    btn.type = 'button';
    btn.textContent = '⌨ Controls';
    btn.title = 'Choose which keys drive the DS buttons';
    Object.assign(btn.style, {
      position: 'fixed', left: '16px', bottom: '16px', zIndex: 9999,
      padding: '9px 14px', borderRadius: '999px', cursor: 'pointer',
      border: '1px solid #2f81f7', background: '#1f6feb', color: '#fff',
      font: '600 13px system-ui, sans-serif', boxShadow: '0 4px 14px rgba(0,0,0,.35)',
    });
    btn.addEventListener('click', openBindings);
    document.body.appendChild(btn);

    /* highlight style for the binding list */
    const style = document.createElement('style');
    style.textContent = `
      .hermes-flash { outline: 2px solid #2f81f7 !important; outline-offset: 6px;
                      border-radius: 8px; transition: outline-color .3s; }
      #bindingsPanel { scroll-margin: 40px; }
    `;
    document.head.appendChild(style);

    if (new URLSearchParams(location.search).get('controls')) {
      setTimeout(openBindings, 600);
    }
  });
})();
