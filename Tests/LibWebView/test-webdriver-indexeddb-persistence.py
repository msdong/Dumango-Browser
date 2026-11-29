#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The IndexedDB databases of a site stay in the profile: after a restart they have their version, object stores,
# indexes, records and key generators, and a deleted database stays deleted.

import argparse, json, runpy, tempfile, time, threading, http.server
from pathlib import Path
h=runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        b=b"<!doctype html><title>t</title>"; self.send_response(200); self.send_header("Content-Type","text/html"); self.send_header("Content-Length",str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self,*a): pass
srv=http.server.ThreadingHTTPServer(("127.0.0.1",0),H); threading.Thread(target=srv.serve_forever,daemon=True).start()
origin=f"http://localhost:{srv.server_address[1]}"
d=tempfile.mkdtemp(); c=Path(d)/"config"; c.mkdir(); (c/"Settings.json").write_text(json.dumps({"firstRunComplete":True}))
webdriver=argparse.ArgumentParser().parse_known_args()[1][0]

def run(script):
    p,port=h["launch_webdriver"](webdriver,"--headless","--profile-path",d)
    sid=h["request"](port,"POST","/session",{"capabilities":{"alwaysMatch":{"ladybird:headless":True}}})[1]["value"]["sessionId"]
    h["request"](port,"POST",f"/session/{sid}/url",{"url":origin+"/"})
    result=h["request"](port,"POST",f"/session/{sid}/execute/async",{"script":script,"args":[]})[1].get("value")
    # NB: The databases reach the profile shortly after a transaction commits.
    time.sleep(1.5)
    h["request"](port,"DELETE",f"/session/{sid}"); p.terminate(); p.wait()
    return result

written=run("""const done=arguments[0];
const r=indexedDB.open('notes',3);
r.onupgradeneeded=()=>{const db=r.result; const s=db.createObjectStore('items',{keyPath:'id',autoIncrement:true}); s.createIndex('byTag','tag',{unique:false});
  db.createObjectStore('plain');};
r.onsuccess=()=>{const db=r.result; const t=db.transaction(['items','plain'],'readwrite');
  t.objectStore('items').add({tag:'a',text:'eins'}); t.objectStore('items').add({tag:'b',text:'zwei',when:new Date(5)});
  t.objectStore('plain').put(new Uint8Array([1,2,3]),[1,'x',new Date(7)]);
  t.oncomplete=()=>{db.close(); done('ok')}; t.onerror=()=>done('error '+t.error)};
r.onerror=()=>done('open error '+r.error)""")
assert written=="ok", written

read=run("""const done=arguments[0];
indexedDB.databases().then(list=>{
const r=indexedDB.open('notes');
r.onsuccess=()=>{const db=r.result; const t=db.transaction(['items','plain'],'readwrite'); const out={dbs:list.map(x=>x.name+':'+x.version), version:db.version, stores:[...db.objectStoreNames]};
  const items=t.objectStore('items');
  items.getAll().onsuccess=e=>{out.items=e.target.result.map(x=>x.id+x.tag+x.text+(x.when?x.when.getTime():''));};
  items.index('byTag').get('b').onsuccess=e=>{out.byTag=e.target.result.text;};
  items.add({tag:'c'}).onsuccess=e=>{out.nextKey=e.target.result;};
  t.objectStore('plain').get([1,'x',new Date(7)]).onsuccess=e=>{out.plain=Array.from(e.target.result);};
  t.oncomplete=()=>{db.close(); indexedDB.deleteDatabase('notes').onsuccess=()=>done(out)}};
r.onerror=()=>done('open error '+r.error)})""")
assert read=={"dbs":["notes:3"],"version":3,"stores":["items","plain"],"items":["1aeins","2bzwei5"],"byTag":"zwei","nextKey":3,"plain":[1,2,3]}, read

deleted=run("""const done=arguments[0]; indexedDB.databases().then(list=>done(list.map(x=>x.name)))""")
assert deleted==[], deleted
print("PASS: IndexedDB databases stay in the profile across restarts")
