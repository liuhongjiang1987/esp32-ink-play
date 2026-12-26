# 模块：按请求提供 desk-epd 的 weather.json。
# 缓存未满 max-age（默认 3600 秒）时直接返回磁盘上的文件，不访问外网。
# 缓存缺失或过期时调用 fetch_weather.refresh()；拉取失败则退回上一份。
# 只依赖 Python 3.7 及以上的标准库。
# 例如：
# python3 serve_weather.py --output weather.json --port 8088
from __future__ import annotations

import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse

import fetch_weather

JSON_PATHS = {"/weather.json", "/desk-epd/weather.json"}


class WeatherStore:
    """一份天气缓存。同一时刻只允许一次上游拉取。"""

    def __init__(self, path, max_age):
        self.path = Path(path)
        self.max_age = max_age
        self.lock = threading.Lock()

    def age_seconds(self):
        if not self.path.is_file():
            return None
        return max(0.0, time.time() - self.path.stat().st_mtime)

    def read_bytes(self):
        return self.path.read_bytes()

    def get(self):
        """返回 (状态说明, JSON 字节)。没有可读文件时抛 FileNotFoundError。"""
        with self.lock:
            age = self.age_seconds()
            if age is not None and age < self.max_age:
                return "cache age=%.0fs" % age, self.read_bytes()
            try:
                _, source, _ = fetch_weather.refresh(self.path)
                return "refresh %s" % source, self.read_bytes()
            except (RuntimeError, OSError, ValueError) as exc:
                if self.path.is_file():
                    return "stale fallback: %s" % exc, self.read_bytes()
                raise FileNotFoundError(str(exc))


def make_handler(store):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            sys.stderr.write("%s - %s\n" % (self.log_date_time_string(), fmt % args))

        def do_GET(self):
            path = urlparse(self.path).path
            if path == "/health":
                body = b'{"ok":true}\n'
                self._send(200, "application/json; charset=utf-8", body)
                return
            if path not in JSON_PATHS:
                self.send_error(404, "Not Found")
                return
            try:
                note, body = store.get()
            except FileNotFoundError as exc:
                payload = json.dumps({"error": str(exc)}, ensure_ascii=False).encode("utf-8")
                self._send(503, "application/json; charset=utf-8", payload)
                sys.stderr.write("天气不可用：%s\n" % exc)
                return
            sys.stderr.write("%s %s\n" % (path, note))
            self._send(200, "application/json; charset=utf-8", body)

        def do_HEAD(self):
            path = urlparse(self.path).path
            if path == "/health":
                self._send(200, "application/json; charset=utf-8", b"", head=True)
                return
            if path not in JSON_PATHS:
                self.send_error(404, "Not Found")
                return
            try:
                _, body = store.get()
            except FileNotFoundError:
                self._send(503, "application/json; charset=utf-8", b"", head=True)
                return
            self._send(200, "application/json; charset=utf-8", body, head=True)

        def _send(self, code, content_type, body, head=False):
            self.send_response(code)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            if not head:
                self.wfile.write(body)

    return Handler


def main():
    parser = argparse.ArgumentParser(description="按请求刷新并提供 weather.json")
    parser.add_argument("--output", default="weather.json", help="缓存文件路径")
    parser.add_argument("--bind", default="0.0.0.0", help="监听地址")
    parser.add_argument("--port", type=int, default=8088, help="监听端口")
    parser.add_argument("--max-age", type=int, default=3600, help="缓存有效秒数，默认 3600")
    args = parser.parse_args()

    store = WeatherStore(args.output, args.max_age)
    server = ThreadingHTTPServer((args.bind, args.port), make_handler(store))
    print(
        "天气服务 http://%s:%d/weather.json  缓存 %s  有效 %d 秒"
        % (args.bind, args.port, store.path, store.max_age),
        flush=True,
    )
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n停止", flush=True)
        return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
