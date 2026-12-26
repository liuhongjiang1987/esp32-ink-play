# 模块：拉取成都天气，写成板子要读的 weather.json。
# 优先 UAPI（city=成都，forecast 与 hourly 都要）。预报或逐小时被拒、为空，就改用 Open-Meteo。
# 地名固定「成都」，不跟接口返回的区县走。时间不写进这份文件，板子用自己的钟。
# 只依赖 Python 3.7 及以上的标准库。时区固定东八区，不使用 3.9 才有的 zoneinfo。
# 成功才替换旧文件，失败时留下上一份。
# 命令行仍可手工拉一次：
# python3 fetch_weather.py -o weather.json
# 日常由 serve_weather.py 在板子来读、且缓存超过 1 小时时再调用 refresh()。
import argparse
import json
import math
import sys
import urllib.error
import urllib.request
from datetime import datetime, timedelta, tzinfo
from pathlib import Path


class East8(tzinfo):
    """成都全年东八区，没有夏令时。这样 Python 3.7 也能跑。"""

    def utcoffset(self, dt):
        return timedelta(hours=8)

    def dst(self, dt):
        return timedelta(0)

    def tzname(self, dt):
        return "CST"


TZ = East8()
UAPI = "https://uapis.cn/api/v1/misc/weather?city=%E6%88%90%E9%83%BD&forecast=true&hourly=true"
OPEN_METEO = (
    "https://api.open-meteo.com/v1/forecast"
    "?latitude=30.67&longitude=104.07"
    "&current=temperature_2m,weather_code"
    "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunset"
    "&hourly=temperature_2m,weather_code"
    "&timezone=Asia%2FShanghai&forecast_days=5"
)
WEEK = "一二三四五六日"

# 文字长的放前面，避免「小雨」被「雨」先截走。图标号是和风天气那一套。
TEXT_ICONS = (
    ("雷阵雨伴有冰雹", 304),
    ("强雷阵雨", 303),
    ("雷阵雨", 302),
    ("雨夹雪", 404),
    ("晴间多云", 103),
    ("特大暴雨", 312),
    ("大暴雨", 311),
    ("暴雨", 310),
    ("冻雨", 313),
    ("小到中雨", 314),
    ("阵雨", 300),
    ("小雨", 305),
    ("中雨", 306),
    ("大雨", 307),
    ("暴雪", 403),
    ("阵雪", 407),
    ("小雪", 400),
    ("中雪", 401),
    ("大雪", 402),
    ("沙尘暴", 507),
    ("扬沙", 503),
    ("浮尘", 504),
    ("多云", 101),
    ("少云", 102),
    ("晴", 100),
    ("阴", 104),
    ("雾", 501),
    ("霾", 502),
    ("雨", 399),
    ("雪", 400),
)

# Open-Meteo 的 WMO 天气代码。文案只用点阵里已经有的字。
WMO = {
    0: ("晴", 100),
    1: ("晴", 100),
    2: ("多云", 101),
    3: ("阴", 104),
    45: ("雾", 501),
    48: ("雾", 501),
    51: ("小雨", 305),
    53: ("小雨", 305),
    55: ("小雨", 305),
    56: ("冻雨", 313),
    57: ("冻雨", 313),
    61: ("小雨", 305),
    63: ("中雨", 306),
    65: ("大雨", 307),
    66: ("冻雨", 313),
    67: ("冻雨", 313),
    71: ("小雪", 400),
    73: ("中雪", 401),
    75: ("大雪", 402),
    77: ("小雪", 400),
    80: ("阵雨", 300),
    81: ("阵雨", 300),
    82: ("大雨", 307),
    85: ("阵雪", 407),
    86: ("大雪", 402),
    95: ("雷阵雨", 302),
    96: ("雷阵雨", 304),
    99: ("雷阵雨", 304),
}


def iround(value):
    number = float(value)
    if number >= 0:
        return int(math.floor(number + 0.5))
    return int(math.ceil(number - 0.5))


def night(icon, hour):
    if hour >= 18 or hour < 6:
        if icon == 100:
            return 150
        if icon == 102:
            return 151
        if icon == 103:
            return 153
    return icon


def icon_from_text(text, hour):
    for phrase, icon in TEXT_ICONS:
        if phrase in (text or ""):
            return night(icon, hour)
    return 999


def wmo_text_icon(code, hour):
    text, icon = WMO.get(int(code), ("多云", 999))
    return text, night(icon, hour)


def fetch_json(url):
    request = urllib.request.Request(url, headers={"User-Agent": "desk-epd-weather", "Accept": "application/json"})
    with urllib.request.urlopen(request, timeout=20) as response:
        return json.load(response)


def day_name(day, today):
    if day == today:
        return "今天"
    return "周" + WEEK[day.weekday()]


def hour_label(moment):
    return f"{moment.hour}时"


def parse_clock(text):
    """接受 18:03、18:03:00，返回当天的时、分。"""
    parts = text.strip().split(":")
    return int(parts[0]), int(parts[1])


def build_hourly(now, upcoming, sunsets):
    """现在之后的整点，最多 6 格。日落若落在这些整点之间，占掉其中一格。"""
    sunset = next((item for item in sunsets if item > now), None)
    picked = []
    used = False
    for moment, temp, icon in upcoming:
        if moment <= now:
            continue
        if sunset and not used and sunset <= moment:
            picked.append({"label": "日落", "sunset": True})
            used = True
        picked.append({"label": hour_label(moment), "temperature": temp, "icon": icon})
        if len(picked) >= 6:
            break
    return picked[:6]


def assemble(now, current_temp, current_text, current_icon, today_max, today_min, days, hours, sunsets):
    tail = build_hourly(now, hours, sunsets)
    while len(tail) < 6:
        tail.append(tail[-1] if tail else {"label": hour_label(now), "temperature": current_temp, "icon": current_icon})
    return {
        "place": "成都",
        "temperature": current_temp,
        "temp_max": today_max,
        "temp_min": today_min,
        "weather": current_text,
        "weather_icon": current_icon,
        "hourly": [{"label": "现在", "temperature": current_temp, "icon": current_icon}] + tail[:6],
        "days": days[:5],
    }


def from_uapi(data, now):
    forecast = data.get("forecast") or []
    hourly = data.get("hourly_forecast") or []
    if not forecast or not hourly:
        raise ValueError("UAPI 没有 forecast 或 hourly_forecast")
    hour = now.hour
    text = data.get("weather") or "多云"
    if data.get("weather_icon") not in (None, ""):
        icon = night(int(data["weather_icon"]), hour)
    else:
        icon = icon_from_text(text, hour)
    today = now.date()
    days = []
    sunsets = []
    today_max = iround(data.get("temp_max", forecast[0]["temp_max"]))
    today_min = iround(data.get("temp_min", forecast[0]["temp_min"]))
    for item in forecast:
        day = datetime.strptime(item["date"], "%Y-%m-%d").date()
        hh, mm = parse_clock(item["sunset"])
        sunsets.append(datetime(day.year, day.month, day.day, hh, mm, tzinfo=TZ))
        day_text = item.get("weather_day") or text
        days.append({
            "name": day_name(day, today),
            "lo": iround(item["temp_min"]),
            "hi": iround(item["temp_max"]),
            "icon": icon_from_text(day_text, 12),
        })
        if day == today:
            today_max = iround(item["temp_max"])
            today_min = iround(item["temp_min"])
    hours = []
    for item in hourly:
        moment = datetime.strptime(item["time"], "%Y-%m-%d %H:%M:%S").replace(tzinfo=TZ)
        item_text = item.get("weather") or text
        hours.append((moment, iround(item["temperature"]), icon_from_text(item_text, moment.hour)))
    hours.sort(key=lambda row: row[0])
    return assemble(now, iround(data["temperature"]), text, icon, today_max, today_min, days, hours, sunsets)


def from_open_meteo(data, now):
    current = data["current"]
    text, icon = wmo_text_icon(current["weather_code"], now.hour)
    daily = data["daily"]
    today = now.date()
    days = []
    sunsets = []
    today_max = None
    today_min = None
    for index, day_text in enumerate(daily["time"]):
        day = datetime.strptime(day_text, "%Y-%m-%d").date()
        sunset = datetime.fromisoformat(daily["sunset"][index]).replace(tzinfo=TZ)
        sunsets.append(sunset)
        _, day_icon = wmo_text_icon(daily["weather_code"][index], 12)
        lo = iround(daily["temperature_2m_min"][index])
        hi = iround(daily["temperature_2m_max"][index])
        days.append({"name": day_name(day, today), "lo": lo, "hi": hi, "icon": day_icon})
        if day == today:
            today_max = hi
            today_min = lo
    if today_max is None:
        today_max = days[0]["hi"]
        today_min = days[0]["lo"]
    hours = []
    for index, stamp in enumerate(data["hourly"]["time"]):
        moment = datetime.fromisoformat(stamp).replace(tzinfo=TZ)
        _, item_icon = wmo_text_icon(data["hourly"]["weather_code"][index], moment.hour)
        hours.append((moment, iround(data["hourly"]["temperature_2m"][index]), item_icon))
    return assemble(now, iround(current["temperature_2m"]), text, icon, today_max, today_min, days, hours, sunsets)


def check(payload):
    if payload.get("place") != "成都":
        raise ValueError("地名不是成都")
    if len(payload.get("days") or []) < 5:
        raise ValueError("不足五天")
    hourly = payload.get("hourly") or []
    if len(hourly) != 7 or hourly[0].get("label") != "现在":
        raise ValueError("逐小时不是 7 格，或第一格不是现在")
    for key in ("temperature", "temp_max", "temp_min", "weather_icon"):
        if not isinstance(payload[key], int):
            raise ValueError(f"{key} 不是整数")


def write_atomic(path, payload):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    temporary.replace(path)


def pull(now):
    errors = []
    try:
        payload = from_uapi(fetch_json(UAPI), now)
        check(payload)
        return payload, "uapi"
    except (urllib.error.URLError, TimeoutError, ValueError, KeyError, json.JSONDecodeError) as exc:
        errors.append(f"UAPI：{exc}")
    try:
        payload = from_open_meteo(fetch_json(OPEN_METEO), now)
        check(payload)
        return payload, "open-meteo"
    except (urllib.error.URLError, TimeoutError, ValueError, KeyError, json.JSONDecodeError) as exc:
        errors.append(f"Open-Meteo：{exc}")
    raise RuntimeError("；".join(errors))


def refresh(output):
    """拉一次上游并覆盖 output。失败抛 RuntimeError，旧文件不动。"""
    now = datetime.now(TZ)
    payload, source = pull(now)
    write_atomic(output, payload)
    return payload, source, now


def main():
    parser = argparse.ArgumentParser(description="拉取成都天气并写成 weather.json")
    parser.add_argument("-o", "--output", default="weather.json", help="输出路径，默认当前目录的 weather.json")
    args = parser.parse_args()
    try:
        _, source, now = refresh(args.output)
    except RuntimeError as exc:
        print(f"拉取失败，保留旧文件。{exc}", file=sys.stderr)
        return 1
    print(f"{now.strftime('%Y-%m-%d %H:%M')} {source} -> {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
