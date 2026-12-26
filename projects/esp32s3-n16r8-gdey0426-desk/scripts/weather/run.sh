#!/bin/sh
# 模块：按请求提供天气 JSON。缓存过期才拉上游，不再每 2 小时空转。
cd "$(dirname "$0")"
mkdir -p www
exec python3 serve_weather.py --output www/weather.json --port 8080 --max-age 3600
