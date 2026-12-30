#!/usr/bin/env python3
"""Build a LangPlayer offline dictionary pack (.lpdpack, data only).

Input: Wiktextract/kaikki.org JSONL (one object per line with word, pos,
senses[].glosses, sounds[].ipa) or generic JSONL:
{"word":"hola","phonetic":"","entries":[{"pos":"interjection","defs":["hello"],"examples":[""]}]}

The pack is a separate download and is never bundled in the app binary.
Wiktionary-derived packs are CC BY-SA: keep attribution and share the pack
under the same licence. FreeDict licences vary per dictionary: check the
specific dictionary and pass its licence/attribution explicitly.
"""
import argparse, hashlib, json, sqlite3, tempfile, zipfile
from pathlib import Path

def entries_from(obj):
    if "entries" in obj:
        return obj.get("phonetic",""), obj["entries"]
    phonetic = ""
    for s in obj.get("sounds", []):
        if s.get("ipa"): phonetic = s["ipa"]; break
    defs, examples = [], []
    for sense in obj.get("senses", []):
        glosses = sense.get("glosses") or []
        if glosses: defs.append(glosses[-1])
        ex = sense.get("examples") or []
        examples.append(ex[0].get("text","") if ex else "")
    return phonetic, [{"pos": obj.get("pos",""), "defs": defs[:3], "examples": examples[:3]}] if defs else []

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input"); ap.add_argument("output")
    ap.add_argument("--id", required=True); ap.add_argument("--name", required=True)
    ap.add_argument("--language", required=True); ap.add_argument("--version", default="1.0.0")
    ap.add_argument("--author", default="LangPlayer"); ap.add_argument("--source", default="Wiktionary via Wiktextract/kaikki.org")
    ap.add_argument("--license", default="CC BY-SA 4.0")
    ap.add_argument("--attribution", default="Dictionary data from Wiktionary contributors, via Wiktextract/kaikki.org, licensed CC BY-SA 4.0. https://www.wiktionary.org/")
    ap.add_argument("--update-url", default="")
    ap.add_argument("--license-file", default="", help="licence text file copied into the pack as LICENSE.txt")
    ap.add_argument("--definition-language", default="", help="bilingual pack: language of the definitions, e.g. bn for English to Bangla")
    a = ap.parse_args()
    rows = {}
    for line in Path(a.input).read_text(encoding="utf-8").splitlines():
        if not line.strip(): continue
        obj = json.loads(line); word = (obj.get("word") or "").strip().lower()
        if not word: continue
        phonetic, entries = entries_from(obj)
        entries = [e for e in entries if e.get("defs")]
        if not entries: continue
        if word in rows:  # merge parts of speech for the same word
            old_phonetic, old = rows[word]
            rows[word] = (old_phonetic or phonetic, (old + entries)[:3])
        else:
            rows[word] = (phonetic, entries[:3])
    with tempfile.TemporaryDirectory() as td:
        db = Path(td) / "dictionary.db"
        con = sqlite3.connect(db)
        con.execute("CREATE TABLE entries(word TEXT PRIMARY KEY, phonetic TEXT, entries_json TEXT)")
        con.executemany("INSERT INTO entries VALUES(?,?,?)",
                        [(w, p, json.dumps(e, ensure_ascii=False)) for w, (p, e) in sorted(rows.items())])
        con.commit(); con.close()
        manifest = {"apiVersion":1,"id":a.id,"name":a.name,"language":a.language,"version":a.version,
                    "author":a.author,"source":a.source,"license":a.license,"attribution":a.attribution,
                    "updateUrl":a.update_url,"entryCount":len(rows)}
        if a.definition_language: manifest["definitionLanguage"] = a.definition_language
        attribution = f"# Attribution\n\n{a.attribution}\n\nSource: {a.source}\nLicence: {a.license}\n"
        with zipfile.ZipFile(a.output, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("pack.json", json.dumps(manifest, indent=2, ensure_ascii=False))
            z.write(db, "dictionary.db"); z.writestr("ATTRIBUTION.md", attribution)
            if a.license_file: z.write(a.license_file, "LICENSE.txt")
    data = Path(a.output).read_bytes()
    print(f"{a.output}: {len(rows)} words, sha256 {hashlib.sha256(data).hexdigest()}")
    print(json.dumps({"version":a.version,"downloadUrl":"","sha256":hashlib.sha256(data).hexdigest()}))

if __name__ == "__main__": main()
