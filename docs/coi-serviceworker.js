/* Minimal cross-origin-isolation shim for static hosts (GitHub Pages).
 *
 * EmulatorJS' DS cores are threaded and need SharedArrayBuffer, which browsers
 * only expose on cross-origin-isolated pages. GitHub Pages cannot send headers,
 * so this worker re-serves *same-origin* responses with COOP/COEP added.
 *
 * Cross-origin requests are never touched: a no-cors response is opaque, its
 * body is null, and rebuilding it as a Response throws. Doing that to the
 * EmulatorJS CDN script is what broke the first version of this file.
 */
if (typeof window === 'undefined') {
  self.addEventListener('install', () => self.skipWaiting());
  self.addEventListener('activate', (e) => e.waitUntil(self.clients.claim()));

  const withHeaders = (res) => {
    if (!res || res.type === 'opaque' || res.type === 'opaqueredirect') return res;
    const headers = new Headers(res.headers);
    headers.set('Cross-Origin-Opener-Policy', 'same-origin');
    headers.set('Cross-Origin-Embedder-Policy', 'credentialless');
    headers.set('Cross-Origin-Resource-Policy', 'cross-origin');
    try {
      return new Response(res.body, {
        status: res.status,
        statusText: res.statusText,
        headers,
      });
    } catch (err) {
      return res;                       // never turn a good response into a broken one
    }
  };

  self.addEventListener('fetch', (event) => {
    const req = event.request;
    if (req.method !== 'GET') return;

    let url;
    try {
      url = new URL(req.url);
    } catch (e) {
      return;
    }
    if (url.origin !== self.location.origin) return;   // CDN, fonts, anything cross-origin
    if (url.pathname.endsWith('/coi-serviceworker.js')) return;

    event.respondWith(
      fetch(req).then(withHeaders).catch(() => fetch(req))
    );
  });
} else {
  (async () => {
    if (window.crossOriginIsolated) return;            // already isolated
    if (!window.isSecureContext) return;               // service workers need https/localhost
    if (!('serviceWorker' in navigator)) return;

    const script = document.currentScript;
    if (!script) return;
    const swUrl = new URL(script.src, location.href);

    try {
      await navigator.serviceWorker.register(swUrl, { scope: './' });
      await navigator.serviceWorker.ready;
      if (!navigator.serviceWorker.controller) {
        const key = 'coi-reloaded:' + location.pathname;
        if (!sessionStorage.getItem(key)) {
          sessionStorage.setItem(key, '1');
          location.reload();
        }
      }
    } catch (err) {
      console.warn('[coi] service worker registration failed', err);
    }
  })();
}
