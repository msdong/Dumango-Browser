import json, time


def run(b, T, O1, O2, which, Browser):
    g = lambda n: which in ("all", n)

    if g("reg"):
        # Registration security / validation
        T(b, "reg.basic", f"{O1}/t/basic/index.html", "const r = await reg('sw.js'); return [r.scope, !!r.active, await ctrl()];",
          lambda r: isinstance(r, list) and r[1] and r[2])
        T(b, "reg.mime_text_plain_rejected", f"{O1}/plain/index.html", "try { await navigator.serviceWorker.register('sw.js'); return 'accepted'; } catch (e) { return e.name; }", "SecurityError")
        T(b, "reg.scope_above_rejected", f"{O1}/t/scope/index.html", "try { await navigator.serviceWorker.register('sw.js', {scope: '/'}); return 'accepted'; } catch (e) { return e.name; }", "SecurityError")
        T(b, "reg.scope_allowed_header", f"{O1}/allowed/index.html", "try { const r = await navigator.serviceWorker.register('sw.js', {scope: '/allowed-root-test/'}); const s = r.scope; await r.unregister(); return s; } catch (e) { return e.name; }",
          lambda r: str(r).endswith("/allowed-root-test/"))
        T(b, "reg.cross_origin_script_rejected", f"{O1}/t/xo/index.html", f"try {{ await navigator.serviceWorker.register('{O2}/t/xo/sw.js'); return 'accepted'; }} catch (e) {{ return e.name; }}", "SecurityError")
        T(b, "reg.data_url_rejected", f"{O1}/t/data/index.html", "try { await navigator.serviceWorker.register('data:text/javascript,1'); return 'accepted'; } catch (e) { return e.name; }", lambda r: r in ("TypeError", "SecurityError"))
        T(b, "reg.blob_url_rejected", f"{O1}/t/blob/index.html", "try { const u = URL.createObjectURL(new Blob(['1'], {type:'text/javascript'})); await navigator.serviceWorker.register(u); return 'accepted'; } catch (e) { return e.name; }", lambda r: r in ("TypeError", "SecurityError"))
        T(b, "reg.redirected_script_rejected", f"{O1}/redir/index.html", "try { await navigator.serviceWorker.register('sw.js'); return 'accepted'; } catch (e) { return e.name; }", lambda r: r in ("TypeError", "SecurityError"))
        T(b, "reg.404_rejected", f"{O1}/missing/index.html", "try { await navigator.serviceWorker.register('sw.js'); return 'accepted'; } catch (e) { return e.name; }", "TypeError")
        T(b, "reg.syntax_error_rejected", f"{O1}/syntax/index.html", "try { await navigator.serviceWorker.register('sw.js'); return 'accepted'; } catch (e) { return e.name; }", "TypeError")
        T(b, "reg.top_throw_rejected", f"{O1}/throwtop/index.html", "try { await navigator.serviceWorker.register('sw.js'); return 'accepted'; } catch (e) { return e.name; }", "TypeError")
        T(b, "reg.install_fail_redundant", f"{O1}/installfail/index.html", "const r = await navigator.serviceWorker.register('sw.js'); const w = r.installing; if (!w) return 'no-installing'; await withTimeout(new Promise(res => w.onstatechange = () => w.state === 'redundant' && res()), 8000); return [w.state, !!r.active];", lambda r: r == ["redundant", False])
        T(b, "reg.import_cross_origin_ok", f"{O1}/import/index.html", "try { await navigator.serviceWorker.register('sw.js'); return 'accepted'; } catch (e) { return e.name; }", "TypeError")  # err.js throws at top level
        T(b, "reg.trusted_types_plain_string_rejected", f"{O1}/tt/index.html", "try { await navigator.serviceWorker.register('sw.js'); return 'accepted'; } catch (e) { return e.name; }", "TypeError")
        T(b, "reg.trusted_types_policy_accepted", None, "const p = trustedTypes.createPolicy('sw', {createScriptURL: s => s}); const r = await reg(p.createScriptURL('sw.js')); return !!r.active;", True)
        T(b, "reg.getRegistrations_origin_only", f"{O2}/t/xo2/index.html", "const rs = await navigator.serviceWorker.getRegistrations(); return rs.map(r => r.scope);", [])
        T(b, "reg.insecure_context", None, "return 'skip';")

    if g("fetch"):
        T(b, "fetch.setup", f"{O1}/t/f/index.html", "const r = await reg('sw.js'); return await ctrl();", True)
        base = f"{O1}/t/f/x.txt?sw="
        T(b, "fetch.echo", f"{O1}/t/f/index.html", f"await ctrl(); return await f('{base}echo');", "basic|200|from-sw")
        T(b, "fetch.info_mode", None, f"return await f('{base}info');", lambda r: '"mode":"cors"' in str(r))
        T(b, "fetch.post_body_reaches_sw", None, f"return await f('{base}body', {{method:'POST', body:'x'.repeat(1000)}});", lambda r: "body:1000" in str(r))
        T(b, "fetch.passthrough", None, f"return await f('{base}pass');", lambda r: "net:/t/f/x.txt" in str(r))
        T(b, "SEC fetch.opaque_to_cors_request_blocked", None, f"return await f('{base}opaque');", "ERR TypeError")
        T(b, "SEC fetch.opaque_to_nocors_ok_unreadable", None, f"return await f('{base}opaque', {{mode:'no-cors'}});", lambda r: str(r).startswith("opaque|0|") and "secret" not in str(r))
        T(b, "SEC fetch.opaqueredirect_to_follow_blocked", None, f"return await f('{base}opaqueredirect');", "ERR TypeError")
        T(b, "fetch.cors_response_ok", None, f"return await f('{base}corsresp');", lambda r: "cors-data" in str(r))
        T(b, "fetch.response_redirect_followed", None, f"return await f('{base}redirect');", lambda r: "net:/t/x/target.txt" in str(r))
        T(b, "SEC fetch.redirect_cross_origin_nocors_data", None, f"return await f('{base}redirectcross');", lambda r: "secret" not in str(r))
        T(b, "fetch.throw_falls_back_network", None, f"return await f('{base}throw');", lambda r: "net:" in str(r))
        T(b, "fetch.reject_network_error", None, f"return await f('{base}reject');", "ERR TypeError")
        T(b, "fetch.non_response_network_error", None, f"return await f('{base}notresponse');", "ERR TypeError")
        T(b, "fetch.error_response", None, f"return await f('{base}error');", "ERR TypeError")
        T(b, "fetch.used_body_network_error", None, f"return await f('{base}usedbody');", "ERR TypeError")
        T(b, "fetch.double_respondWith_first_wins", None, f"return await f('{base}double');", lambda r: "one" in str(r))
        T(b, "fetch.late_respondWith_network", None, f"return await f('{base}late');", lambda r: "net:" in str(r))
        T(b, "fetch.stream", None, f"return await f('{base}stream');", lambda r: "chunk4;" in str(r))
        T(b, "fetch.stream_open_first_chunk", None,
          f"const r = await withTimeout(fetch('{base}streamopen'), 8000); if (r === 'TIMEOUT') return 'TIMEOUT-headers'; const rd = r.body.getReader(); const c = await withTimeout(rd.read(), 5000); rd.cancel(); return c === 'TIMEOUT' ? 'TIMEOUT-chunk' : new TextDecoder().decode(c.value);", "first;")
        T(b, "fetch.stream_passthrough_open", None,
          f"const r = await withTimeout(fetch('{base}ssepass'), 8000); if (r === 'TIMEOUT') return 'TIMEOUT-headers'; const rd = r.body.getReader(); const c = await withTimeout(rd.read(), 5000); rd.cancel(); return c === 'TIMEOUT' ? 'TIMEOUT-chunk' : new TextDecoder().decode(c.value);", "data: one\n\n")
        T(b, "fetch.event_source_through_sw", None,
          f"const es = new EventSource('{base}ssepass'); const d = await withTimeout(new Promise(r => es.onmessage = e => r(e.data)), 8000); es.close(); return d;", "one")
        T(b, "fetch.stream_error", None, f"return await f('{base}streamerror');", lambda r: str(r).startswith("ERR") or "TIMEOUT" not in str(r))
        T(b, "fetch.hang_does_not_freeze_page", None, f"const t0 = performance.now(); const p = fetch('{base}hang').catch(e => 'ERR'); await sleep(300); const t1 = performance.now(); return [Math.round(t1 - t0) < 2000, document.title];", lambda r: r == [True, "t"])
        T(b, "SEC fetch.set_cookie_filtered", None, f"await f('{base}setcookie'); return document.cookie.includes('swcookie') ? 'LEAK' : 'ok';", "ok")
        T(b, "fetch.big_64mb", None, f"const t0 = performance.now(); const r = await fetch('{base}big'); const b = await r.arrayBuffer(); return [b.byteLength, Math.round(performance.now() - t0)];", lambda r: isinstance(r, list) and r[0] == 64 * 1024 * 1024)
        T(b, "fetch.concurrent_300", None, f"const t0 = performance.now(); const rs = await Promise.all([...Array(300).keys()].map(i => f('{base}echo&i=' + i))); return [rs.filter(x => x.endsWith('from-sw')).length, Math.round(performance.now() - t0)];", lambda r: isinstance(r, list) and r[0] == 300)
        T(b, "fetch.concurrent_300_passthrough", None, f"const t0 = performance.now(); const rs = await Promise.all([...Array(300).keys()].map(i => f('{base}pass&i=' + i))); return [rs.filter(x => x.includes('net:')).length, Math.round(performance.now() - t0)];", lambda r: isinstance(r, list) and r[0] == 300)
        T(b, "perf.no_sw_300", f"{O1}/nosw/index.html", "const t0 = performance.now(); const rs = await Promise.all([...Array(300).keys()].map(i => f('/nosw/x.txt?i=' + i))); return [rs.length, Math.round(performance.now() - t0)];")
        # Subresource types through the SW
        T(b, "SEC img.opaque_taints_canvas", f"{O1}/t/f/index.html",
          f"await ctrl(); const img = new Image(); img.src = '{O1}/t/f/a.png?sw=opaqueimg'; await withTimeout(new Promise((r, j) => {{ img.onload = r; img.onerror = j; }}), 8000).catch(e => 'imgerr'); const c = document.createElement('canvas'); c.width = c.height = 1; const x = c.getContext('2d'); x.drawImage(img, 0, 0); try {{ x.getImageData(0, 0, 1, 1); return 'READABLE-' + img.naturalWidth; }} catch (e) {{ return e.name; }}", "SecurityError")
        T(b, "SEC script.opaque_errors_muted", None,
          f"let m = null; window.onerror = (msg) => {{ m = String(msg); }}; const s = document.createElement('script'); s.src = '{O1}/t/f/a.js?sw=opaquejs'; document.body.appendChild(s); await sleep(1500); return m;", lambda r: r is None or "secret" not in str(r))
        T(b, "nav.iframe_controlled", None,
          f"const i = await frame('{O1}/t/f/sub.html'); return !!i.contentWindow.navigator.serviceWorker.controller;", True)
        T(b, "nav.iframe_info", None, f"const i = await frame('{O1}/t/f/sub2.html?sw=info'); return i.contentDocument.body.textContent;", lambda r: '"mode":"navigate"' in str(r) and '"dest":"iframe"' in str(r))
        T(b, "SEC nav.iframe_opaque_blocked", None, f"const i = await frame('{O1}/t/f/sub3.html?sw=opaque'); let t; try {{ t = i.contentDocument && i.contentDocument.body ? i.contentDocument.body.textContent : 'no-access'; }} catch (e) {{ t = 'no-access'; }} return t.includes('secret') ? 'LEAK' : 'ok';", "ok")
        T(b, "nav.iframe_redirect", None, f"const i = await frame('{O1}/t/f/sub4.html?sw=redirect'); return i.contentWindow.location.pathname;", "/t/x/target.txt")
        T(b, "nav.iframe_opaqueredirect_manual", None, f"const i = await frame('{O1}/t/f/sub5.html?sw=opaqueredirect'); try {{ return i.contentWindow.location.pathname; }} catch (e) {{ return 'xo ' + e.name; }}", "/t/x/target.txt")
        T(b, "SEC nav.cross_origin_iframe_not_controlled", None, f"const i = await frame('{O2}/t/f/index.html'); return await new Promise(r => {{ window.onmessage = e => r(e.data); i.contentWindow.postMessage('x', '*'); setTimeout(() => r('cannot-probe'), 500); }});")
        T(b, "SEC sw.clients_only_same_origin", None,
          f"await frame('{O2}/t/f/other.html'); const rg = await navigator.serviceWorker.ready; const urls = await msg(rg.active, {{cmd: 'clients'}}); return [urls.length, urls.filter(u => u.includes(':{O2.split(':')[-1]}')).length];", lambda r: isinstance(r, list) and r[1] == 0)
        T(b, "sw.message_source", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'source'});", lambda r: "/t/f/" in str(r))
        T(b, "sw.message_event", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'msginfo'});", ["ExtendableMessageEvent", True, O1, "window", "top-level", "function", 1, True, True, ""])
        T(b, "sw.message_source_reply_waituntil", None, "const rg = await navigator.serviceWorker.ready; const p = new Promise(r => navigator.serviceWorker.onmessage = e => r(e.data)); rg.active.postMessage({cmd: 'sourcereply'}); return await withTimeout(p, 5000);", "reply:window")
        T(b, "sw.message_event_constructor", None, "const rg = await navigator.serviceWorker.ready; return typeof ExtendableMessageEvent;", "undefined")
        T(b, "sw.window_client", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'winclient'});", lambda r: isinstance(r, list) and r[:3] == ["WindowClient", True, True] and r[3] in ("visible", "hidden") and r[4:9] == ["boolean", True, True, True, 0] and r[9] == "top-level")
        T(b, "SEC sw.dictionary_conversion_throws_keeps_heap", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'badinit'});", ["TypeError"])
        T(b, "SEC sw.window_client_focus_needs_click", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'winfocus'});", "InvalidAccessError")
        T(b, "sw.message_source_nested_frame", None, f"const i = await frame('{O1}/t/f/msgframe.html'); const w = i.contentWindow.navigator.serviceWorker.controller; return await msg(w, {{cmd: 'winclient'}});", lambda r: isinstance(r, list) and r[0] == "WindowClient" and r[8] == 1 and r[9] == "nested" and r[10] == O1)
        T(b, "sw.window_client_navigate_about_blank", None, f"const i = await frame('{O1}/t/f/navblank.html'); return await msg(i.contentWindow.navigator.serviceWorker.controller, {{cmd: 'winnavigate', url: 'about:blank'}});", "TypeError")
        T(b, "sw.window_client_navigate_invalid", None, f"const i = await frame('{O1}/t/f/navinvalid.html'); return await msg(i.contentWindow.navigator.serviceWorker.controller, {{cmd: 'winnavigate', url: 'http://[bad'}});", "TypeError")
        T(b, "sw.window_client_navigate_same_origin", None, f"const i = await frame('{O1}/t/f/navsrc.html'); const r = await msg(i.contentWindow.navigator.serviceWorker.controller, {{cmd: 'winnavigate', url: 'navdone.html'}}); return [r, i.contentWindow.location.pathname];", lambda r: isinstance(r, list) and isinstance(r[0], list) and r[0][0] == "WindowClient" and r[0][1].endswith("/t/f/navdone.html") and r[0][2] == "nested" and r[0][3] is False and r[1] == "/t/f/navdone.html")
        T(b, "SEC sw.window_client_navigate_cross_origin_null", None, f"const i = await frame('{O1}/t/f/navxo.html'); return await msg(i.contentWindow.navigator.serviceWorker.controller, {{cmd: 'winnavigate', url: '{O2}/t/f/other.html'}});", lambda r: r is None)
        T(b, "sw.importScripts_after_install", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'importLate'});", "NetworkError")
        T(b, "sw.fetch_cross_nocors_in_sw", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'fetchcross'});", "opaque:0")
        T(b, "nav.top_level_controlled_reload", f"{O1}/t/f/index.html", "return [!!navigator.serviceWorker.controller, (await f('x.txt?sw=echo'))];", lambda r: r == [True, "basic|200|from-sw"])

    if g("preload"):
        T(b, "preload.setup", f"{O1}/t/p/index.html", "const r = await reg('sw.js'); await r.navigationPreload.enable(); await r.navigationPreload.setHeaderValue('yes'); return await r.navigationPreload.getState();", lambda r: isinstance(r, dict) and r.get("enabled"))
        T(b, "preload.nav_ok", f"{O1}/t/p/page.html?sw=preload", "return document.body ? document.body.textContent || 'harness' : 'none';")
        T(b, "preload.nav_302", f"{O1}/r302?to=/t/p/after.html%3Fsw%3Dpreload", "return location.pathname;")
        T(b, "preload.nav_to_302_inside_scope", f"{O1}/t/p/r.html?sw=preload", "return location.href;")
        T(b, "preload.header_sent", f"{O1}/log", "return document.body.textContent.includes(\"'yes')\") ? 'header-seen' : 'missing';", "header-seen")

    if g("cache"):
        T(b, "cache.basic", f"{O1}/t/c/index.html", "const c = await caches.open('a'); await c.put('/t/c/k1', new Response('v1')); const r = await c.match('/t/c/k1'); return await r.text();", "v1")
        T(b, "SEC cache.origin_isolation_write", None, "const c = await caches.open('secret-o1'); await c.put('/s', new Response('topsecret')); return (await caches.keys()).includes('secret-o1');", True)
        T(b, "SEC cache.origin_isolation_read", f"{O2}/t/c/index.html", "const k = await caches.keys(); const m = await caches.match('/s'); return [k.includes('secret-o1'), m ? await m.text() : null];", [False, None])
        T(b, "cache.vary_star_rejected", f"{O1}/t/c/index.html", "const c = await caches.open('a'); try { await c.put('/vs', await fetch('/vary-star')); return 'stored'; } catch (e) { return e.name; }", "TypeError")
        T(b, "cache.partial_rejected", None, "const c = await caches.open('a'); try { await c.put('/pp', await fetch('/partial')); return 'stored'; } catch (e) { return e.name; }", "TypeError")
        T(b, "cache.post_rejected", None, "const c = await caches.open('a'); try { await c.put(new Request('/post', {method:'POST', body:'x'}), new Response('x')); return 'stored'; } catch (e) { return e.name; }", "TypeError")
        T(b, "cache.add_404_rejected", None, "const c = await caches.open('a'); try { await c.add('/missing/sw.js'); return 'stored'; } catch (e) { return e.name; }", "TypeError")
        T(b, "cache.opaque_stored_size_padded", None, f"const c = await caches.open('opq'); const r = await fetch('{O2}/plain.txt', {{mode:'no-cors'}}); await c.put('/opq', r); const e1 = await navigator.storage.estimate(); return e1.usage;")
        T(b, "SEC cache.weird_names", None, "const c = await caches.open('../../../../tmp/evil\\u0000x/..'); await c.put('/w/..%2F..%2Fx?a=../../', new Response('w')); const c2 = await caches.open('a'.repeat(5000)); await c2.put('/w2', new Response('w')); return (await caches.keys()).length;")
        T(b, "perf.cache_put_3000", None, "const c = await caches.open('perf'); const t0 = performance.now(); await Promise.all([...Array(3000).keys()].map(i => c.put('/perf/' + i, new Response('v' + i)))); return Math.round(performance.now() - t0);", lambda r: isinstance(r, int))
        T(b, "perf.cache_match_100_of_3000", None, "const c = await caches.open('perf'); const t0 = performance.now(); for (let i = 0; i < 100; i++) await c.match('/perf/' + (i * 29)); return Math.round(performance.now() - t0);", lambda r: isinstance(r, int))
        T(b, "perf.cache_keys_3000", None, "const c = await caches.open('perf'); const t0 = performance.now(); const k = await c.keys(); return [k.length, Math.round(performance.now() - t0)];", lambda r: isinstance(r, list) and r[0] == 3000)
        T(b, "perf.caches_match_global_miss", None, "const t0 = performance.now(); for (let i = 0; i < 50; i++) await caches.match('/nothing/' + i); return Math.round(performance.now() - t0);")
        T(b, "cache.quota_fill_600mb", None,
          "const c = await caches.open('big'); let stored = 0, err = null; const t0 = performance.now(); for (let i = 0; i < 30; i++) { try { await c.put('/big/' + i, new Response(new Uint8Array(20*1024*1024))); stored += 20; } catch (e) { err = e.name; break; } } const est = await navigator.storage.estimate(); return {stored, err, ms: Math.round(performance.now() - t0), usage: est.usage, quota: est.quota};", timeout=240)
        T(b, "cache.delete_big", None, "return await caches.delete('big');", True)

    if g("lifecycle"):
        T(b, "life.update_bypasses_http_cache", f"{O1}/counter/index.html",
          "const r = await reg('sw.js'); const a = r.active; await r.update(); await sleep(1500); return [!!r.installing || !!r.waiting || r.active !== a, r.active && r.active.scriptURL];", lambda r: isinstance(r, list) and r[0])
        T(b, "life.unregister", f"{O1}/t/basic/index.html", "const rs = await navigator.serviceWorker.getRegistrations(); const r = rs.find(x => x.scope.endsWith('/t/basic/')); if (!r) return 'none'; return await r.unregister();", True)
        T(b, "life.install_hang_page_ok", f"{O1}/installhang/index.html", "navigator.serviceWorker.register('sw.js'); await sleep(1000); return document.title;", "t")
        T(b, "life.many_registrations_50", f"{O1}/t/many/index.html", "const t0 = performance.now(); for (let i = 0; i < 50; i++) await navigator.serviceWorker.register('sw.js', {scope: './s' + i + '/'}); return [(await navigator.serviceWorker.getRegistrations()).length, Math.round(performance.now() - t0)];")

    if g("persist"):
        T(b, "persist.before", f"{O1}/t/c/index.html", "return [(await navigator.serviceWorker.getRegistrations()).length, (await caches.keys()).length];")
        b.quit()
        b2 = Browser(fresh=False)
        b.__dict__.update(b2.__dict__)
        T(b, "persist.after_restart_regs_caches", f"{O1}/t/c/index.html", "return [(await navigator.serviceWorker.getRegistrations()).length, (await caches.keys()).length, (await (await caches.open('a')).match('/t/c/k1'))?.status];")
        T(b, "persist.after_restart_controlled", f"{O1}/t/f/index.html", "await sleep(300); const t0 = performance.now(); const r = await f('x.txt?sw=echo'); return [!!navigator.serviceWorker.controller, r, Math.round(performance.now() - t0)];")
        T(b, "persist.cold_nav_time", None, f"const t0 = performance.now(); const i = await frame('{O1}/t/f/cold.html'); return Math.round(performance.now() - t0);")

    if g("dos"):
        # Run last: may hang the content process
        T(b, "dos.loop_script_register", f"{O1}/loop/index.html", "const p = navigator.serviceWorker.register('sw.js').then(() => 'accepted', e => e.name); return await withTimeout(p, 20000);", timeout=60)
        T(b, "dos.page_responsive_after_loop", None, "return document.title;", "t")
        T(b, "dos.busy_fetch_handler", f"{O1}/t/f/index.html", f"await ctrl(); const t0 = performance.now(); const r = await withTimeout(fetch('x.txt?sw=busy').then(r => r.text(), e => 'ERR ' + e.name), 30000); return [r, Math.round(performance.now() - t0)];", timeout=80)
        T(b, "dos.page_responsive_after_busy", None, "return document.title;", "t", timeout=30)
        T(b, "dos.other_origin_page_ok", f"{O2}/t/z/index.html", "return document.title;", "t", timeout=30)
