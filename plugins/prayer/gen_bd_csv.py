#!/usr/bin/env python3
"""
Generate offline Hanafi prayer time CSVs (Islamic Foundation Bangladesh / Karachi 18/18, Asr 2x)
for all 64 Zilas of Bangladesh, or fetch/convert official Aladhan HTTP schedules on PC.

CSV Schema (compatible with Avocado OS plugins/prayer streaming reader):
  zila,date,fajr,sunrise,dhuhr,asr,maghrib,isha
  Dhaka,01-01,05:22,06:42,12:06,15:51,17:24,18:43

Usage:
  python3 plugins/prayer/gen_bd_csv.py --out-dir plugins/prayer/data
  python3 plugins/prayer/gen_bd_csv.py --fetch-aladhan --city Dhaka --year 2027 --out dhaka_ifb.csv
  python3 plugins/prayer/gen_bd_csv.py --self-test
"""

import argparse
import csv
import datetime
import json
import math
import pathlib
import re
import sys
import urllib.parse
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent


def parse_zilas_from_header():
    hdr = ROOT / "bd_zilas.h"
    text = hdr.read_text(encoding="utf-8")
    if "kBdZilas" not in text:
        text = (ROOT.parent.parent / "avocado" / "hal" / "prayer_zilas.h").read_text(encoding="utf-8")
    divs = ["Dhaka", "Chattogram", "Rajshahi", "Khulna", "Barishal", "Sylhet", "Rangpur", "Mymensingh"]
    pat = re.compile(r'\{(\d+),\s*"([^"]+)",\s*"([^"]+)",\s*(-?\d+),\s*(-?\d+)\}')
    zilas = []
    for div_s, name, slug, lat_e4, lon_e4 in pat.findall(text):
        zilas.append({
            "division": divs[int(div_s)],
            "name": name,
            "slug": slug,
            "lat": int(lat_e4) / 10000.0,
            "lon": int(lon_e4) / 10000.0,
        })
    assert len(zilas) == 64, f"Expected 64 zilas, found {len(zilas)}"
    return zilas


def gregorian_jd(y: int, m: int, d: int) -> float:
    if m <= 2:
        y -= 1
        m += 12
    a = y // 100
    b = 2 - a + (a // 4)
    return int(365.25 * (y + 4716)) + int(30.6001 * (m + 1)) + d + b - 1524.5


def round_min(hr: float) -> int:
    return int(math.floor(hr * 60.0 + 0.5)) % 1440


def compute_hanafi_times(year: int, month: int, day: int, lat: float, lon: float,
                         tz_hours: float = 6.0, ifb_margins: bool = True):
    jd = gregorian_jd(year, month, day) + 0.5 - tz_hours / 24.0
    n = jd - 2451545.0
    g = (357.529 + 0.98560028 * n) % 360.0
    q = (280.459 + 0.98564736 * n) % 360.0
    L = (q + 1.915 * math.sin(math.radians(g)) + 0.020 * math.sin(math.radians(2.0 * g))) % 360.0
    e = 23.439 - 0.00000036 * n

    ra_deg = math.degrees(math.atan2(math.cos(math.radians(e)) * math.sin(math.radians(L)),
                                     math.cos(math.radians(L)))) % 360.0
    eqt = (q / 15.0) - (ra_deg / 15.0)
    while eqt > 12.0:
        eqt -= 24.0
    while eqt < -12.0:
        eqt += 24.0

    decl = math.asin(math.sin(math.radians(e)) * math.sin(math.radians(L)))
    dhuhr = 12.0 + tz_hours - (lon / 15.0) - eqt

    slat = math.sin(math.radians(lat))
    clat = math.cos(math.radians(lat))
    sdecl = math.sin(decl)
    cdecl = math.cos(decl)
    denom = clat * cdecl

    def hour_angle(alt_sin: float) -> float:
        c = max(-1.0, min(1.0, (alt_sin - slat * sdecl) / denom))
        return math.degrees(math.acos(c)) / 15.0

    t_fajr = hour_angle(-math.sin(math.radians(18.0)))
    t_sun = hour_angle(-math.sin(math.radians(0.833)))
    t_isha = hour_angle(-math.sin(math.radians(18.0)))

    asr_alt = math.atan(1.0 / (2.0 + math.tan(abs(math.radians(lat) - decl))))
    t_asr = hour_angle(math.sin(asr_alt))

    mins = [
        round_min(dhuhr - t_fajr),
        round_min(dhuhr - t_sun),
        round_min(dhuhr),
        round_min(dhuhr + t_asr),
        round_min(dhuhr + t_sun),
        round_min(dhuhr + t_isha),
    ]
    if ifb_margins:
        mins[0] = (mins[0] + 2) % 1440
        mins[2] = (mins[2] + 1) % 1440
        mins[4] = (mins[4] + 2) % 1440
    return mins


def fmt_hhmm(m: int) -> str:
    return f"{m // 60:02d}:{m % 60:02d}"


def build_year_rows(zila, year: int, ifb_margins: bool = True):
    rows = []
    cur = datetime.date(year, 1, 1)
    end = datetime.date(year, 12, 31)
    while cur <= end:
        mins = compute_hanafi_times(cur.year, cur.month, cur.day, zila["lat"], zila["lon"], 6.0, ifb_margins)
        rows.append(f"{zila['name']},{cur.month:02d}-{cur.day:02d}," + ",".join(fmt_hhmm(x) for x in mins))
        cur += datetime.timedelta(days=1)
    return rows


def fetch_aladhan_csv(city: str, year: int, out_path: pathlib.Path):
    rows = [["zila", "date", "fajr", "sunrise", "dhuhr", "asr", "maghrib", "isha"]]
    for m in range(1, 13):
        url = (f"https://api.aladhan.com/v1/calendarByCity/{year}/{m}"
               f"?city={urllib.parse.quote(city)}&country=Bangladesh&method=1&school=1")
        with urllib.request.urlopen(url, timeout=15) as resp:
            payload = json.loads(resp.read().decode("utf-8"))
        for day_obj in payload.get("data", []):
            g = day_obj["date"]["gregorian"]
            t = day_obj["timings"]
            mmdd = f"{int(g['month']['number']):02d}-{int(g['day']):02d}"
            clean = lambda s: s.split(" ")[0].strip()[:5]
            rows.append([city, mmdd, clean(t["Fajr"]), clean(t["Sunrise"]),
                         clean(t["Dhuhr"]), clean(t["Asr"]), clean(t["Maghrib"]), clean(t["Isha"])])
    with out_path.open("w", encoding="utf-8", newline="") as fh:
        csv.writer(fh).writerows(rows)
    print(f"Saved {len(rows) - 1} rows from Aladhan to {out_path}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out-dir", type=pathlib.Path, default=ROOT / "data")
    ap.add_argument("--year", type=int, default=2028)  # leap year includes 02-29
    ap.add_argument("--raw", action="store_true", help="Omit IFB safety margins")
    ap.add_argument("--fetch-aladhan", action="store_true")
    ap.add_argument("--city", default="Dhaka")
    ap.add_argument("--out", type=pathlib.Path)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    zilas = parse_zilas_from_header()

    if args.self_test:
        for z in zilas:
            for (mo, dy) in [(1, 1), (3, 21), (6, 21), (9, 23), (12, 21)]:
                t = compute_hanafi_times(2027, mo, dy, z["lat"], z["lon"], 6.0, True)
                assert t[0] < t[1] < t[2] < t[3] < t[4] < t[5], f"Invalid ordering {z['name']} {mo}-{dy}: {t}"
        dh = compute_hanafi_times(2027, 1, 1, 23.8103, 90.4125, 6.0, True)
        print(f"self-test OK: 64 zilas validated (Dhaka Jan 1 IFB: {[fmt_hhmm(x) for x in dh]})")
        return

    if args.fetch_aladhan:
        out_f = args.out or pathlib.Path(f"{args.city.lower()}_{args.year}.csv")
        fetch_aladhan_csv(args.city, args.year, out_f)
        return

    args.out_dir.mkdir(parents=True, exist_ok=True)
    header = "zila,date,fajr,sunrise,dhuhr,asr,maghrib,isha\n"
    idx_lines = ["division,zila,slug,lat,lon\n"]
    for z in zilas:
        idx_lines.append(f"{z['division']},{z['name']},{z['slug']},{z['lat']:.4f},{z['lon']:.4f}\n")
        rows = build_year_rows(z, args.year, not args.raw)
        (args.out_dir / f"{z['slug']}.csv").write_text(header + "\n".join(rows) + "\n", encoding="utf-8")
    (args.out_dir / "zilas_bd.csv").write_text("".join(idx_lines), encoding="utf-8")
    print(f"Generated 64 zila CSVs ({args.year}, leap-complete 366d) + zilas_bd.csv in {args.out_dir}")


if __name__ == "__main__":
    main()
