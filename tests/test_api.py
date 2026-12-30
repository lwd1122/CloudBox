"""End-to-end tests against the real executable. No third-party Python packages."""
import concurrent.futures as cf
import hashlib
import http.client
import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from urllib.parse import urlencode

EXE = Path(sys.argv.pop(1)).resolve() if len(sys.argv)>1 else Path("build/cloudbox").resolve()
MB = 1024*1024

class Service:
    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        with socket.socket() as s:
            s.bind(("127.0.0.1",0))
            self.port = s.getsockname()[1]
        self.start()

    def start(self):
        self.proc = subprocess.Popen([str(EXE),"--port",str(self.port)],cwd=self.tmp.name,
                                     stdout=subprocess.DEVNULL)
        for _ in range(100):
            if self.proc.poll() is not None:
                raise RuntimeError("server exited early")
            try:
                if self.request("/health")[0]==200:
                    return
            except OSError:
                time.sleep(.05)
        raise RuntimeError("server failed to start")

    def stop(self):
        self.proc.terminate()
        self.proc.wait(10)

    def close(self):
        self.stop()
        self.tmp.cleanup()

    def request(self,path,data=None,cookie="",headers=None):
        conn = http.client.HTTPConnection("127.0.0.1",self.port,timeout=15)
        h={"Cookie":cookie,"X-CloudBox":"1"}
        if headers: h.update(headers)
        try:
            conn.request("GET" if data is None else "POST",path,
                         urlencode(data) if isinstance(data,dict) else data,h)
            res=conn.getresponse()
            return res.status,res.read(),res.headers
        finally:
            conn.close()

    def account(self,name="alice",login=False):
        code,body,h=self.request("/api/"+("login" if login else "register"),
                        dict(username=name,password="Testing_12345"))
        if code!=200: raise AssertionError((code,body))
        return h["Set-Cookie"].split(";")[0]

class CloudBox(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.s=Service()
        cls.a=cls.s.account()
        cls.b=cls.s.account("bob")

    @classmethod
    def tearDownClass(cls):
        cls.s.close()

    def api(self,path,data=None,code=200,cookie=None,headers=None):
        status,body,_=self.s.request("/api/"+path,data,self.a if cookie is None else cookie,headers)
        self.assertEqual(status,code,(path,body[:100]))
        return json.loads(body)

    def create(self,name,size=0,parent=0):
        return self.api("upload",dict(size=size,name=name,parent=parent))["id"]

    def chunk(self,i,off,body,code=200,sha=None,cookie=None):
        sha=sha or hashlib.sha256(body).hexdigest()
        return self.api(f"chunk?id={i}&offset={off}&sha={sha}",body,code,cookie)

    def action(self,i,verb,code=200,cookie=None,**kw):
        return self.api("action",dict(op=verb,id=i,**kw),code,cookie)

    def test_auth(self):
        self.api("state",cookie="",code=401)
        self.api("login",dict(username="alice",password="wrongpass"),401)
        self.api("register",dict(username="Alice",password="Testing_12345"),409)
        token=self.s.account(login=True)
        self.api("logout",{},cookie=token)
        self.api("state",cookie=token,code=401)
        self.api("mkdir",dict(name="forbidden",parent=0),403,headers={"X-CloudBox":"0"})

    def test_resume_after_crash_and_range(self):
        data=os.urandom(2*MB+313)
        i=self.create("样本.bin",len(data))
        self.chunk(i,0,data[:MB],422,"ff")
        self.chunk(i,0,data[:MB])
        self.chunk(i,0,data[:MB],409)
        self.api(f"file?id={i}",code=404)
        self.s.stop()
        self.s.start()
        status=self.api(f"status?id={i}")
        self.assertEqual(status["received"],MB)
        self.assertEqual(status["hashes"],[hashlib.sha256(data[:MB]).hexdigest()])
        self.chunk(i,MB,data[MB:2*MB])
        self.chunk(i,2*MB,data[2*MB:])
        path=f"/api/file?id={i}"
        self.assertEqual(self.s.request(path,None,self.a)[1],data)
        for spec,want in [(f"{MB-3}-{MB+7}",data[MB-3:MB+8]),("-15",data[-15:]),("9-",data[9:])]:
            code,body,h=self.s.request(path,None,self.a,{"Range":"bytes="+spec})
            self.assertEqual(code,206)
            self.assertEqual(body,want)
            self.assertIn("Content-Range",h)
        self.assertEqual(self.s.request(path,None,self.a,{"Range":"bytes=99999999-"})[0],416)

    def test_isolation_and_revocation(self):
        i=self.create("private.txt",3)
        self.chunk(i,0,b"abc",404,cookie=self.b)
        self.chunk(i,0,b"abc")
        self.api(f"file?id={i}",code=404,cookie=self.b)
        self.action(i,"trash",404,self.b)
        self.action(i,"share",hours=1)
        node=next(n for n in self.api("state")["nodes"] if n["id"]==i)
        path="/s/"+node["link"]
        self.assertEqual(self.s.request(path)[1],b"abc")
        self.action(i,"revoke")
        self.assertEqual(self.s.request(path)[0],404)

    def test_management(self):
        folder=self.api("mkdir",dict(name="简历",parent=0))["id"]
        i=self.create("empty.md",parent=folder)
        self.action(folder,"trash",409)
        self.action(i,"favorite")
        self.action(i,"rename",name="新文件.md")
        self.action(i,"move",parent=0)
        self.action(folder,"trash")
        self.action(folder,"purge")
        self.action(i,"trash")
        self.api(f"file?id={i}",code=404)
        self.action(i,"restore")
        self.assertEqual(self.s.request(f"/api/file?id={i}",None,self.a)[:2],(200,b""))
        self.action(i,"trash")
        self.action(i,"purge")
        self.action(i,"restore",404)
        self.assertTrue(self.api("state")["events"])

    def test_share_expiration(self):
        i = self.create("expires.txt")
        self.action(i, "share", hours=24)
        def link():
            return next(n["link"] for n in self.api("state")["nodes"] if n["id"] == i)
        url = "/s/" + link()
        self.assertEqual(self.s.request(url)[0], 200)
        # Expire the fixture without changing the system clock.
        db = sqlite3.connect(Path(self.s.tmp.name) / "cloudbox.db")
        try:
            db.execute("UPDATE shares SET expires=0 WHERE node=?", (i,))
            db.commit()
        finally:
            db.close()
        self.assertIsNone(link())
        self.assertEqual(self.s.request(url)[0], 404)

    def test_restore_conflict(self):
        folder = self.api("mkdir", dict(name="History", parent=0))["id"]
        old = self.create("A + B & 10%.txt", parent=folder)
        self.action(old, "trash")
        self.action(folder, "trash")
        self.action(folder, "purge")
        new = self.create("a + b & 10%.txt")
        self.action(old, "restore", 409)
        self.action(new, "rename", name="backup.txt")
        self.action(old, "restore")
        node = next(n for n in self.api("state")["nodes"] if n["id"] == old)
        self.assertEqual((node["parent"], node["name"]), (0, "A + B & 10%.txt"))

    def test_validation(self):
        for name in ["..","a/b","a\\b","x\n",""]:
            self.api("mkdir",dict(name=name,parent=0),400)
        self.api("upload",dict(size=2**34,name="big",parent=0),400)
        self.api("mkdir",dict(name="test",parent=567898),404)
        for j in range(2):
            self.create(f"quota{j}",2**32)
        self.api("upload",dict(size=2**32,name="quota3",parent=0),413)

    def test_race(self):
        i=self.create("race",MB)
        data=os.urandom(MB)
        url=f"/api/chunk?id={i}&offset=0&sha="+hashlib.sha256(data).hexdigest()
        with cf.ThreadPoolExecutor(max_workers=6) as pool:
            codes=list(pool.map(lambda _:self.s.request(url,data,self.a)[0],range(6)))
        self.assertEqual(sorted(codes),[200]+[409]*5)
        self.assertEqual(self.s.request(f"/api/file?id={i}",None,self.a)[1],data)

if __name__=="__main__":
    unittest.main(verbosity=2)
