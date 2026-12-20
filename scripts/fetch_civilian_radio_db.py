#!/usr/bin/env python3
"""Build the bundled civilian broadcast radio database.

Pulls UK Ofcom technical parameters, the US FCC LMS facility file, Austria RTR,
and Swiss BAKOM DAB data, then adds BBC Radio 4 long wave and a curated list of
major European stations. Writes a compact CSV under assets/civilian_radio/.

Ofcom CSVs are Latin-1 and some headers have trailing spaces. FCC facility.dat
is pipe-delimited and each line ends with |^|. FM frequencies in the FCC and
Ofcom VHF files are MHz; AM/MW frequencies are kHz.
"""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import io
import json
import os
import sys
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT_DIR = ROOT / "assets" / "civilian_radio"

OFCOM = {
    "vhf": "https://www.ofcom.org.uk/siteassets/resources/documents/spectrum/tv-transmitter-guidance/tech-parameters/txparamsvhf.csv",
    "mf": "https://www.ofcom.org.uk/siteassets/resources/documents/spectrum/tv-transmitter-guidance/tech-parameters/txparamsmf.csv",
    "dab": "https://www.ofcom.org.uk/siteassets/resources/documents/spectrum/tv-transmitter-guidance/tech-parameters/txparamsdab.csv",
}
RADIODNS_MUX = "https://www.radiodns.uk/multiplexes.json"
RADIODNS_SVC = "https://www.radiodns.uk/services.json"
RTR = "https://data.rtr.at/api/v1/tables/m-freqbuch.csv"
BAKOM = "https://www.bakom.admin.ch/dam/de/sd-web/BNNNySJ7WU1F/tdab_dvbt_daten_261027.zip"
FCC = "https://enterpriseefiling.fcc.gov/dataentry/api/download/dbfile/{date}/facility.zip"

FIELDS = [
    "country",
    "region",
    "station",
    "band",
    "freq_khz",
    "dab_block",
    "dab_eid",
    "ensemble",
    "rds_ps",
    "site",
    "lat",
    "lon",
    "source",
]

UA = "Mozilla/5.0 (compatible; nesdr-smart-v5-civilian-db/1.0)"


def http_get(url: str, timeout: int = 60) -> bytes:
    req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept": "*/*"})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def looks_like_html(data: bytes) -> bool:
    head = data[:200].lstrip().lower()
    return head.startswith(b"<!doctype") or head.startswith(b"<html") or b"just a moment" in head


def decode_latin1(data: bytes) -> str:
    return data.decode("latin-1")


def trim_header(name: str) -> str:
    return (name or "").strip()


def parse_float(text: str) -> str:
    text = (text or "").strip().replace(",", ".")
    if not text:
        return ""
    try:
        return f"{float(text):.6f}".rstrip("0").rstrip(".")
    except ValueError:
        return ""


def mhz_to_khz(text: str) -> str:
    text = (text or "").strip().replace(",", ".")
    if not text:
        return ""
    try:
        return str(int(round(float(text) * 1000.0)))
    except ValueError:
        return ""


def khz_int(text: str) -> str:
    text = (text or "").strip().replace(",", ".")
    if not text:
        return ""
    try:
        return str(int(round(float(text))))
    except ValueError:
        return ""


def dms_to_deg(text: str) -> str:
    """Parse RTR coordinates such as 012E50 25 or 47N26 09."""
    raw = (text or "").strip().upper().replace(" ", "")
    if not raw:
        return ""
    hemi = None
    for ch in ("N", "S", "E", "W"):
        if ch in raw:
            hemi = ch
            break
    if hemi is None:
        return parse_float(text)
    left, right = raw.split(hemi, 1)
    try:
        deg = float(left) if left else 0.0
        minutes = float(right[:2]) if len(right) >= 2 else 0.0
        seconds = float(right[2:]) if len(right) > 2 else 0.0
    except ValueError:
        return ""
    value = deg + minutes / 60.0 + seconds / 3600.0
    if hemi in ("S", "W"):
        value = -value
    return f"{value:.6f}".rstrip("0").rstrip(".")


def row(**kwargs) -> dict:
    out = {k: "" for k in FIELDS}
    out.update({k: "" if v is None else str(v).strip() for k, v in kwargs.items()})
    return out


def read_csv_dicts(text: str, delimiter: str = ",") -> list[dict]:
    reader = csv.reader(io.StringIO(text), delimiter=delimiter)
    try:
        header = [trim_header(h) for h in next(reader)]
    except StopIteration:
        return []
    rows = []
    for raw in reader:
        if not raw or all(not c.strip() for c in raw):
            continue
        item = {}
        for i, key in enumerate(header):
            if not key:
                continue
            item[key] = raw[i].strip() if i < len(raw) else ""
        rows.append(item)
    return rows


def load_ofcom_fm(text: str) -> list[dict]:
    out = []
    for item in read_csv_dicts(text):
        station = item.get("Station", "")
        freq = mhz_to_khz(item.get("Frequency", ""))
        if not station or not freq:
            continue
        out.append(
            row(
                country="UK",
                region=item.get("Area", ""),
                station=station,
                band="FM",
                freq_khz=freq,
                rds_ps=item.get("RDS PS", ""),
                site=item.get("Site", ""),
                lat=parse_float(item.get("Lat", "")),
                lon=parse_float(item.get("Long", "")),
                source="Ofcom",
            )
        )
    return out


def load_ofcom_am(text: str) -> list[dict]:
    out = []
    for item in read_csv_dicts(text):
        station = item.get("Station", "")
        freq = khz_int(item.get("Frequency", ""))
        if not station or not freq:
            continue
        out.append(
            row(
                country="UK",
                region=item.get("Area", ""),
                station=station,
                band="AM/MW",
                freq_khz=freq,
                site=item.get("Site", ""),
                lat=parse_float(item.get("Lat", "")),
                lon=parse_float(item.get("Long", "")),
                source="Ofcom",
            )
        )
    return out


def load_ofcom_dab(text: str) -> list[dict]:
    out = []
    for item in read_csv_dicts(text):
        ensemble = item.get("Ensemble", "")
        block = item.get("Block", "")
        freq = mhz_to_khz(item.get("Freq.", "") or item.get("Freq", ""))
        if not block or not freq:
            continue
        labels = []
        for i in range(1, 33):
            label = item.get(f"Serv Label{i}", "")
            if label:
                labels.append(label)
        if not labels:
            labels = [ensemble or item.get("Site", "") or block]
        region = item.get("Ensemble Area", "") or item.get("Transmitter Area", "")
        for label in labels:
            out.append(
                row(
                    country="UK",
                    region=region,
                    station=label,
                    band="DAB",
                    freq_khz=freq,
                    dab_block=block,
                    dab_eid=item.get("EID", ""),
                    ensemble=ensemble,
                    site=item.get("Site", ""),
                    lat=parse_float(item.get("Lat", "")),
                    lon=parse_float(item.get("Long", "")),
                    source="Ofcom",
                )
            )
    return out


def bbc_radio4_lw() -> list[dict]:
    sites = [
        ("Droitwich", "England", "52.296000", "-2.107000"),
        ("Burghead", "Scotland", "57.698000", "-3.468000"),
        ("Westerglen", "Scotland", "55.975000", "-3.817000"),
        ("Washford", "England", "51.160000", "-3.350000"),
        ("Lisnagarvey", "Northern Ireland", "54.490000", "-6.060000"),
    ]
    return [
        row(
            country="UK",
            region=region,
            station="BBC Radio 4",
            band="LW",
            freq_khz="198",
            rds_ps="",
            site=site,
            lat=lat,
            lon=lon,
            source="Ofcom",
        )
        for site, region, lat, lon in sites
    ]


def load_rtr(text: str) -> list[dict]:
    out = []
    for item in read_csv_dicts(text):
        kind = item.get("programm_typ", "")
        station = item.get("programm_liste", "")
        if not station:
            continue
        lat = dms_to_deg(item.get("funkst_nord", ""))
        lon = dms_to_deg(item.get("funkst_ost", ""))
        region = item.get("gebiet_name", "") or item.get("funkst_bundesland", "")
        site = item.get("funkst_name", "") or item.get("funkst_standort", "")
        if kind == "Analoger Hörfunk":
            freq = mhz_to_khz(item.get("funkst_frequenz", ""))
            if not freq:
                continue
            out.append(
                row(
                    country="Austria",
                    region=region,
                    station=station,
                    band="FM",
                    freq_khz=freq,
                    rds_ps=item.get("funkst_rds", ""),
                    site=site,
                    lat=lat,
                    lon=lon,
                    source="RTR",
                )
            )
        elif kind == "Digitaler Hörfunk":
            freq = mhz_to_khz(item.get("funkst_frequenz", ""))
            block = item.get("funkst_channel", "")
            # programm_liste is a pipe-separated service list on the multiplex.
            services = [s.strip() for s in station.split("|") if s.strip()] or [station]
            ensemble = item.get("funkst_name", "") or "Austria DAB"
            for svc in services:
                out.append(
                    row(
                        country="Austria",
                        region=region,
                        station=svc,
                        band="DAB",
                        freq_khz=freq,
                        dab_block=block,
                        ensemble=ensemble,
                        site=site,
                        lat=lat,
                        lon=lon,
                        source="RTR",
                    )
                )
    return out


def load_bakom(zip_bytes: bytes) -> list[dict]:
    out = []
    with zipfile.ZipFile(io.BytesIO(zip_bytes)) as zf:
        name = next((n for n in zf.namelist() if n.endswith(".csv") and "tdab_" in n), "")
        if not name:
            return out
        text = zf.read(name).decode("utf-8", errors="replace")
    for item in read_csv_dicts(text, delimiter=";"):
        ensemble = item.get("ENSEMBLE", "")
        block = item.get("BLOCK", "")
        freq = mhz_to_khz(item.get("FREQUENCE", ""))
        if not ensemble or not block or not freq:
            continue
        out.append(
            row(
                country="Switzerland",
                region=item.get("CANTON", "") or item.get("ALLOTMENT_NAME", ""),
                station=ensemble,
                band="DAB",
                freq_khz=freq,
                dab_block=block,
                ensemble=ensemble,
                site=item.get("SITE_NAME", ""),
                lat=parse_float(item.get("LATITUDE", "")),
                lon=parse_float(item.get("LONGITUDE", "")),
                source="BAKOM",
            )
        )
    return out


def load_fcc(zip_bytes: bytes) -> list[dict]:
    out = []
    with zipfile.ZipFile(io.BytesIO(zip_bytes)) as zf:
        name = next((n for n in zf.namelist() if n.endswith("facility.dat")), "")
        if not name:
            return out
        raw = zf.read(name).decode("latin-1")
    lines = raw.splitlines()
    if not lines:
        return out
    header = [trim_header(h) for h in lines[0].split("|") if trim_header(h) and trim_header(h) != "^"]
    idx = {name: i for i, name in enumerate(header)}
    needed = ("callsign", "facility_status", "frequency", "service_code", "community_served_city", "community_served_state")
    if any(k not in idx for k in needed):
        raise RuntimeError("FCC facility.dat is missing expected columns")
    for line in lines[1:]:
        if line.endswith("|^|"):
            line = line[:-3]
        elif line.endswith("|"):
            line = line[:-1]
        parts = line.split("|")
        if len(parts) <= max(idx.values()):
            continue
        if parts[idx["facility_status"]].strip() != "LICEN":
            continue
        svc = parts[idx["service_code"]].strip()
        if svc not in ("FM", "AM", "FL", "FX"):
            continue
        call = parts[idx["callsign"]].strip()
        freq_txt = parts[idx["frequency"]].strip()
        if not call or not freq_txt:
            continue
        city = parts[idx["community_served_city"]].strip()
        state = parts[idx["community_served_state"]].strip()
        region = ", ".join(p for p in (city, state) if p)
        if svc == "AM":
            band = "AM/MW"
            freq = khz_int(freq_txt)
        else:
            band = "FM"
            freq = mhz_to_khz(freq_txt)
        if not freq:
            continue
        out.append(
            row(
                country="US",
                region=region,
                station=call,
                band=band,
                freq_khz=freq,
                site=call,
                source="FCC LMS",
            )
        )
    return out


def curated_eu() -> list[dict]:
    # Major national and regional services so every listed country has stations
    # even before a live national register is imported.
    stations = [
        ("France", "Paris", "France Inter", "FM", "87800", "", "", "", "INTER", "Paris", "48.858", "2.347"),
        ("France", "Paris", "France Info", "FM", "105500", "", "", "", "INFO", "Paris", "48.858", "2.347"),
        ("France", "Paris", "France Musique", "FM", "91400", "", "", "", "MUSIQUE", "Paris", "48.858", "2.347"),
        ("France", "Paris", "France Culture", "FM", "93500", "", "", "", "CULTURE", "Paris", "48.858", "2.347"),
        ("France", "Paris", "RTL", "FM", "104300", "", "", "", "RTL", "Paris", "48.858", "2.347"),
        ("France", "Paris", "Europe 1", "FM", "104700", "", "", "", "EUROPE1", "Paris", "48.858", "2.347"),
        ("France", "Paris", "FIP", "FM", "105100", "", "", "", "FIP", "Paris", "48.858", "2.347"),
        ("France", "Paris", "RMC", "FM", "103100", "", "", "", "RMC", "Paris", "48.858", "2.347"),
        ("France", "Paris", "France Inter", "LW", "162", "", "", "", "", "Allouis", "47.170", "2.200"),
        ("France", "Paris", "FIP", "DAB", "176640", "5B", "", "Paris Etendu", "", "Paris", "48.858", "2.347"),
        ("Germany", "Berlin", "Deutschlandfunk", "FM", "97100", "", "", "", "DLF", "Berlin", "52.520", "13.405"),
        ("Germany", "Berlin", "Deutschlandfunk Kultur", "FM", "89100", "", "", "", "DLFKULT", "Berlin", "52.520", "13.405"),
        ("Germany", "Berlin", "radioeins", "FM", "95300", "", "", "", "RADIOEINS", "Berlin", "52.520", "13.405"),
        ("Germany", "Munich", "Bayern 3", "FM", "97300", "", "", "", "BAYERN3", "Munich", "48.137", "11.575"),
        ("Germany", "Cologne", "WDR 2", "FM", "100400", "", "", "", "WDR2", "Cologne", "50.938", "6.960"),
        ("Germany", "Hamburg", "NDR 2", "FM", "88300", "", "", "", "NDR2", "Hamburg", "53.551", "9.994"),
        ("Germany", "Stuttgart", "SWR3", "FM", "92800", "", "", "", "SWR3", "Stuttgart", "48.776", "9.183"),
        ("Germany", "Berlin", "Deutschlandfunk", "DAB", "178352", "5C", "", "Bundesmux", "", "Berlin", "52.520", "13.405"),
        ("Ireland", "Dublin", "RTE Radio 1", "FM", "88800", "", "", "", "RTE R1", "Dublin", "53.350", "-6.260"),
        ("Ireland", "Dublin", "RTE 2FM", "FM", "90400", "", "", "", "2FM", "Dublin", "53.350", "-6.260"),
        ("Ireland", "Dublin", "RTE lyric fm", "FM", "96500", "", "", "", "LYRIC", "Dublin", "53.350", "-6.260"),
        ("Ireland", "Dublin", "Today FM", "FM", "100500", "", "", "", "TODAY FM", "Dublin", "53.350", "-6.260"),
        ("Ireland", "Dublin", "Newstalk", "FM", "106400", "", "", "", "NEWSTALK", "Dublin", "53.350", "-6.260"),
        ("Ireland", "Dublin", "RTE Radio 1", "LW", "252", "", "", "", "", "Clarkstown", "53.460", "-6.680"),
        ("Spain", "Madrid", "RNE Radio Nacional", "FM", "88100", "", "", "", "RNE1", "Madrid", "40.417", "-3.704"),
        ("Spain", "Madrid", "Radio Clasica", "FM", "96200", "", "", "", "CLASICA", "Madrid", "40.417", "-3.704"),
        ("Spain", "Madrid", "RNE Radio 3", "FM", "94000", "", "", "", "RNE3", "Madrid", "40.417", "-3.704"),
        ("Spain", "Madrid", "Cadena SER", "FM", "105400", "", "", "", "SER", "Madrid", "40.417", "-3.704"),
        ("Spain", "Madrid", "Los 40", "FM", "93000", "", "", "", "LOS40", "Madrid", "40.417", "-3.704"),
        ("Spain", "Barcelona", "RAC 1", "FM", "102800", "", "", "", "RAC1", "Barcelona", "41.387", "2.170"),
        ("Italy", "Rome", "RAI Radio 1", "FM", "89100", "", "", "", "RAI1", "Rome", "41.903", "12.496"),
        ("Italy", "Rome", "RAI Radio 2", "FM", "91800", "", "", "", "RAI2", "Rome", "41.903", "12.496"),
        ("Italy", "Rome", "RAI Radio 3", "FM", "93400", "", "", "", "RAI3", "Rome", "41.903", "12.496"),
        ("Italy", "Milan", "Radio Deejay", "FM", "99300", "", "", "", "DEEJAY", "Milan", "45.464", "9.190"),
        ("Italy", "Rome", "RTL 102.5", "FM", "102500", "", "", "", "RTL1025", "Rome", "41.903", "12.496"),
        ("Italy", "Rome", "Radio 105", "FM", "105000", "", "", "", "105", "Rome", "41.903", "12.496"),
        ("Netherlands", "Hilversum", "NPO Radio 1", "FM", "92200", "", "", "", "RADIO1", "Hilversum", "52.223", "5.177"),
        ("Netherlands", "Hilversum", "NPO Radio 2", "FM", "92200", "", "", "", "RADIO2", "Hilversum", "52.223", "5.177"),
        ("Netherlands", "Hilversum", "NPO 3FM", "FM", "96300", "", "", "", "3FM", "Hilversum", "52.223", "5.177"),
        ("Netherlands", "Hilversum", "NPO Radio 4", "FM", "98600", "", "", "", "RADIO4", "Hilversum", "52.223", "5.177"),
        ("Netherlands", "Amsterdam", "Radio 538", "FM", "102100", "", "", "", "538", "Amsterdam", "52.370", "4.895"),
        ("Netherlands", "Hilversum", "NPO Radio 1", "DAB", "227360", "12C", "", "NPO", "", "Hilversum", "52.223", "5.177"),
        ("Belgium", "Brussels", "VRT Radio 1", "FM", "92700", "", "", "", "RADIO1", "Brussels", "50.851", "4.352"),
        ("Belgium", "Brussels", "VRT Radio 2", "FM", "100600", "", "", "", "RADIO2", "Brussels", "50.851", "4.352"),
        ("Belgium", "Brussels", "Studio Brussel", "FM", "100900", "", "", "", "STUBRU", "Brussels", "50.851", "4.352"),
        ("Belgium", "Brussels", "La Premiere", "FM", "95700", "", "", "", "LAPREM", "Brussels", "50.851", "4.352"),
        ("Belgium", "Brussels", "Classic 21", "FM", "97200", "", "", "", "CLASS21", "Brussels", "50.851", "4.352"),
        ("Belgium", "Brussels", "VRT Radio 1", "DAB", "223936", "12A", "", "VRT", "", "Brussels", "50.851", "4.352"),
        ("Poland", "Warsaw", "Polskie Radio Jedynka", "FM", "102400", "", "", "", "JEDYNKA", "Warsaw", "52.230", "21.012"),
        ("Poland", "Warsaw", "Polskie Radio Trojka", "FM", "98500", "", "", "", "TROJKA", "Warsaw", "52.230", "21.012"),
        ("Poland", "Warsaw", "RMF FM", "FM", "96500", "", "", "", "RMF FM", "Warsaw", "52.230", "21.012"),
        ("Poland", "Warsaw", "Radio ZET", "FM", "107500", "", "", "", "RADIOZET", "Warsaw", "52.230", "21.012"),
        ("Poland", "Warsaw", "Polskie Radio Jedynka", "LW", "225", "", "", "", "", "Solec Kujawski", "53.020", "18.260"),
        ("Sweden", "Stockholm", "Sveriges Radio P1", "FM", "92300", "", "", "", "P1", "Stockholm", "59.329", "18.069"),
        ("Sweden", "Stockholm", "Sveriges Radio P2", "FM", "96600", "", "", "", "P2", "Stockholm", "59.329", "18.069"),
        ("Sweden", "Stockholm", "Sveriges Radio P3", "FM", "99800", "", "", "", "P3", "Stockholm", "59.329", "18.069"),
        ("Sweden", "Stockholm", "Sveriges Radio P4", "FM", "103300", "", "", "", "P4", "Stockholm", "59.329", "18.069"),
        ("Norway", "Oslo", "NRK P1", "FM", "88900", "", "", "", "NRK P1", "Oslo", "59.914", "10.752"),
        ("Norway", "Oslo", "NRK P2", "FM", "94200", "", "", "", "NRK P2", "Oslo", "59.914", "10.752"),
        ("Norway", "Oslo", "NRK P3", "FM", "93600", "", "", "", "NRK P3", "Oslo", "59.914", "10.752"),
        ("Norway", "Oslo", "P4", "FM", "104300", "", "", "", "P4", "Oslo", "59.914", "10.752"),
        ("Denmark", "Copenhagen", "DR P1", "FM", "90900", "", "", "", "DR P1", "Copenhagen", "55.676", "12.568"),
        ("Denmark", "Copenhagen", "DR P2", "FM", "96100", "", "", "", "DR P2", "Copenhagen", "55.676", "12.568"),
        ("Denmark", "Copenhagen", "DR P3", "FM", "93900", "", "", "", "DR P3", "Copenhagen", "55.676", "12.568"),
        ("Denmark", "Copenhagen", "DR P4", "FM", "96500", "", "", "", "DR P4", "Copenhagen", "55.676", "12.568"),
        ("Denmark", "Kalundborg", "DR P4", "LW", "243", "", "", "", "", "Kalundborg", "55.680", "11.070"),
        ("Portugal", "Lisbon", "Antena 1", "FM", "95700", "", "", "", "ANTENA1", "Lisbon", "38.722", "-9.139"),
        ("Portugal", "Lisbon", "Antena 2", "FM", "94100", "", "", "", "ANTENA2", "Lisbon", "38.722", "-9.139"),
        ("Portugal", "Lisbon", "Antena 3", "FM", "100300", "", "", "", "ANTENA3", "Lisbon", "38.722", "-9.139"),
        ("Portugal", "Lisbon", "RFM", "FM", "92100", "", "", "", "RFM", "Lisbon", "38.722", "-9.139"),
        ("Portugal", "Lisbon", "Radio Renascenca", "FM", "103400", "", "", "", "RENASC", "Lisbon", "38.722", "-9.139"),
        ("Czechia", "Prague", "CRo Radiozurnal", "FM", "94100", "", "", "", "RADIOZUR", "Prague", "50.075", "14.438"),
        ("Czechia", "Prague", "CRo Dvojka", "FM", "101100", "", "", "", "DVOJKA", "Prague", "50.075", "14.438"),
        ("Czechia", "Prague", "CRo Vltava", "FM", "105000", "", "", "", "VLTAVA", "Prague", "50.075", "14.438"),
        ("Czechia", "Prague", "Evropa 2", "FM", "98800", "", "", "", "EVROPA2", "Prague", "50.075", "14.438"),
        ("Greece", "Athens", "ERA First Programme", "FM", "91800", "", "", "", "ERA1", "Athens", "37.984", "23.728"),
        ("Greece", "Athens", "ERA Second Programme", "FM", "93800", "", "", "", "ERA2", "Athens", "37.984", "23.728"),
        ("Greece", "Athens", "ERA Third Programme", "FM", "90600", "", "", "", "ERA3", "Athens", "37.984", "23.728"),
        ("Greece", "Athens", "Kosmos", "FM", "107000", "", "", "", "KOSMOS", "Athens", "37.984", "23.728"),
        ("Finland", "Helsinki", "Yle Radio 1", "FM", "87500", "", "", "", "YLE1", "Helsinki", "60.170", "24.938"),
        ("Finland", "Helsinki", "YleX", "FM", "94300", "", "", "", "YLEX", "Helsinki", "60.170", "24.938"),
        ("Finland", "Helsinki", "Yle Radio Suomi", "FM", "98100", "", "", "", "YLESUOMI", "Helsinki", "60.170", "24.938"),
        ("Finland", "Helsinki", "Radio Nova", "FM", "106200", "", "", "", "NOVA", "Helsinki", "60.170", "24.938"),
    ]
    out = []
    for country, region, station, band, freq, block, eid, ensemble, rds, site, lat, lon in stations:
        out.append(
            row(
                country=country,
                region=region,
                station=station,
                band=band,
                freq_khz=freq,
                dab_block=block,
                dab_eid=eid,
                ensemble=ensemble,
                rds_ps=rds,
                site=site,
                lat=lat,
                lon=lon,
                source="Curated EU",
            )
        )
    return out


def fetch_fcc(cache: Path | None) -> bytes:
    if cache and cache.exists():
        return cache.read_bytes()
    today = dt.datetime.now(dt.timezone.utc).date()
    last_err = None
    for delta in range(0, 6):
        day = today - dt.timedelta(days=delta)
        url = FCC.format(date=day.strftime("%m-%d-%Y"))
        try:
            data = http_get(url, timeout=120)
            if data[:2] == b"PK":
                return data
            last_err = f"{url} did not return a zip"
        except Exception as exc:  # noqa: BLE001 - surface the last download error
            last_err = f"{url}: {exc}"
    raise RuntimeError(f"FCC facility.zip unavailable: {last_err}")


def read_source(path: Path | None, url: str, binary: bool = False) -> bytes:
    if path and path.exists():
        return path.read_bytes()
    data = http_get(url, timeout=90)
    if not binary and looks_like_html(data):
        raise RuntimeError(f"{url} returned HTML instead of data")
    return data


def write_csv(path: Path, rows: list[dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="", encoding="utf-8") as fh:
        writer = csv.DictWriter(fh, fieldnames=FIELDS, lineterminator="\n")
        writer.writeheader()
        for item in rows:
            writer.writerow(item)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-dir", type=Path, help="Use previously downloaded source files")
    parser.add_argument("--out", type=Path, default=OUT_DIR / "stations.csv")
    args = parser.parse_args()
    src = args.source_dir

    def local(name: str) -> Path | None:
        if not src:
            return None
        candidate = src / name
        return candidate if candidate.exists() else None

    rows: list[dict] = []
    notes = []

    vhf = decode_latin1(read_source(local("txparamsvhf.csv"), OFCOM["vhf"]))
    mf = decode_latin1(read_source(local("txparamsmf.csv"), OFCOM["mf"]))
    dab = decode_latin1(read_source(local("txparamsdab.csv"), OFCOM["dab"]))
    rows.extend(load_ofcom_fm(vhf))
    rows.extend(load_ofcom_am(mf))
    rows.extend(load_ofcom_dab(dab))
    rows.extend(bbc_radio4_lw())
    notes.append("Ofcom UK FM/AM/DAB plus BBC Radio 4 LW 198 kHz")

    rtr = read_source(local("rtr.csv"), RTR).decode("utf-8")
    rows.extend(load_rtr(rtr))
    notes.append("Austria RTR FM and DAB")

    bakom_path = local("bakom.zip")
    bakom = bakom_path.read_bytes() if bakom_path else http_get(BAKOM, timeout=90)
    rows.extend(load_bakom(bakom))
    notes.append("Switzerland BAKOM DAB")

    fcc_path = local("facility.zip")
    rows.extend(load_fcc(fetch_fcc(fcc_path)))
    notes.append("FCC LMS licensed FM, AM, FL, FX")

    rows.extend(curated_eu())
    notes.append("Curated EU national and regional stations")

    # RadioDNS is optional enrichment. The public JSON endpoints may 404.
    radiodns = {"multiplexes": None, "services": None}
    for key, url in (("multiplexes", RADIODNS_MUX), ("services", RADIODNS_SVC)):
        try:
            body = http_get(url, timeout=30)
            if not looks_like_html(body):
                radiodns[key] = json.loads(body.decode("utf-8"))
        except Exception:
            radiodns[key] = None

    # Stable order keeps the UI and tests deterministic.
    rows.sort(key=lambda r: (r["country"], r["band"], r["station"], r["freq_khz"], r["site"]))
    write_csv(args.out, rows)

    meta = {
        "generated_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "rows": len(rows),
        "sources": notes,
        "radiodns": {k: bool(v) for k, v in radiodns.items()},
        "schema": FIELDS,
    }
    meta_path = args.out.with_name("meta.json")
    meta_path.write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    size = args.out.stat().st_size
    print(f"wrote {args.out} rows={len(rows)} bytes={size}")
    if size > 5 * 1024 * 1024:
        print("database exceeds 5 MB", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
