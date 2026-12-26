# 天气服务

给桌面墨水屏准备 `weather.json`。脚本只依赖 Python 3.7 及以上的标准库，不需要 API Key。

板子进入天气页才来读。缓存未满 1 小时时直接返回上一份，过期才拉上游。优先用 UAPI 的成都天气；失败时改用 Open-Meteo。

## 启动

在一台和墨水屏同一局域网、并且能上网的电脑或 NAS 上：

```bash
cd scripts/weather
python3 serve_weather.py --output ./weather.json --bind 0.0.0.0 --port 8088
```

也可以：

```bash
python3 fetch_weather.py -o weather.json
python3 -m http.server 8088
```

第一种方式会在板子来读时按需刷新。第二种方式只提供你手工拉下来的那一份。

Docker 可用本目录的 `docker-compose.yml` 和 `run.sh`。容器默认端口是 8080，板子地址要改成对应端口。

## 接到板子

1. 在运行服务的机器上查局域网 IP。
2. 浏览器打开 `http://<这台机器的IP>:8088/weather.json`，确认能看到 JSON。
3. 把这个地址写进 `main/wifi_local.h` 的 `DESK_WEATHER_URL`。
4. 重新编译烧录，或至少保证板上固件用的是这份配置。

服务和板子必须在同一局域网。不要把这个端口直接暴露到公网。
