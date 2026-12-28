#!/usr/bin/env python3
"""
Convert a romanized Banglish StarDict English-Bengali dictionary into
authentic Unicode Bengali script while preserving all EN: definitions
and StarDict v2.4.2 binary index compatibility.

Tier 1: Curated Unicode English->Bengali dictionaries (Ridmik/Ankur, Zaka, MinhasKamal 17k/36k/93k)
Tier 2: Inflected [baseword] headword resolution into Tier 1
Tier 3: Reverse-romanized authentic Bengali vocabulary lookup (112k+ words)
        + deterministic Banglish->Unicode Bengali phonetic fallback
"""

import csv
import json
import os
import re
import sqlite3
import struct
import sys
from collections import OrderedDict

from pathlib import Path

SRC_DIR = "/tmp/dict_src"
DICT_DIR = str(Path(__file__).resolve().parent.parent / "simulator" / "sim_sdcard" / "dict")
BASE_NAME = "English-Bengali"

BENGALI_RE = re.compile(r"[\u0980-\u09FF]")
TAG_RE = re.compile(r"\s*\([A-Z, /]+\)")


def has_bengali(s: str) -> bool:
    return bool(BENGALI_RE.search(s))


def clean_bn_item(s: str) -> str:
    s = TAG_RE.sub("", s)
    s = re.sub(r"\s+", " ", s).strip(" ,;।.-")
    return s


# Forward Bengali -> Banglish romanizer matching the style in the original .dict
BN_ROMAN_CONSONANTS = {
    "ক": "k", "খ": "kh", "গ": "g", "ঘ": "gh", "ঙ": "ng",
    "চ": "ch", "ছ": "chh", "জ": "j", "ঝ": "jh", "ঞ": "n",
    "ট": "t", "ঠ": "th", "ড": "d", "ঢ": "dh", "ণ": "n",
    "ত": "t", "থ": "th", "দ": "d", "ধ": "dh", "ন": "n",
    "প": "p", "ফ": "f", "ব": "b", "ভ": "bh", "ম": "m",
    "য": "j", "র": "r", "ল": "l", "শ": "sh", "ষ": "sh",
    "স": "sh", "হ": "h", "ড়": "r", "ঢ়": "rh", "য়": "y",
    "ৎ": "t", "ং": "ng", "ঃ": "h", "ঁ": "",
}
BN_ROMAN_VOWELS = {
    "অ": "o", "আ": "a", "ই": "i", "ঈ": "i", "উ": "u", "ঊ": "u",
    "ঋ": "ri", "এ": "e", "ঐ": "oi", "ও": "o", "ঔ": "ou",
}
BN_ROMAN_MATRAS = {
    "া": "a", "ি": "i", "ী": "i", "ু": "u", "ূ": "u",
    "ৃ": "ri", "ে": "e", "ৈ": "oi", "ো": "o", "ৌ": "ou",
}


def romanize_bn(word: str) -> list[str]:
    """Generate 1-2 likely Banglish romanizations for a Bengali word."""
    out = []
    n = len(word)
    i = 0
    while i < n:
        ch = word[i]
        if ch in BN_ROMAN_VOWELS:
            out.append(BN_ROMAN_VOWELS[ch])
            i += 1
        elif ch in BN_ROMAN_CONSONANTS:
            out.append(BN_ROMAN_CONSONANTS[ch])
            nxt = word[i + 1] if i + 1 < n else ""
            if nxt == "্":
                i += 2
            elif nxt in BN_ROMAN_MATRAS:
                out.append(BN_ROMAN_MATRAS[nxt])
                i += 2
            else:
                if i + 1 < n and word[i + 1] in BN_ROMAN_CONSONANTS:
                    out.append("o")
                i += 1
        elif ch in BN_ROMAN_MATRAS:
            out.append(BN_ROMAN_MATRAS[ch])
            i += 1
        else:
            i += 1
    r1 = "".join(out)
    variants = [r1]
    if "sh" in r1:
        variants.append(r1.replace("sh", "s"))
    if "f" in r1:
        variants.append(r1.replace("f", "ph"))
    if "bh" in r1:
        variants.append(r1.replace("bh", "v"))
    return [v for v in variants if v]


# Deterministic Banglish -> Unicode Bengali phonetic converter for rare/unseen tokens
CONS_RULES = [
    ("chh", "ছ"), ("ksh", "ক্ষ"), ("kkh", "ক্ষ"), ("sh", "শ"),
    ("kh", "খ"), ("gh", "ঘ"), ("ng", "ং"), ("ch", "চ"),
    ("jh", "ঝ"), ("th", "থ"), ("dh", "ধ"), ("ph", "ফ"),
    ("bh", "ভ"), ("rh", "ঢ়"), ("ny", "ঞ"), ("tt", "ত্ত"),
    ("dd", "দ্দ"), ("nn", "ন্ন"), ("mm", "ম্ম"), ("ll", "ল্ল"),
    ("kk", "ক্ক"), ("gg", "গ্গ"), ("pp", "প্প"), ("bb", "ব্ব"),
    ("ss", "স্স"), ("rr", "র্র"),
    ("k", "ক"), ("g", "গ"), ("c", "ক"), ("j", "জ"), ("z", "জ"),
    ("t", "ত"), ("d", "দ"), ("n", "ন"), ("p", "প"), ("f", "ফ"),
    ("b", "ব"), ("v", "ভ"), ("m", "ম"), ("y", "য়"), ("r", "র"),
    ("l", "ল"), ("s", "স"), ("h", "হ"), ("w", "ও"), ("x", "ক্স"),
    ("q", "ক"),
]
VOWEL_INIT = [
    ("oi", "ঐ"), ("ou", "ঔ"), ("aa", "আ"), ("ee", "ঈ"), ("oo", "উ"),
    ("ri", "ঋ"), ("a", "আ"), ("i", "ই"), ("u", "উ"), ("e", "এ"), ("o", "অ"),
]
VOWEL_MATRA = [
    ("oi", "ৈ"), ("ou", "ৌ"), ("aa", "া"), ("ee", "ী"), ("oo", "ু"),
    ("ri", "ৃ"), ("a", "া"), ("i", "ি"), ("u", "ু"), ("e", "ে"), ("o", "ো"),
]


def banglish_token_to_bn(tok: str, reverse_map: dict[str, str]) -> str:
    low = tok.lower()
    if low in reverse_map:
        return reverse_map[low]
    if not low.isalpha():
        return tok

    res = []
    i = 0
    n = len(low)
    prev_was_cons = False

    while i < n:
        # Try vowel first if at start or after consonant/vowel
        matched = False
        if prev_was_cons:
            for pat, matra in VOWEL_MATRA:
                if low.startswith(pat, i):
                    # Inherent 'o' inside a word is often silent/implicit unless at end
                    if pat == "o" and i + 1 < n:
                        pass
                    else:
                        res.append(matra)
                    i += len(pat)
                    prev_was_cons = False
                    matched = True
                    break
            if matched:
                continue
        else:
            for pat, vow in VOWEL_INIT:
                if low.startswith(pat, i):
                    res.append(vow)
                    i += len(pat)
                    prev_was_cons = False
                    matched = True
                    break
            if matched:
                continue

        # Try consonant
        for pat, cons in CONS_RULES:
            if low.startswith(pat, i):
                # Add hasanta for common smooth medial clusters (r/l/y/t/n)
                if prev_was_cons and pat in ("r", "l", "y", "t", "d", "k", "p", "b", "m", "n") and len(res) > 0:
                    if res[-1] not in ("ং", "ঃ", "ঁ", "ৎ", "য়") and not res[-1].endswith("্"):
                        # Keep clusters clean & readable
                        if pat in ("r", "l", "y"):
                            res.append("্")
                res.append(cons)
                i += len(pat)
                prev_was_cons = cons not in ("ং", "ঃ", "ঁ", "ৎ")
                matched = True
                break
        if not matched:
            res.append(low[i])
            i += 1
            prev_was_cons = False

    return "".join(res)


def convert_banglish_phrase(phrase: str, reverse_map: dict[str, str]) -> str:
    # Preserve punctuation and convert every ASCII alphabetic token
    parts = re.split(r"([A-Za-z]+)", phrase)
    out = []
    for p in parts:
        if p and p.isalpha():
            out.append(banglish_token_to_bn(p, reverse_map))
        else:
            out.append(p)
    return "".join(out)


def load_curated_unicode_maps():
    uni: dict[str, list[str]] = {}

    def add_entry(en: str, bn_vals):
        k = en.strip().lower()
        if not k:
            return
        lst = uni.setdefault(k, [])
        for raw in bn_vals:
            for piece in re.split(r"[,;।/]+", str(raw)):
                c = clean_bn_item(piece)
                if c and has_bengali(c) and c not in lst and len(lst) < 6:
                    lst.append(c)

    # 1. Ridmik / Ankur SQLite (highest quality concise Bangla)
    ridmik_path = os.path.join(SRC_DIR, "ridmik.sqlite")
    if os.path.exists(ridmik_path):
        db = sqlite3.connect(ridmik_path)
        for row in db.execute("SELECT * FROM words"):
            if row[1] and row[2]:
                add_entry(row[1], [row[2]])
        db.close()

    # 2. Zaka JSON (Ridmik extended)
    zaka_path = os.path.join(SRC_DIR, "zaka.json")
    if os.path.exists(zaka_path):
        z = json.loads(open(zaka_path, encoding="utf-8-sig").read())
        for k, vals in z.items():
            add_entry(k, vals if isinstance(vals, list) else [vals])

    # 3. MinhasKamal JSON (rich synonyms)
    m_path = os.path.join(SRC_DIR, "minhas.json")
    if os.path.exists(m_path):
        m = json.loads(open(m_path, encoding="utf-8-sig").read())
        for e in m:
            en = e.get("en") or ""
            vals = []
            if e.get("bn"):
                vals.append(e["bn"])
            if e.get("bn_syns"):
                vals.extend(e["bn_syns"])
            add_entry(en, vals)

    # 4. MinhasKamal 36k CSV
    m36_path = os.path.join(SRC_DIR, "minhas36.csv")
    if os.path.exists(m36_path):
        with open(m36_path, encoding="utf-8-sig", errors="replace", newline="") as f:
            for row in csv.reader(f):
                if len(row) >= 2 and row[0] and row[1]:
                    if len(row[1]) <= 90:
                        add_entry(row[0], [row[1]])

    # 5. MinhasKamal 93k CSV
    m93_path = os.path.join(SRC_DIR, "minhas93.csv")
    if os.path.exists(m93_path):
        with open(m93_path, encoding="utf-8-sig", errors="replace", newline="") as f:
            for row in csv.reader(f):
                if len(row) >= 2 and row[0] and row[1]:
                    if len(row[1]) <= 90:
                        add_entry(row[0], [row[1]])

    # Drop any empty lists
    uni = {k: v for k, v in uni.items() if v}

    # Build reverse Banglish -> authentic Bengali word lookup from curated translations + 112k wordlist
    reverse_map: dict[str, str] = {
        # High-frequency Bengali function/common words in Banglish
        "kora": "করা", "hoya": "হওয়া", "howa": "হওয়া", "dewa": "দেওয়া", "neya": "নেওয়া",
        "ekti": "একটি", "ekoti": "একটি", "ekojon": "একজন", "ekjon": "একজন",
        "manush": "মানুষ", "lok": "লোক", "bostu": "বস্তু", "jinish": "জিনিস",
        "kaj": "কাজ", "kormo": "কর্ম", "shomoy": "সময়", "din": "দিন", "rat": "রাত",
        "shomudro": "সমুদ্র", "nodi": "নদী", "pani": "পানি", "jol": "জল",
        "dol": "দল", "dharalo": "ধারালো", "chalu": "চালু", "bondho": "বন্ধ",
        "boro": "বড়", "chhoto": "ছোট", "bhalo": "ভালো", "kharap": "খারাপ",
        "notun": "নতুন", "purono": "পুরনো", "puraton": "পুরাতন",
        "porityag": "পরিত্যাগ", "tyag": "ত্যাগ", "borjito": "বর্জিত",
        "monojog": "মনোযোগ", "jotno": "যত্ন", "lokkhyo": "লক্ষ্য",
        "bhitti": "ভিত্তি", "mulobhitti": "মূলভিত্তি", "protishthan": "প্রতিষ্ঠান",
        "shongstha": "সংস্থা", "gyan": "জ্ঞান", "bodh": "বোধ", "boi": "বই",
        "pustok": "পুস্তক", "grontho": "গ্রন্থ", "shongrokkhon": "সংরক্ষণ",
        "shobdo": "শব্দ", "bhasha": "ভাষা", "desh": "দেশ", "shohor": "শহর",
        "gram": "গ্রাম", "bari": "বাড়ি", "ghor": "ঘর", "poth": "পথ", "rasta": "রাস্তা",
        "alok": "আলোক", "alo": "আলো", "ondhokar": "অন্ধকার", "akash": "আকাশ",
        "prithibi": "পৃথিবী", "jibon": "জীবন", "mrityu": "মৃত্যু", "shokti": "শক্তি",
        "prem": "প্রেম", "bhalobasha": "ভালোবাসা", "shanti": "শান্তি", "juddho": "যুদ্ধ",
        "sotto": "সত্য", "mitthya": "মিথ্যা", "sundor": "সুন্দর", "shundor": "সুন্দর",
        "shohoj": "সহজ", "kothin": "কঠিন", "proyojon": "প্রয়োজন", "byabohar": "ব্যবহার",
        "sthan": "স্থান", "jayga": "জায়গা", "onsho": "অংশ", "bhag": "ভাগ",
        "puro": "পুরো", "shompurno": "সম্পূর্ণ", "shob": "সব", "shokol": "সকল",
        "kichu": "কিছু", "onek": "অনেক", "kom": "কম", "beshi": "বেশি",
        "upor": "উপর", "niche": "নিচে", "bhitore": "ভিতরে", "baire": "বাইরে",
        "age": "আগে", "pore": "পরে", "shathe": "সাথে", "jonno": "জন্য", "theke": "থেকে",
        "ebong": "এবং", "ba": "বা", "kintu": "কিন্তু", "na": "না", "noy": "নয়",
        "tar": "তার", "amar": "আমার", "tomar": "তোমার", "amader": "আমাদের",
    }

    for vals in uni.values():
        for v in vals:
            for bw in v.split():
                bw = bw.strip(" ,;।.-()[]")
                if len(bw) >= 2 and has_bengali(bw):
                    for r in romanize_bn(bw):
                        if r not in reverse_map:
                            reverse_map[r] = bw

    wl_path = os.path.join(SRC_DIR, "bn_words112.txt")
    if os.path.exists(wl_path):
        with open(wl_path, encoding="utf-8-sig", errors="replace") as f:
            for ln in f:
                bw = ln.strip()
                if 2 <= len(bw) <= 18 and has_bengali(bw):
                    for r in romanize_bn(bw):
                        if r not in reverse_map:
                            reverse_map[r] = bw

    return uni, reverse_map


def main():
    uni, reverse_map = load_curated_unicode_maps()
    print(f"Loaded {len(uni)} curated Unicode EN->BN entries and {len(reverse_map)} reverse Banglish->BN words")

    idx_path = os.path.join(DICT_DIR, BASE_NAME + ".idx")
    dict_path = os.path.join(DICT_DIR, BASE_NAME + ".dict")
    ifo_path = os.path.join(DICT_DIR, BASE_NAME + ".ifo")

    idx_bytes = open(idx_path, "rb").read()
    dict_bytes = open(dict_path, "rb").read()

    new_dict_chunks = []
    new_idx_chunks = []
    cur_off = 0

    stats = {"total": 0, "tier1_exact": 0, "tier2_base": 0, "tier3_conv": 0, "no_bn": 0}
    pos = 0
    while pos < len(idx_bytes):
        nul = idx_bytes.index(0, pos)
        word_raw = idx_bytes[pos:nul]
        word = word_raw.decode("utf-8", errors="replace")
        off, sz = struct.unpack(">II", idx_bytes[nul + 1 : nul + 9])
        pos = nul + 9

        txt = dict_bytes[off : off + sz].decode("utf-8", errors="replace")
        lines = txt.splitlines()
        new_lines = []
        wlow = word.strip().lower()
        converted_bn = False

        for ln in lines:
            if ln.startswith("BN:"):
                converted_bn = True
                rest = ln[3:].strip()
                prefix = ""
                base_key = ""
                if rest.startswith("[") and "]" in rest:
                    rb = rest.index("]")
                    prefix = rest[: rb + 1] + " "
                    base_key = rest[1:rb].strip().lower()
                    rest_body = rest[rb + 1 :].strip()
                else:
                    rest_body = rest

                if wlow in uni:
                    new_bn = ", ".join(uni[wlow][:6])
                    new_lines.append("BN: " + new_bn)
                    stats["tier1_exact"] += 1
                elif base_key and base_key in uni:
                    new_bn = ", ".join(uni[base_key][:6])
                    new_lines.append("BN: " + prefix + new_bn)
                    stats["tier2_base"] += 1
                else:
                    conv = convert_banglish_phrase(rest_body, reverse_map)
                    new_lines.append("BN: " + prefix + conv)
                    stats["tier3_conv"] += 1
            else:
                new_lines.append(ln)

        if not converted_bn:
            # Bonus: if EN-only entry actually exists in our curated Unicode EN->BN map, add BN: line!
            if wlow in uni:
                new_lines.insert(0, "BN: " + ", ".join(uni[wlow][:6]))
                stats["tier1_exact"] += 1
            else:
                stats["no_bn"] += 1

        new_txt = "\n".join(new_lines).encode("utf-8")
        new_dict_chunks.append(new_txt)
        new_idx_chunks.append(word_raw + b"\x00" + struct.pack(">II", cur_off, len(new_txt)))
        cur_off += len(new_txt)
        stats["total"] += 1

    new_dict = b"".join(new_dict_chunks)
    new_idx = b"".join(new_idx_chunks)

    # Atomic write of upgraded Unicode Bengali StarDict pack
    with open(dict_path + ".tmp", "wb") as f:
        f.write(new_dict)
    with open(idx_path + ".tmp", "wb") as f:
        f.write(new_idx)
    ifo_txt = (
        "StarDict's dict ifo file\n"
        "version=2.4.2\n"
        f"wordcount={stats['total']}\n"
        f"idxfilesize={len(new_idx)}\n"
        "bookname=English - Bengali (Unicode)\n"
        "sametypesequence=m\n"
    )
    with open(ifo_path + ".tmp", "w", encoding="utf-8") as f:
        f.write(ifo_txt)

    os.replace(dict_path + ".tmp", dict_path)
    os.replace(idx_path + ".tmp", idx_path)
    os.replace(ifo_path + ".tmp", ifo_path)

    print("Conversion complete:", stats)
    print(f"New .dict size: {len(new_dict)/1024/1024:.2f} MB, .idx size: {len(new_idx)/1024/1024:.2f} MB")


if __name__ == "__main__":
    main()
