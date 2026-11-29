#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Deleting the data of a site in the settings empties the local storage, the session storage and the IndexedDB
# databases of a tab of that site that stays open.

import argparse, json, runpy, subprocess, sys, tempfile, time, threading, http.server
from pathlib import Path
h=runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        b=b"<!doctype html><title>t</title>"; self.send_response(200); self.send_header("Content-Type","text/html"); self.send_header("Content-Length",str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self,*a): pass
srv=http.server.ThreadingHTTPServer(("127.0.0.1",0),H); threading.Thread(target=srv.serve_forever,daemon=True).start()
origin=f"http://localhost:{srv.server_address[1]}"
d=tempfile.mkdtemp(); c=Path(d)/"config"; c.mkdir(); (c/"Settings.json").write_text(json.dumps({"firstRunComplete":True}))
p,port=h["launch_webdriver"](argparse.ArgumentParser().parse_known_args()[1][0],"--headless","--profile-path",d)
st,pl,raw=h["request"](port,"POST","/session",{"capabilities":{"alwaysMatch":{"ladybird:headless":True}}})
sid=pl["value"]["sessionId"]
def call(m,path,b=None): return h["request"](port,m,f"/session/{sid}/{path}",b)[1].get("value")
call("POST","url",{"url":origin+"/"})
call("POST","execute/async",{"script":"""const done=arguments[0]; localStorage.setItem('a','1'); sessionStorage.setItem('b','2');
const r=indexedDB.open('db',1); r.onupgradeneeded=()=>r.result.createObjectStore('s'); r.onsuccess=()=>{const t=r.result.transaction('s','readwrite'); t.objectStore('s').put('v','k'); t.oncomplete=()=>{r.result.close(); done(1)}}""","args":[]})
first=call("GET","window")
call("POST","window/new",{"type":"tab"}); handles=call("GET","window/handles"); other=[x for x in handles if x!=first][0]
call("POST","window",{"handle":other}); call("POST","url",{"url":"about:settings#privacy"}); time.sleep(1.5)
call("POST","execute/sync",{"script":"ladybird.sendMessage('deleteSiteData', ['localhost'])","args":[]}); time.sleep(1.5)
call("POST","window",{"handle":first})
after = (call("POST","execute/async",{"script":"""const done=arguments[0]; const out={local:localStorage.getItem('a'), session:sessionStorage.getItem('b')};
indexedDB.databases().then(d=>{out.idb=d.map(x=>x.name); done(out)}, e=>{out.idb='err '+e; done(out)})""","args":[]}))
assert after == {"local": None, "session": None, "idb": []}, after
h["request"](port,"DELETE",f"/session/{sid}"); p.terminate()
print("PASS: deleting a site's data empties the storage of its open tab")
