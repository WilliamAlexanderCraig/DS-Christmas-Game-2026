/* Minimal cross-origin-isolation shim for static hosts.
 *
 * GitHub Pages cannot send response headers, but EmulatorJS' threaded WASM
 * cores need SharedArrayBuffer, which browsers only expose on
 * cross-origin-isolated pages. This service worker re-serves same-origin
 * responses with COOP/COEP added, then the page reloads once.
 * (Same trick as gzuidhof/coi-serviceworker, trimmed to what we need.)
 */
if (typeof window === 'undefined') {
  self.addEventListener('install', () => self.skipWaiting());
  self.addEventListener('activate', (e) => e.waitUntil(self.clients.claim()));

  self.addEventListener('fetch', (event) => {
    const req = event.request;
    if (req.cache === 'only-if-cached' && req.mode !== 'same-origin') return;

    event.respondWith(
      fetch(req)
        .then((res) => {
          const headers = new Headers(res.headers);
          headers.set('Cross-Origin-Opener-Policy', 'same-origin');
          headers.set('Cross-Origin-Embedder-Policy', 'credentialless');
          headers.set('Cross-Origin-Resource-Policy', 'cross-origin');
          return new Response(res.body, {
            status: res.status,
            statusText: res.statusText,
            headers,
          });
        })
        .catch((err) => {
          console.warn('[coi] fetch failed', err);
        })
    );
  });
} else {
  (async () => {
    if (window.crossOriginIsolated) return;              // already good
    if (!window.isSecureContext) return;                  // SW needs https/localhost
    const script = document.currentScript;
    if (!script || !('serviceWorker' in navigator)) return;

    const swUrl = new URL(script.src, window.location.href);
    const scope = new URL('./', swUrl);

    const reg = await navigator.serviceWorker.register(swUrl, { scope: scope.pathname });
    await navigator.serviceWorker.ready;
    if (!navigator.serviceWorker.controller) {
      // first install: reload so the worker can serve this page
      const key = 'coi-reloaded-' + location.pathname;
      if (!sessionStorage.getItem(key)) {
        sessionStorage.setItem(key, '1');
        location.reload();
      }
    }
  })();
}
