#!/usr/bin/env bash
# 临时用本机 HTTP 提供「已按 LTX 自然序」的 published，供板子同步。
# 用法：先改 wifi_local.h 的 PF_NAS_BASE_URL 为本机 IP:8765，烧录后执行本脚本。
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PUB="${1:-$ROOT/assets/published}"
PORT="${PORT:-8765}"
cd "$PUB"
echo "serving $PUB on 0.0.0.0:$PORT"
exec python3 -m http.server "$PORT" --bind 0.0.0.0
