#!/usr/bin/env python3
"""Makes /places.idx, the index behind `/` on the Cardputer, from OpenStreetMap.

  osmium tags-filter -R planet.osm.pbf n/place n/railway=station n/natural=peak -o places.osm.pbf
  osmium cat places.osm.pbf -f opl | tools/make-places.py places.idx \\
      --importance wikimedia-importance.csv.gz --regions ne_10m_admin_1_states_provinces.shp

--importance  decides which of many places of a name comes first. The file Nominatim uses:
              https://nominatim.org/data/wikimedia-importance.csv.gz
--regions     tells them apart ("Springfield, Illinois, US"). Natural Earth, needs geopandas
--gazetteer   places.parquet and names.parquet of https://huggingface.co/datasets/yuiseki/wikidata-gazetteer
              (CC0, needs duckdb): airports and sights, and names OpenStreetMap does not have
--abr         the parquet files of https://huggingface.co/datasets/yuiseki/abr-src-2026-09 (CC BY 4.0,
              needs duckdb): every town area of Japan with its reading. The keyboard has no kanji
--min-score   leaves out what is less important, for a small card (0 to 255)

Names in other scripts can be found by their Latin spelling if `anyascii` is installed.
The layout of the file is described in src/place_index.h.
"""
import argparse, csv, gzip, math, re, struct, sys, unicodedata

BLOCK, KEY = 2048, 24
KINDS = ["country", "state", "city", "town", "village", "suburb", "quarter", "hamlet", "island", "station", "peak", "airport", ""]
PLACE = {"country": 0, "state": 1, "region": 1, "province": 1, "city": 2, "town": 3, "village": 4, "suburb": 5, "borough": 5,
         "quarter": 6, "neighbourhood": 6, "hamlet": 7, "island": 8, "archipelago": 8, "islet": 8}
#        what a place without an entry in Wikipedia is worth, and what is added to one that has
BASE = [.80, .55, .42, .32, .22, .24, .17, .10, .18, .26, .15, .30, .15]
BONUS = [.15, .05, .08, .04, 0, 0, 0, 0, 0, 0, -.05, 0, -.08]

try:
    from anyascii import anyascii
except ImportError:
    anyascii = None

KANA = dict(zip(
    "あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわゐゑをんがぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽぁぃぅぇぉゔ",
    "a i u e o ka ki ku ke ko sa shi su se so ta chi tsu te to na ni nu ne no ha hi fu he ho ma mi mu me mo ya yu yo ra ri ru re ro wa i e o n "
    "ga gi gu ge go za ji zu ze zo da ji zu de do ba bi bu be bo pa pi pu pe po a i u e o vu".split()))


def romaji(text):
    """Hepburn, every kana as written: とうきょう -> toukyou. None: not all kana"""
    s = "".join(chr(ord(c) - 0x60) if "ァ" <= c <= "ヴ" else c for c in text)
    out, double = "", False
    for c in s:
        if c in " 　・-": continue
        if c.isdecimal(): out += str(int(c)); continue        # 北１６条西, キタ１６ジョウニシ
        if c == "っ": double = True; continue
        if c == "ー": out += out[-1:] if out[-1:] in "aiueo" else ""; continue
        if c in "ゃゅょ":
            v = {"ゃ": "a", "ゅ": "u", "ょ": "o"}[c]
            if not out.endswith("i"): return None
            out = out[:-1]
            out += v if out.endswith(("sh", "ch", "j")) else "y" + v
            continue
        r = KANA.get(c)
        if not r: return None
        if double: r = ("t" if r.startswith("ch") else r[0]) + r; double = False
        out += r
    return out if re.search("[a-z]", out) else None


def short_vowels(r):
    """As on signs: toukyou -> tokyo, oosaka -> osaka"""
    return re.sub(r"uu", "u", re.sub(r"o[uo]", "o", r))


SPECIAL = str.maketrans({"ß": "ss", "æ": "ae", "Æ": "Ae", "œ": "oe", "Œ": "Oe", "ø": "o", "Ø": "O", "đ": "d", "Đ": "D", "ð": "d", "Ð": "D", "þ": "th",
                         "Þ": "Th", "ł": "l", "Ł": "L", "ı": "i", "ħ": "h", "Ħ": "H", "ʻ": "'", "ʼ": "'", "’": "'", "‘": "'", "–": "-", "ə": "a", "Ə": "A"})


def fold(s):
    return "".join(c for c in unicodedata.normalize("NFKD", s.translate(SPECIAL)) if not unicodedata.combining(c))


def normalise(s):
    return re.sub(r"[^a-z0-9]", "", fold(s).lower())[:KEY]


def is_ascii(s): return s.isascii()
def has_kanji(s): return any("\u3400" <= c <= "\u9fff" for c in s)


def latin_of(name, country):
    """A Latin spelling of a name in another script, or None"""
    f = fold(name)
    if is_ascii(f): return f
    r = romaji(name)
    if r: return short_vowels(r).capitalize()
    # Kanji are read as Chinese, which is wrong in Japan
    if anyascii and not (has_kanji(name) and country not in ("CN", "TW", "HK", "MO", "SG")): return anyascii(name).strip() or None
    return None


def names(tags, country):
    """(what to show in Latin letters, what to show in Japanese, keys to find it by)"""
    name = tags.get("name", "")
    shown = None
    for k in ("name:en", "int_name", "name:ja-Latn", "name:ja_rm", "name:latin"):
        if tags.get(k) and is_ascii(fold(tags[k])): shown = fold(tags[k]); break
    kana = romaji(tags.get("name:ja-Hira") or tags.get("name:ja_kana") or tags.get("name:ja-Hrkt") or tags.get("name:ja_hira") or tags.get("name:ja-Kana") or "")
    if not shown and kana: shown = short_vowels(kana).capitalize()
    if not shown: shown = latin_of(name, country)
    if not shown: return None
    shown = shown[:1].upper() + shown[1:]
    ja = tags.get("name:ja") or (name if country == "JP" or kana or romaji(name) else "")
    if ja == shown: ja = ""
    keys = {normalise(shown)}
    if kana: keys |= {normalise(kana), normalise(short_vowels(kana))}
    for k in ("name", "name:en", "int_name", "alt_name", "alt_name:en", "official_name:en", "short_name"):
        for part in tags.get(k, "").split(";"):
            if part and is_ascii(fold(part)): keys.add(normalise(part))
    for t in (latin_of(name, country), romaji(name), romaji(ja)):
        if t: keys.add(normalise(t))
    return shown, ja, {k for k in keys if k}


def kind_of(tags):
    k = PLACE.get(tags.get("place"))
    if k is not None and not (tags["place"] == "islet" and "wikidata" not in tags): return k
    if tags.get("railway") == "station": return 9
    if tags.get("natural") == "peak" and "wikidata" in tags: return 10
    return None


def score_of(kind, importance, population):
    pop = .012 * math.log10(population) if population > 0 else 0
    s = BASE[kind] + 2 * pop if importance is None else max(importance + BONUS[kind], BASE[kind] * .8) + pop
    return max(0, min(255, round(s * 230)))


def read_opl(lines):
    """(tags, lat, lon) of every node with a name"""
    unescape = lambda s: re.sub(r"%([0-9a-fA-F]+)%", lambda m: chr(int(m[1], 16)), s)
    for line in lines:
        if line[0] != "n" or "name" not in line: continue
        t = x = y = None
        for f in line.rstrip("\n").split(" "):
            if f[:1] == "T": t = f[1:]
            elif f[:1] == "x": x = f[1:]
            elif f[:1] == "y": y = f[1:]
        if not (t and x and y): continue
        tags = dict(kv.split("=", 1) for kv in t.split(",") if "=" in kv)
        if "%" in t: tags = {unescape(k): unescape(v) for k, v in tags.items()}
        if "name" in tags: yield tags, float(y), float(x)


def cut(s, n):
    b = s.encode()[:n]
    return b.decode("utf8", "ignore").encode()


def text(b): return bytes([len(b)]) + b
def i24(v): return struct.pack("<i", max(-8388607, min(8388607, round(v * 8388607))))[:3]


def write_index(out, entries, regions):
    """entries: sorted (key, score, kind, region, lat, lon, Latin, Japanese). regions: (Latin, Japanese)"""
    out.write(b"\0" * 32)
    blocks = 0

    def pack(level, items):                  # items: (key, score, bytes). Returns the same for the level above
        nonlocal blocks
        up, buf, count, first, best = [], [], 0, None, 0
        size = 2
        def flush():
            nonlocal blocks, buf, count, size
            if count:
                out.write((bytes([level, count]) + b"".join(buf)).ljust(BLOCK, b"\0"))
                up.append((first, best, bytes([best]) + struct.pack("<I", blocks) + text(first.encode())))
                blocks += 1
            buf, count, size = [], 0, 2
        for key, score, b in items:
            if size + len(b) > BLOCK or count == 255: flush()
            if not count: first, best = key, 0
            buf.append(b); count += 1; size += len(b); best = max(best, score)
        flush()
        return up

    n = 0
    def leaves():
        nonlocal n
        for key, score, kind, region, lat, lon, latin, ja in entries:
            n += 1
            yield key, score, bytes([score, kind]) + struct.pack("<H", region) + i24(lat / 90) + i24(lon / 180) + text(key.encode()) + text(cut(latin, 47)) + text(cut(ja, 47))
    up, level = pack(0, leaves()), 1
    while len(up) > 1: up = pack(level, up); level += 1
    at, data = [], b""
    for latin, ja in regions:
        at.append(4 * len(regions) + len(data)); data += text(cut(latin, 60)) + text(cut(ja, 60))
    where = out.tell()
    out.write(struct.pack("<%dI" % len(at), *at) + data)
    out.seek(0)
    out.write(b"TPI1" + struct.pack("<IIIIH", blocks, blocks - 1, n, where, len(regions)))
    return blocks


AIRPORTS = {"Q1248784", "Q644371", "Q94993988", "Q62447", "Q20977786", "Q15310171", "Q695850"}
CLASSES = {"Q8502": 10, "Q23442": 8, "Q55488": 9, "Q54114": None, "Q79007": None}      # None: a street is no sight


def read_gazetteer(folder, min_links, have):
    """Names for the items in `have`, and every other item that enough Wikipedias write about.
    qid -> ({"en":, "ja":, "other": [..]}, lat, lon, country, kind, population)"""
    import duckdb
    c = duckdb.connect(); c.execute("set threads=2; set memory_limit='3GB'; set preserve_insertion_order=false")
    c.execute("create table have(qid varchar)"); c.register("h", __import__("pandas").DataFrame({"qid": sorted(have)})); c.execute("insert into have select qid from h")
    c.execute(f"create table p as select qid, lat, lon, instance_of, population from '{folder}/places.parquet' where lat is not null and (sitelinks >= {min_links} or qid in (select qid from have))")
    out = {}
    for q, lat, lon, cls, pop in c.execute("select * from p").fetchall():
        cls = cls or []
        kind = 11 if AIRPORTS & set(cls) else next((CLASSES[x] for x in cls if x in CLASSES), 12)
        if kind is not None or q in have: out[q] = [{"other": []}, lat, lon, kind, int(pop or 0)]
    for q, lang, label, name in c.execute(f"select qid, lang, kind = 'label', name from '{folder}/names.parquet' semi join p using (qid) where (kind = 'label' and lang in ('en', 'ja', 'mul', 'fr', 'de', 'es')) or (lang in ('en', 'ja') and length(name) < 25)").fetchall():
        if q not in out: continue
        n = out[q][0]
        if label and lang in ("en", "ja"): n[lang] = name
        elif label and lang == "mul": n["mul"] = name
        elif label: n.setdefault("any", name)
        elif len(n["other"]) < 8: n["other"].append(name)
    return out


def tags_of(g):
    """The names of an item as if it had been tagged in OpenStreetMap"""
    n, t = g[0], {}
    en = next((n[k] for k in ("en", "mul", "any") if n.get(k) and is_ascii(fold(n[k]))), None)
    if en: t["name:en"] = en
    if n.get("ja"): t["name:ja"] = n["ja"]
    t["alt_name"] = ";".join(x for x in n["other"] if is_ascii(fold(x)))
    kana = next((x for x in [n.get("ja", "")] + n["other"] if romaji(x)), None)
    if kana: t["name:ja-Hira"] = kana
    return t


DIGITS = {c: i for i, c in enumerate("〇一二三四五六七八九")}


def number(s):
    """十二 -> 12, １２ -> 12"""
    if s.isdecimal(): return int(s)
    tens, _, ones = s.rpartition("十") if "十" in s else ("", "", s)
    return 10 * (DIGITS.get(tens, 1) if "十" in s else 0) + DIGITS.get(ones, 0)


def town_name(s):
    """(the town area, number of its block): 大字梅田 -> 梅田, 0. 本町二丁目 -> 本町, 2"""
    s = re.sub("^(大字|字)", "", s)
    m = re.fullmatch("(.+?)([〇一二三四五六七八九十]+|[0-9０-９]+)丁目", s)
    return (m[1], number(m[2])) if m else (s, 0)


class Towns:
    """Town areas by name, for the places that say neither how they are read nor which city they are in"""
    def __init__(self, towns):
        self.by = {}
        for name, kana, lat, lon, city in towns: self.by.setdefault(town_name(name)[0], []).append((lat, lon, kana, city))

    def find(self, name, lat, lon):
        best = min(self.by.get(name, ()), key=lambda t: abs(t[0] - lat) + abs(t[1] - lon), default=None)
        return best if best and abs(best[0] - lat) < .02 and abs(best[1] - lon) < .025 else None


def read_abr(folder):
    """(towns, municipalities). Town: (name, kana, lat, lon, index of its municipality). Municipality: (Latin, Japanese)"""
    import duckdb
    c = duckdb.connect(); c.execute("set threads=2; set memory_limit='2GB'")
    f = lambda n: f"'{folder}/mt_{n}_all.parquet'"
    cities, at = [], {}
    # As on signs, but without the -shi, -ken and so on: "Kita-ku, Osaka, Osaka, JP"
    latin = lambda roma: re.sub("-(shi|ken|fu|to)$", "", fold(roma or "").strip()).capitalize()
    for code, pr, p, cr, ct, wr, w in c.execute(f"select lg_code, pref_roma, pref, city_roma, city, ward_roma, ward from {f('city')}").fetchall():
        at[code] = len(cities)
        cities.append((", ".join(x for x in (latin(wr), latin(cr), latin(pr), "JP") if x), (p or "") + (ct or "") + (w or "")))
    q = f"""select t.lg_code, oaza_cho, any_value(oaza_cho_kana), coalesce(avg(try_cast(rep_lat as double)) filter (coalesce(koaza, '') = ''), avg(try_cast(rep_lat as double))),
            coalesce(avg(try_cast(rep_lon as double)) filter (coalesce(koaza, '') = ''), avg(try_cast(rep_lon as double)))
            from {f('town')} t join {f('town_pos')} p on t.lg_code = p.lg_code and t.machiaza_id = p.machiaza_id where coalesce(oaza_cho, '') <> '' and coalesce(t.ablt_date, '') = '' group by all"""
    def plain(name, kana):                  # 大字梅田, オオアザウメダ -> 梅田, ウメダ
        for prefix, read in (("大字", "オオアザ"), ("字", "アザ")):
            if name.startswith(prefix) and len(name) > len(prefix): return name[len(prefix):], kana.removeprefix(read)
        return name, kana
    return [(*plain(n, k or ""), lat, lon, at[code]) for code, n, k, lat, lon in c.execute(q).fetchall() if lat and lon and code in at], cities


def regions_of(shp, lats, lons):
    """(list of (Latin, Japanese), index per place, country per place)"""
    import geopandas, numpy, shapely
    g = geopandas.read_file(shp)
    names_, country = [("", "")], [""]
    for r in g.itertuples():
        c = r.iso_a2 if isinstance(r.iso_a2, str) and len(r.iso_a2) == 2 and r.iso_a2 != "-1" else ""
        en = fold(r.name_en or r.name or "")
        names_.append((", ".join(x for x in (en, c) if x), r.name_ja or "")); country.append(c)
    tree = shapely.STRtree(g.geometry.values)
    out = numpy.zeros(len(lats), dtype="u2")
    for i in range(0, len(lats), 200000):
        pts = shapely.points(lons[i:i + 200000], lats[i:i + 200000])
        # Piers and small islands lie a little outside of the coast lines
        p, poly = tree.query_nearest(pts, max_distance=.3, all_matches=False)
        out[i + p] = poly + 1
    return names_, out, [country[k] for k in out]


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("out"); a.add_argument("--importance"); a.add_argument("--regions"); a.add_argument("--min-score", type=int, default=0)
    a.add_argument("--gazetteer"); a.add_argument("--abr"); a.add_argument("--min-links", type=int, default=4, help="Wikipedias that write about a place of the gazetteer")
    a = a.parse_args()
    say = lambda *x: print(*x, file=sys.stderr, flush=True)
    keep = re.compile(r"name|place$|railway$|natural$|wikidata$|population$|int_name")
    found = []
    for tags, lat, lon in read_opl(sys.stdin):
        k = kind_of(tags)
        if k is not None: found.append((k, {t: v for t, v in tags.items() if keep.search(t) and (t[:5] != "name:" or t[5:7] in ("en", "ja", "la"))}, lat, lon))
    say(len(found), "places")
    known = {f[1]["wikidata"] for f in found if "wikidata" in f[1]}
    extra = read_gazetteer(a.gazetteer, a.min_links, known) if a.gazetteer else {}
    # Villages that are in OpenStreetMap too, only without saying which item they are
    cell = lambda name, lat, lon: (normalise(name), round(lat * 10), round(lon * 10))
    near = {cell(t, la, lo) for _, tags, la, lo in found for t in {tags["name"], tags.get("name:en", "")} if t} if extra else set()
    def doubled(g):
        n = tags_of(g)
        return any((normalise(x), round(g[1] * 10) + i, round(g[2] * 10) + j) in near for x in {n.get("name:en"), n.get("name:ja")} if x and normalise(x) for i in (-1, 0, 1) for j in (-1, 0, 1))
    for q, g in extra.items():
        if q not in known and g[3] is not None and not (g[3] == 12 and doubled(g)): found.append((g[3], dict(tags_of(g), wikidata=q, population=str(g[4])), g[1], g[2]))
    say(len(found), "with those of the gazetteer")
    worth = {}
    if a.importance:
        wanted = {f[1].get("wikidata") for f in found}
        with gzip.open(a.importance, "rt", encoding="utf8", newline="") as f:
            for line in f:
                c = line.rstrip("\n").split("\t")
                if len(c) == 5 and c[4] in wanted: worth[c[4]] = max(worth.get(c[4], 0), float(c[3]))
        say(len(worth), "of them known to Wikipedia")
    if a.regions: regions, region, country = regions_of(a.regions, [f[2] for f in found], [f[3] for f in found])
    else: regions, region, country = [("", "")], [0] * len(found), [""] * len(found)
    entries, left = [], {}
    towns, cities = read_abr(a.abr) if a.abr else ([], [])
    lookup, base = Towns(towns), len(regions)
    regions = regions + cities
    best_city = {}                          # score of the municipality with this name in Japan
    for (kind, tags, lat, lon), r, c in zip(found, region, country):
        m = re.match(r"\d+", tags.get("population", "").replace(",", ""))
        s = score_of(kind, worth.get(tags.get("wikidata")), int(m[0]) if m else 0)
        if s < a.min_score: continue
        if tags.get("wikidata") in extra:    # names the other source has
            for k, v in tags_of(extra[tags["wikidata"]]).items(): tags.setdefault(k, v)
        if c == "JP" and 4 <= kind <= 7:
            town, block = town_name(tags["name"])
            t = lookup.find(town, lat, lon)
            if t:
                r = base + t[3]
                if t[2] and not any(k in tags for k in ("name:en", "name:ja-Hira", "name:ja_kana", "name:ja-Latn", "name:ja_rm")):
                    tags["name:ja-Hira"] = t[2]
                    if block:
                        tags["name:en"] = "%s %d-chome" % (short_vowels(romaji(t[2]) or "").capitalize(), block)
                        tags["name:ja-Hira"] += "%dちょうめ" % block
        if kind == 0: r = 0                 # a country is in no region
        n = names(tags, c)
        if c == "JP" and 2 <= kind <= 4: best_city[tags["name"]] = max(s, best_city.get(tags["name"], 0))
        if not n: left[c, KINDS[kind]] = left.get((c, KINDS[kind]), 0) + 1; continue
        for key in n[2]: entries.append((key, s, kind, int(r), lat, lon, n[0], n[1]))
    say(sum(left.values()), "places without a spelling in Latin letters, most of them:", sorted(left.items(), key=lambda x: -x[1])[:8])
    if a.abr:
        unread = 0
        for name, kana, lat, lon, city in towns:
            # Among many of a name, the one in the larger city first
            m = re.match("(?:東京都|北海道|(?:京都|大阪)府|.{2,3}県)(?:.+?郡)?(.+?市|.+)", cities[city][1])
            s = round(BASE[6] * 230) + best_city.get(m[1] if m else "", 0) // 12
            if s < a.min_score: continue
            n = names({"name": name, "name:ja-Hira": kana}, "JP")
            if not n: unread += 1; continue
            for key in n[2]: entries.append((key, s, 6, base + city, lat, lon, n[0], name))
        say(len(towns), "town areas of Japan,", unread, "of them without a reading")
    del found
    say(len(entries), "names")
    entries.sort(key=lambda e: (e[0], -e[1]))
    with open(a.out, "wb") as f: blocks = write_index(f, entries, regions)
    say(a.out, blocks * BLOCK // 1000000, "MB")


if __name__ == "__main__": main()
