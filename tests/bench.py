"""Run using python tests/bench.py path/to/cloudbox[.exe]."""
import concurrent.futures
import hashlib
import json
import os
import platform
import time
from test_api import Service, MB


def run():
    service = Service()
    try:
        cookie = service.account()
        payload = os.urandom(MB)
        sha = hashlib.sha256(payload).hexdigest()
        code, result, _ = service.request(
            "/api/upload", dict(name="bench.bin", parent=0, size=MB), cookie)
        if code != 200:
            raise RuntimeError(result)
        node = json.loads(result)["id"]
        path = f"/api/chunk?id={node}&offset=0&sha={sha}"
        if service.request(path, payload, cookie)[0] != 200:
            raise RuntimeError("Upload failed")

        def download(_):
            start = time.perf_counter()
            status, body, _ = service.request(f"/api/file?id={node}", None, cookie)
            if status != 200 or body != payload:
                raise RuntimeError("Download failed or content mismatch")
            return (time.perf_counter() - start) * 1000

        print(platform.system(), platform.release(), platform.machine(),
              os.cpu_count(), "logical CPUs", "Python", platform.python_version())
        print("clients requests MiB/s median_ms p95_ms")
        for concurrency in [1, 4]:
            count = 80
            with concurrent.futures.ThreadPoolExecutor(concurrency) as pool:
                list(pool.map(download, range(8)))
                start = time.perf_counter()
                samples = sorted(pool.map(download, range(count)))
                seconds = time.perf_counter() - start
            print(concurrency, count, round(count/seconds, 2),
                  round((samples[39]+samples[40])/2, 2), round(samples[75], 2))
    finally:
        service.close()


if __name__ == "__main__":
    run()
