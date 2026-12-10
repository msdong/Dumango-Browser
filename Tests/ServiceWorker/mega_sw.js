const P2 = __P2__;
const enc = new TextEncoder();
const INSTANCE = Math.random().toString(36).slice(2) + '@' + Date.now();
self.addEventListener('install', e => { self.skipWaiting(); });
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('message', e => {
  const d = e.data || {};
  const reply = r => { if (e.ports && e.ports[0]) e.ports[0].postMessage(r); };
  if (d.cmd === 'sourcereply') {
    e.waitUntil(new Promise(r => setTimeout(r, 100)).then(() => e.source.postMessage('reply:' + e.source.type)));
    return;
  }
  (async () => {
    try {
      if (d.cmd === 'clients') return reply((await clients.matchAll({ includeUncontrolled: true, type: 'all' })).map(c => c.url));
      if (d.cmd === 'ping') return reply('pong');
      if (d.cmd === 'instance') return reply(INSTANCE);
      if (d.cmd === 'unreg') return reply(String(await self.registration.unregister()));
      if (d.cmd === 'swupdate') { try { await self.registration.update(); return reply('ok'); } catch (x) { return reply(x.name); } }
      if (d.cmd === 'broadcast') { const cs = await clients.matchAll({ type: 'window' }); cs.forEach(c => c.postMessage('bc:' + c.url)); return reply(cs.length); }
      if (d.cmd === 'vary') {
        const c = await caches.open('vary');
        await c.put(new Request('/vary-test', { headers: { 'X-A': '1', 'X-B': 'userA' } }), new Response('userA-data', { headers: { 'Vary': 'X-A, X-B' } }));
        const m = await c.match(new Request('/vary-test', { headers: { 'X-A': '1', 'X-B': 'userB' } }));
        return reply(m ? 'MATCHED:' + await m.text() : 'no-match');
      }
      if (d.cmd === 'source') return reply(String(e.source && e.source.url));
      if (d.cmd === 'msginfo') return reply([e.constructor.name, e instanceof ExtendableMessageEvent, e.origin, e.source && e.source.type, e.source && e.source.frameType, typeof e.waitUntil, e.ports.length, Object.isFrozen(e.ports), e.ports === e.ports, e.lastEventId]);
      if (d.cmd === 'winclient') { const s = e.source; return reply([s.constructor.name, s instanceof WindowClient, s instanceof Client, s.visibilityState, typeof s.focused, Array.isArray(s.ancestorOrigins), Object.isFrozen(s.ancestorOrigins), s.ancestorOrigins === s.ancestorOrigins, s.ancestorOrigins.length, s.frameType, s.ancestorOrigins[0]]); }
      if (d.cmd === 'badinit') { const r = []; for (let i = 0; i < 50; i++) { try { new ExtendableMessageEvent('x', { ports: [], source: self }); r.push('created'); } catch (x) { r.push(x.name); } } return reply([...new Set(r)]); }
      if (d.cmd === 'winfocus') return reply(await e.source.focus().then(() => 'focused', x => x.name));
      if (d.cmd === 'winnavigate') return reply(await e.source.navigate(d.url).then(c => c ? [c.constructor.name, c.url, c.frameType, c.id === e.source.id] : null, x => x.name));
      if (d.cmd === 'importLate') { try { importScripts('late.js'); return reply('no-error'); } catch (x) { return reply(x.name); } }
      if (d.cmd === 'cachefill') {
        const c = await caches.open('swfill');
        const t0 = Date.now();
        for (let i = 0; i < d.n; i++) await c.put('/fill/' + i, new Response('v' + i));
        return reply(Date.now() - t0);
      }
      if (d.cmd === 'fetchcross') {
        try { const r = await fetch(`http://127.0.0.1:${P2}/plain.txt`, { mode: 'no-cors' }); return reply(r.type + ':' + (await r.text()).length); } catch (x) { return reply('err ' + x); }
      }
      reply('unknown');
    } catch (x) { reply('error ' + x); }
  })();
});
self.addEventListener('fetch', e => {
  const u = new URL(e.request.url);
  const m = u.searchParams.get('sw');
  if (!m) return;
  switch (m) {
    case 'echo': return e.respondWith(new Response('from-sw'));
    case 'info': return e.respondWith(new Response(JSON.stringify({ mode: e.request.mode, dest: e.request.destination, redirect: e.request.redirect, cid: e.clientId, rcid: e.resultingClientId, method: e.request.method, cred: e.request.credentials })));
    case 'body': return e.respondWith(e.request.text().then(t => new Response('body:' + t.length)));
    case 'pass': return e.respondWith(fetch(e.request));
    case 'opaque': return e.respondWith(fetch(`http://127.0.0.1:${P2}/plain.txt`, { mode: 'no-cors' }));
    case 'opaqueimg': return e.respondWith(fetch(`http://127.0.0.1:${P2}/img.png`, { mode: 'no-cors' }));
    case 'opaquejs': return e.respondWith(fetch(`http://127.0.0.1:${P2}/err.js`, { mode: 'no-cors' }));
    case 'corsresp': return e.respondWith(fetch(`http://127.0.0.1:${P2}/cors.txt`));
    case 'opaqueredirect': return e.respondWith(fetch('/r302?to=/t/x/target.txt', { redirect: 'manual' }));
    case 'redirect': return e.respondWith(Response.redirect(new URL('/t/x/target.txt', u).href, 302));
    case 'redirectcross': return e.respondWith(Response.redirect(`http://127.0.0.1:${P2}/plain.txt`, 302));
    case 'throw': throw new Error('boom');
    case 'reject': return e.respondWith(Promise.reject(new Error('nope')));
    case 'notresponse': return e.respondWith(Promise.resolve({ fake: 1 }));
    case 'hang': return e.respondWith(new Promise(() => {}));
    case 'stream': return e.respondWith(new Response(new ReadableStream({ start(c) { let i = 0; const t = setInterval(() => { c.enqueue(enc.encode('chunk' + i + ';')); if (++i == 5) { clearInterval(t); c.close(); } }, 50); } })));
    case 'streamopen': return e.respondWith(new Response(new ReadableStream({ start(c) { c.enqueue(enc.encode('first;')); } })));
    case 'streamerror': return e.respondWith(new Response(new ReadableStream({ start(c) { c.enqueue(enc.encode('a;')); setTimeout(() => c.error(new Error('x')), 50); } })));
    case 'ssepass': return e.respondWith(fetch('/sse'));
    case 'big': return e.respondWith(new Response(new Uint8Array(64 * 1024 * 1024)));
    case 'double': { e.respondWith(new Response('one')); try { e.respondWith(new Response('two')); } catch (x) {} return; }
    case 'late': setTimeout(() => { try { e.respondWith(new Response('late')); } catch (x) {} }, 10); return;
    case 'setcookie': return e.respondWith(new Response('x', { headers: { 'Set-Cookie': 'swcookie=1; Path=/' } }));
    case 'cache': return e.respondWith(caches.match(e.request, { ignoreSearch: true }).then(r => r || new Response('miss')));
    case 'preload': return e.respondWith((async () => (await e.preloadResponse) || fetch(e.request))());
    case 'usedbody': return e.respondWith((async () => { const r = new Response('used'); await r.text(); return r; })());
    case 'error': return e.respondWith(Response.error());
    case 'busy': { const end = Date.now() + 1e12; while (Date.now() < end) {} return; }
  }
});
