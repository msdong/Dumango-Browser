import time, urllib.request


def run(b, T, O1, O2, which, Browser):
    g = lambda n: which in ("all", n)
    probe = "const r = await withTimeout(navigator.serviceWorker.ready, 3000); if (r === 'TIMEOUT') return 'READY-TIMEOUT'; return await msg(r.active, {cmd:'instance'});"

    if g("msg"):
        T(b, "setup", f"{O1}/t/v/index.html", "await reg('sw.js'); return await ctrl();")
        T(b, "sw.message_source", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'source'});", lambda r: "/t/v/" in str(r))
        T(b, "sw.importScripts_after_install", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'importLate'});", "NetworkError")
        T(b, "sw.fetch_cross_nocors_in_sw", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'fetchcross'});", "opaque:0")
        T(b, "SEC cache.vary_multi_field", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'vary'});", "no-match")
        T(b, "SEC cache.vary_multi_field_window", None, "const c = await caches.open('vary2'); await c.put(new Request('/vt', {headers: {'X-A': '1', 'X-B': 'userA'}}), new Response('userA-data', {headers: {'Vary': 'X-A, X-B'}})); const m = await c.match(new Request('/vt', {headers: {'X-A': '1', 'X-B': 'userB'}})); return m ? 'MATCHED:' + await m.text() : 'no-match';", "no-match")
        T(b, "client.postMessage_all_clients", None,
          f"const fr = []; for (let i = 0; i < 2; i++) fr.push(await frame('{O1}/t/v/c' + i + '.html')); let got = 0; const listen = w => w.navigator.serviceWorker.onmessage = () => got++; listen(window); fr.forEach(f => listen(f.contentWindow)); await sleep(300); const rg = await navigator.serviceWorker.ready; const n = await msg(rg.active, {{cmd:'broadcast'}}); await sleep(1000); return [n, got];", lambda r: isinstance(r, list) and r[0] == r[1] and r[0] >= 3)
        T(b, "M6 client.message_source", None, "const rg = await navigator.serviceWorker.ready; const p = new Promise(r => navigator.serviceWorker.onmessage = e => r([e.source instanceof ServiceWorker, e.source === rg.active, e.origin, e.data])); await msg(rg.active, {cmd:'broadcast'}); return await withTimeout(p, 3000);", lambda r: isinstance(r, list) and r[0] and r[1] and r[2].startswith('http://127.0.0.1') and str(r[3]).startswith('bc:'))
        T(b, "sw.instance_same_page", None, probe)
        a = T(b, "sw.instance_nav1", f"{O1}/t/v/index.html", probe)
        c = T(b, "sw.instance_nav2", f"{O1}/t/v/index.html", probe)
        T(b, "PERF sw.restarted_per_navigation", None, f"return {str(str(a) == str(c)).lower()} ? 'same-instance' : 'NEW-INSTANCE {a} -> {c}';", "same-instance")
        T(b, "sw.self_unregister", None, "const rg = await navigator.serviceWorker.ready; const r = await msg(rg.active, {cmd:'unreg'}); await sleep(500); const rs = await navigator.serviceWorker.getRegistrations(); return [r, rs.some(x => x.scope.endsWith('/t/v/'))];", ["true", False])
        T(b, "sw.self_unregister_after_reload", f"{O1}/t/v/index.html", "const rs = await navigator.serviceWorker.getRegistrations(); return [rs.some(x => x.scope.endsWith('/t/v/')), !!navigator.serviceWorker.controller];", [False, False])
        T(b, "sw.self_update", f"{O1}/t/v2/index.html", "await reg('sw.js'); const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd:'swupdate'});", "ok")

    if which == "m8":
        T(b, "m8.a_open", f"{O1}/t/m8/index.html", "const rs = await navigator.serviceWorker.getRegistrations(); return rs.length;", 0)
        a = b.call("GET", "window")
        b.call("POST", "window/new", {"type": "tab"})
        hs = b.call("GET", "window/handles")
        bh = [h for h in hs if h != a][0]
        b.call("POST", "window", {"handle": bh})
        T(b, "m8.b_other_origin", f"{O2}/t/m8/index.html", "return 1;", 1)
        T(b, "m8.b_open", f"{O1}/t/m8/index.html", "const rs = await navigator.serviceWorker.getRegistrations(); return rs.length;", 0)
        b.call("POST", "window", {"handle": a})
        T(b, "m8.a_register", None, "await reg('sw.js'); await navigator.serviceWorker.ready; await sleep(800); return 1;", 1)
        b.call("POST", "window", {"handle": bh})
        T(b, "M8 b_sees_registration", None, "await sleep(300); const r = await navigator.serviceWorker.getRegistration(); return !!(r && r.active);", True)
        T(b, "M8 b_controlled_after_reload", f"{O1}/t/m8/index.html", "return !!navigator.serviceWorker.controller;", True)
        b.call("POST", "window", {"handle": a})
        T(b, "m8.a_unregister", None, "const r = await navigator.serviceWorker.getRegistration(); await r.unregister(); await sleep(800); return 1;", 1)
        b.call("POST", "window", {"handle": bh})
        T(b, "M8 b_sees_unregister", None, "await sleep(300); const r = await navigator.serviceWorker.getRegistration(); return !!r;", False)
        b.call("DELETE", "window")
        b.call("POST", "window", {"handle": a})

    if g("skip"):
        T(b, "skip.v1", f"{O1}/noskip/index.html", "const r = await navigator.serviceWorker.register('sw.js'); await waitActive(r); return [r.active && r.active.state, !!navigator.serviceWorker.controller];")
        T(b, "skip.reload_controlled", f"{O1}/noskip/index.html", "return !!navigator.serviceWorker.controller;", True)
        T(b, "skip.v2_waits", None, "const r = await navigator.serviceWorker.getRegistration(); const before = await msg(r.active, {cmd:'instance'}); let uf = 0; r.onupdatefound = () => uf++; await r.update(); await sleep(1500); const after = await msg(r.active, {cmd:'instance'}); return {waiting: !!r.waiting, updatefound: uf, activeChanged: before !== after};", lambda r: isinstance(r, dict) and r.get("waiting") and not r.get("activeChanged"))
        T(b, "skip.v2_still_waits_after_reload", f"{O1}/noskip/index.html", "await sleep(500); const r = await navigator.serviceWorker.getRegistration(); return !!r.waiting;", True)
        T(b, "skip.v2_activates_when_no_client", f"{O1}/t/basic/index.html", "await sleep(800); return 1;", None)
        T(b, "skip.v2_active_now", f"{O1}/noskip/index.html", "await sleep(300); const r = await navigator.serviceWorker.getRegistration(); return [!!r.waiting, r.active && r.active.state];", [False, "activated"])

    if g("coep"):
        T(b, "coep.setup", f"{O1}/coep/index.html", "await reg('sw.js'); return [await ctrl(), self.crossOriginIsolated];")
        T(b, "SEC coep.opaque_without_corp_blocked", f"{O1}/coep/index.html",
          "await ctrl(); const img = new Image(); img.src = 'a.png?sw=opaqueimg'; const r = await withTimeout(new Promise(res => { img.onload = () => res('LOADED'); img.onerror = () => res('blocked'); }), 8000); return [r, self.crossOriginIsolated];", lambda r: isinstance(r, list) and r[0] == "blocked")
        T(b, "coep.no_sw_baseline", f"{O1}/coep/nosw.html", f"const img = new Image(); img.src = '{O2}/img.png'; return await withTimeout(new Promise(res => {{ img.onload = () => res('LOADED'); img.onerror = () => res('blocked'); }}), 8000);", "blocked")

    if g("quota"):
        T(b, "quota.estimate_before", f"{O1}/t/q/index.html", "const e = await navigator.storage.estimate(); return [e.usage, e.quota];")
        T(b, "quota.put_constructed_1200mb", None,
          "const c = await caches.open('qa'); let stored = 0, err = null; for (let i = 0; i < 80; i++) { try { await c.put('/qa/' + i, new Response(new Uint8Array(15*1024*1024))); stored += 15; } catch (e) { err = e.name; break; } } return {stored, err};", timeout=300)
        T(b, "quota.delete_qa", None, "return await caches.delete('qa');", True)
        T(b, "SEC quota.addAll_chunked_1200mb", None,
          "const c = await caches.open('qc'); const urls = [...Array(80).keys()].map(i => '/chunked?mb=15&i=' + i); let err = null; const t0 = performance.now(); try { await c.addAll(urls); } catch (e) { err = e.name; } const k = await c.keys(); return {entries: k.length, mb: k.length * 15, err, ms: Math.round(performance.now() - t0)};",
          lambda r: isinstance(r, dict) and r.get("mb", 0) <= 1024, timeout=400)
        T(b, "quota.estimate_after", None, "const e = await navigator.storage.estimate(); return [e.usage, e.quota];")
        time.sleep(3)

    if g("offline"):
        T(b, "off.setup", f"{O1}/t/off/index.html", "await reg('sw.js'); const c = await caches.open('off'); await c.put('/t/off/x.txt', new Response('cached-offline')); await sleep(800); return await ctrl();")
        b.quit()
        urllib.request.urlopen(f"{O1}/toggle?off=1").read()
        b2 = Browser(fresh=False)
        b.__dict__.update(b2.__dict__)
        T(b, "SEVERE off.restart_sw_script_offline_still_controls", f"{O1}/t/off/index.html", "await sleep(500); return [!!navigator.serviceWorker.controller, await f('x.txt?sw=cache')];", lambda r: isinstance(r, list) and r[0] and "cached-offline" in r[1])
        urllib.request.urlopen(f"{O1}/toggle?off=0").read()

    if g("imports"):
        urllib.request.urlopen(f"{O1}/setlib?v=1").read()
        T(b, "imp.setup", f"{O1}/imp/index.html", "await reg('sw.js'); const c = await caches.open('imp'); await c.put('/imp/x.txt', new Response('cached-offline')); await sleep(800); const rg = await navigator.serviceWorker.ready; return [await ctrl(), await msg(rg.active, {cmd:'libv'})];", lambda r: r == [True, "lib1"])
        b.quit()
        urllib.request.urlopen(f"{O1}/toggle?off=1").read()
        b2 = Browser(fresh=False)
        b.__dict__.update(b2.__dict__)
        T(b, "S2 imp.offline_after_restart", f"{O1}/imp/index.html", "await sleep(500); const rg = await withTimeout(navigator.serviceWorker.ready, 3000); const pc = await caches.open('imp'); return [!!navigator.serviceWorker.controller, await f('x.txt?sw=cache'), rg === 'TIMEOUT' ? 'TIMEOUT' : await msg(rg.active, {cmd:'libv'}), (await pc.keys()).length, (await caches.keys()).join()]; return [rg === 'TIMEOUT' ? 'TIMEOUT' : await msg(rg.active, {cmd:'libv'})];", lambda r: isinstance(r, list) and r[0] and "cached-offline" in r[1] and r[2] == "lib1")
        urllib.request.urlopen(f"{O1}/toggle?off=0").read()
        T(b, "M10 imp.no_change_no_update", f"{O1}/imp/index.html", "const r = await navigator.serviceWorker.getRegistration(); await r.update(); await sleep(800); return [!!r.installing, !!r.waiting];", [False, False])
        urllib.request.urlopen(f"{O1}/setlib?v=2").read()
        T(b, "M10 imp.import_change_updates", f"{O1}/imp/index.html", "const r = await navigator.serviceWorker.getRegistration(); let uf = 0; r.onupdatefound = () => uf++; await r.update(); await sleep(1500); const rg = await navigator.serviceWorker.ready; return [uf, await msg(r.active, {cmd:'libv'})];", lambda r: isinstance(r, list) and r[0] >= 1 and r[1] == "lib2")
        T(b, "imp.importScripts_after_install", None, "const rg = await navigator.serviceWorker.ready; return await msg(rg.active, {cmd: 'importLate'});", "NetworkError")

    if g("lateimport"):
        urllib.request.urlopen(f"{O1}/setlib?v=1").read()
        T(b, "imp.importScripts_in_microtask_of_first_run", f"{O1}/lateimp/index.html", "const r = await withTimeout(reg('sw.js'), 15000); if (r === 'TIMEOUT') return 'REGISTER-HANGS'; const rg = await navigator.serviceWorker.ready; return [await ctrl(), await msg(rg.active, {cmd:'libv'})];", lambda r: isinstance(r, list) and r[0] and r[1] == "lib1")

    if g("evalclients"):
        T(b, "clients.matchAll_and_postMessage_while_evaluated", f"{O1}/evalmsg/index.html", "const p = new Promise(r => navigator.serviceWorker.onmessage = e => r(e.data)); await navigator.serviceWorker.register('sw.js', {scope: 'scope/'}); return await withTimeout(p, 5000);", lambda r: str(r).startswith("matched:"))

    if g("cacheabort"):
        # The signal of a request aborts cache.put(), add() and addAll(), also once the headers arrived and the body
        # never ends.
        for m, perf in [("put", "const r = await fetch(req); return c.put(req, r);"), ("add", "return c.add(req);"), ("addAll", "return c.addAll([req]);")]:
            T(b, f"cacheabort.{m}_already_aborted", f"{O1}/t/ab/index.html", "const c = await caches.open('ab'); const ac = new AbortController(); ac.abort(); const req = new Request('/plain.txt', {signal: ac.signal}); const p = (async () => {" + perf + "})(); return await withTimeout(p.then(() => 'resolved', e => e.name), 5000);", "AbortError")
            T(b, f"cacheabort.{m}_abort_after_headers", None, "const c = await caches.open('ab'); const ac = new AbortController(); const req = new Request('/infinite', {signal: ac.signal}); const p = (async () => {" + perf + "})(); await sleep(500); ac.abort(); const r = await withTimeout(p.then(() => 'resolved', e => e.name), 5000); return [r, !!(await c.match('/infinite'))];", ["AbortError", False])

    if g("claimother"):
        # A worker of another registration that claims the last client of a registration lets the waiting worker of
        # that registration activate.
        T(b, "claim.other_registration_activates_waiting", f"{O2}/noskip/index.html", "const r = await reg('sw.js'); const i = await frame('c/x.html'); const before = !!i.contentWindow.navigator.serviceWorker.controller; await r.update(); await sleep(300); const w = r.waiting || r.installing; if (!w) return 'no new worker'; await withTimeout(new Promise(res => { if (w.state === 'installed') res(); w.addEventListener('statechange', () => { if (w.state === 'installed') res(); }); }), 5000); await reg('c/sw.js', {scope: 'c/'}); await withTimeout(new Promise(res => { if (w.state === 'activated') res(); w.addEventListener('statechange', () => { if (w.state === 'activated') res(); }); }), 5000); return [before, w.state, i.contentWindow.navigator.serviceWorker.controller.scriptURL.endsWith('/c/sw.js')];", [True, "activated", True])

    if g("softupdate"):
        # A frame that is removed while the soft update of its navigation fetches the imported scripts must not hold
        # the job queue of the scope: unregister() would never settle.
        T(b, "softupdate.removed_frame_does_not_block_jobs", f"{O1}/slowimp/index.html", "const r = await reg('sw.js', {scope: 'scope/'}); const i = await frame('scope/x.html'); const c = !!i.contentWindow.navigator.serviceWorker.controller; await sleep(300); i.remove(); return [c, await withTimeout(r.unregister(), 15000)];", [True, True], timeout=60)
        T(b, "softupdate.removed_frame_module_worker", f"{O1}/modimp/index.html", "const r = await reg('sw.js', {scope: 'scope/', type: 'module'}); if (!r.active) return 'not active'; const i = await frame('scope/x.html'); const c = !!i.contentWindow.navigator.serviceWorker.controller; await sleep(300); i.remove(); const u = await withTimeout(r.unregister(), 15000); const again = await withTimeout(navigator.serviceWorker.register('sw.js', {scope: 'scope2/', type: 'module'}).then(() => 'ok', e => e.name), 15000); return [c, u, again];", [True, True, "ok"], timeout=60)

    if g("adopt"):
        T(b, "adopt.setup", f"{O1}/t/ad/index.html", "await reg('sw.js'); return await ctrl();", True)
        ids = []
        for i in range(12):
            r = T(b, f"adopt.nav{i}", f"{O1}/t/ad/index.html?{i}", "const rg = await withTimeout(navigator.serviceWorker.ready, 3000); if (rg === 'TIMEOUT') return 'TIMEOUT'; const id = await msg(rg.active, {cmd:'instance'}); const cl = await msg(rg.active, {cmd:'clients'}); const fr = await f('x.txt?sw=echo'); return [id, cl.length, fr];", lambda r: isinstance(r, list) and 'from-sw' in r[2])
            ids.append(str(r[0]) if isinstance(r, list) else 'x')
        T(b, "adopt.same_instance_all_navs", None, f"return {len(set(ids))};", 1)
        T(b, "adopt.back", None, "history.back(); await sleep(800); return 1;", None)
        T(b, "adopt.after_back", None, "const rg = await withTimeout(navigator.serviceWorker.ready, 3000); return [!!navigator.serviceWorker.controller, await msg(rg.active, {cmd:'ping'})];", [True, "pong"])
        T(b, "adopt.reload", None, "location.reload(); await sleep(800); return 1;", None)
        T(b, "adopt.after_reload", None, "const rg = await withTimeout(navigator.serviceWorker.ready, 3000); const p = new Promise(r => navigator.serviceWorker.onmessage = e => r(e.data)); await msg(rg.active, {cmd:'broadcast'}); return [await msg(rg.active, {cmd:'ping'}), await withTimeout(p, 3000)];", lambda r: isinstance(r, list) and r[0] == 'pong' and str(r[1]).startswith('bc:'))
        T(b, "adopt.idle_grace_then_nav", None, "await sleep(11000); return 1;", None)
        T(b, "adopt.after_idle", f"{O1}/t/ad/index.html?late", "const rg = await withTimeout(navigator.serviceWorker.ready, 3000); return [!!navigator.serviceWorker.controller, await msg(rg.active, {cmd:'ping'}), await f('x.txt?sw=echo')];", lambda r: isinstance(r, list) and r[1] == 'pong' and 'from-sw' in r[2])

    if g("opaque"):
        T(b, "op.setup", f"{O1}/t/op/index.html", f"const c = await caches.open('op'); const r = await fetch('{O2}/plain.txt', {{mode: 'no-cors'}}); await c.put('/t/op/o.txt', r); await sleep(800); const m = await c.match('/t/op/o.txt'); return [m && m.type, m && (await m.text()).length];", ["opaque", 0])
        b.quit()
        b2 = Browser(fresh=False)
        b.__dict__.update(b2.__dict__)
        T(b, "M7 op.after_restart", f"{O1}/t/op/index.html", "const c = await caches.open('op'); const m = await c.match('/t/op/o.txt'); return [m && m.type, m && m.status, m && (await m.text()).length, (await c.keys()).length];", ["opaque", 0, 0, 1])
        T(b, "M7 op.usable_as_image_src_via_sw_style_clone", None, "const c = await caches.open('op'); const m = await c.match('/t/op/o.txt'); const cl = m.clone(); return cl.type;", "opaque")

    if g("m9"):
        T(b, "m9.setup", f"{O1}/t/m9/index.html", "await reg('sw.js'); return await ctrl();", True)
        T(b, "M9 cache_object_sees_sw_change", None, "const c = await caches.open('swfill'); await c.put('/mine', new Response('x')); await sleep(800); const rg = await navigator.serviceWorker.ready; await msg(rg.active, {cmd:'cachefill', n: 2}); await sleep(1500); return [!!(await c.match('/fill/1')), !!(await c.match('/mine')), (await c.keys()).length];", [True, True, 3])

    if g("estimate"):
        T(b, "M2 estimate_counts_cache_bytes", f"{O1}/t/est/index.html", "const e0 = (await navigator.storage.estimate()).usage; const c = await caches.open('est'); await c.put('/big', new Response(new Uint8Array(1000000))); await sleep(900); const e1 = (await navigator.storage.estimate()).usage; return Math.round((e1 - e0) / 1000);", lambda r: isinstance(r, int) and 990 <= r <= 1030)
        T(b, "SEC estimate_opaque_padded", None, f"const e0 = (await navigator.storage.estimate()).usage; const c = await caches.open('est2'); await c.put('/o', await fetch('{O2}/plain.txt', {{mode:'no-cors'}})); await sleep(900); const e1 = (await navigator.storage.estimate()).usage; return e1 - e0;", lambda r: isinstance(r, int) and r > 2000)

    if g("hang"):
        T(b, "hang.setup", f"{O1}/t/hg/index.html", "await reg('sw.js'); return await ctrl();", True)
        T(b, "M3 hang_respondWith_ends", None, "const t0 = Date.now(); let r; try { const x = await withTimeout(fetch('x.txt?sw=hang'), 150000); r = x === 'TIMEOUT' ? 'TIMEOUT' : x.status + ':' + (await x.text()).slice(0, 30); } catch (e) { r = 'ERR ' + e.name; } return [r, Math.round((Date.now() - t0) / 1000)];", lambda r: isinstance(r, list) and 'TIMEOUT' not in r[0] and r[1] <= 140, timeout=200)
        T(b, "M3 busy_loop_ends", None, "const t0 = Date.now(); let r; try { const x = await withTimeout(fetch('x.txt?sw=busy'), 150000); r = x === 'TIMEOUT' ? 'TIMEOUT' : x.status + ':' + (await x.text()).slice(0, 30); } catch (e) { r = 'ERR ' + e.name; } return [r, Math.round((Date.now() - t0) / 1000)];", lambda r: isinstance(r, list) and 'TIMEOUT' not in r[0] and r[1] <= 140, timeout=200)
        T(b, "M3 after_hang_sw_works", None, "await sleep(500); return await f('x.txt?sw=echo');", lambda r: 'from-sw' in str(r))

    if g("s5"):
        T(b, "s5.fill_200mb", f"{O1}/t/s5/index.html", "const c = await caches.open('s5'); for (let i = 0; i < 50; i++) await c.put('/b' + i, new Response(new Uint8Array(4000000))); await sleep(1500); return (await c.keys()).length;", 50, timeout=300)
        b.quit()
        b2 = Browser(fresh=False)
        b.__dict__.update(b2.__dict__)
        T(b, "S5 first_open_ms", f"{O1}/t/s5/index.html", "const t0 = performance.now(); const c = await caches.open('s5'); const t1 = performance.now(); const n = (await c.keys()).length; return [n, Math.round(t1 - t0)];")
        T(b, "S5 ui_tick_during_put", None, "let maxGap = 0, last = performance.now(); const iv = setInterval(() => { const n = performance.now(); maxGap = Math.max(maxGap, n - last); last = n; }, 5); const c = await caches.open('s5b'); for (let i = 0; i < 5; i++) await c.put('/x' + i, new Response(new Uint8Array(15000000))); await sleep(1500); clearInterval(iv); return Math.round(maxGap);", timeout=300)

    if g("workerreg"):
        T(b, "wreg.worker_registers_sw_then_terminate", f"{O1}/t/w/index.html",
          f"const src = `navigator.serviceWorker.register('{O1}/t/w/sw.js').then(r => postMessage('ok ' + r.scope), e => postMessage('err ' + e))`; let out = []; for (let i = 0; i < 5; i++) {{ const w = new Worker(URL.createObjectURL(new Blob([src], {{type: 'text/javascript'}}))); out.push(await withTimeout(new Promise(r => w.onmessage = e => r(e.data)), 5000)); w.terminate(); }} return out;", lambda r: isinstance(r, list) and len(r) == 5 and all(str(x).startswith(("ok ", "err ")) for x in r))
        for i in range(3):
            T(b, f"wreg.navigate_after_{i}", f"{O1}/t/w/index.html?n={i}", "await sleep(4000); return document.title;", "t", timeout=30)
        T(b, "wreg.after_grace_period", f"{O2}/t/z/index.html", "await sleep(11000); return document.title;", "t", timeout=40)

    if g("dos"):
        T(b, "dos.loop_script_register", f"{O1}/loop/index.html", "const p = navigator.serviceWorker.register('sw.js').then(() => 'accepted', e => e.name); return await withTimeout(p, 20000);", timeout=60)
        T(b, "dos.page_responsive_after_loop", None, "return document.title;", "t")
        T(b, "dos.busy.setup", f"{O1}/t/busy/index.html", "await reg('sw.js'); return await ctrl();")
        T(b, "MED dos.busy_fetch_handler_timeout", None, "const t0 = performance.now(); const r = await withTimeout(fetch('x.txt?sw=busy').then(r => r.text(), e => 'ERR ' + e.name), 150000); return [r, Math.round(performance.now() - t0)];", lambda r: isinstance(r, list) and r[0] != "TIMEOUT", timeout=200)
        T(b, "dos.page_responsive_after_busy", None, "return document.title;", "t", timeout=30)
        T(b, "dos.reload_after_busy", f"{O1}/t/busy/index.html", "return [document.title, await f('x.txt?sw=echo')];", timeout=40)
        T(b, "dos.other_origin_page_ok", f"{O2}/t/z/index.html", "return document.title;", "t", timeout=30)
        T(b, "dos.hang_respondwith_nav", f"{O1}/t/busy/index.html", "return 'ok';")
        T(b, "MED dos.hang_navigation_timeout", f"{O1}/t/busy/h.html?sw=hang", "return location.href;", timeout=60)
        T(b, "dos.browser_usable_after", f"{O2}/t/z/index.html", "return document.title;", "t", timeout=30)
