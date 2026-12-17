#!/usr/bin/env python3
"""doc_audit.py - które funkcje w kodzie nie mają opisu (komentarza tuż nad definicją).

Heurystyka (bez parsera C++): definicja funkcji to linia bez wcięcia (albo z wcięciem 4 w klasie / przestrzeni nazw),
która wygląda jak `typ nazwa(...)` i kończy się `{` (w tej albo następnej linii). Funkcja jest opisana, gdy nad nią
(pomijając puste linie, szablony i atrybuty) stoi komentarz `//` albo `*/`, albo gdy ma komentarz w tej samej linii.
Krótkie funkcje (do `--min-lines` linii, domyślnie 3) i oczywiste (konstruktory domyślne, gettery jednolinijkowe)
pomijamy - opis "zwraca x" nic nie uczy.

Użycie:
  tools/doc_audit.py                 # podsumowanie wg katalogów
  tools/doc_audit.py engine/physics  # lista nieopisanych funkcji w katalogu (plik:linia nazwa)
  tools/doc_audit.py --summary engine examples
"""
import os
import re
import sys

SKIP_DIRS = {"third_party", "build", "bin", ".git"}
# Biblioteki zewnętrzne wklejone do drzewa - nie nasz kod, nie opisujemy.
SKIP_FILES = {"vk_mem_alloc.h", "tiny_gltf.h", "stb_vorbis.c", "stb_vorbis.h", "json.hpp", "stb_image.h", "stb_image_write.h"}
EXTS = (".cpp", ".h", ".inl", ".slang")
KEYWORDS = {"alignas", "register", "if", "for", "while", "switch", "return", "catch", "sizeof", "else", "do", "case", "static_assert", "defined"}
# typ ... nazwa( - nazwa może mieć kwalifikację Klasa::nazwa, operator, destruktor.
DEF_RE = re.compile(r"^(\s{0,4})([\w:<>,*&\[\]\s~]+?\s+[*&]*)?(~?[A-Za-z_]\w*(?:::~?[A-Za-z_]\w*)*|operator\S+)\s*\(")


def is_comment_line(line):
    s = line.strip()
    return s.startswith("//") or s.endswith("*/") or s.startswith("*") or s.startswith("/*")


def function_length(lines, start):
    """Liczba linii ciała funkcji (od linii z '{' do zamykającego '}'), None - to nie definicja."""
    depth = 0
    opened = False
    for i in range(start, min(len(lines), start + 4000)):
        code = lines[i].split("//")[0]
        if not opened and i > start + 3:
            return None
        if not opened and code.rstrip().endswith(";") and "{" not in code:
            return None
        for ch in code:
            if ch == "{":
                depth += 1
                opened = True
            elif ch == "}":
                depth -= 1
                if opened and depth == 0:
                    return i - start + 1
    return None


def documented_declarations(path):
    """Nazwy funkcji opisanych przy deklaracji w nagłówku o tej samej nazwie (opis w .h wystarcza dla definicji w .cpp)."""
    header = os.path.splitext(path)[0] + ".h"
    names = set()
    if not path.endswith(".cpp") or not os.path.exists(header):
        return names
    with open(header, encoding="utf-8", errors="replace") as f:
        lines = f.read().split("\n")
    for i, line in enumerate(lines):
        m = re.search(r"(~?[A-Za-z_]\w*)\s*\(", line)
        if not m or line.strip().startswith(("//", "*", "#")):
            continue
        j = i - 1
        while j >= 0 and lines[j].strip().startswith(("template", "[[")):
            j -= 1
        if "//" in line or (j >= 0 and is_comment_line(lines[j])):
            names.add(m.group(1))
    return names


def audit_file(path, min_lines):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            lines = f.read().split("\n")
    except OSError:
        return 0, []
    total = 0
    missing = []
    in_header = documented_declarations(path)
    for i, line in enumerate(lines):
        m = DEF_RE.match(line)
        if not m or line.strip().startswith(("//", "#", "*", "return", "else", ":", ",")):
            continue
        # Wcięcie najwyżej 4 i nie dalszy ciąg poprzedniej linii (lista inicjalizacyjna, argumenty).
        if len(line) - len(line.lstrip()) > 4 or (i > 0 and lines[i - 1].rstrip().endswith((",", "(", ":"))):
            continue
        name = m.group(3)
        # Wcięte wywołanie `ns::f(...) {` bez typu zwracanego to instrukcja w ciele funkcji, nie definicja.
        if m.group(2) is None and "::" in name and m.group(1):
            continue
        # Wywołanie z lambdą (`f(a, [&](...) {`) i makra (NAZWA_WIELKIMI) to nie definicje funkcji.
        if re.search(r"\[[&=]?\w*\]\s*\(", line) and m.group(2) is None or name.isupper():
            continue
        base = name.split("::")[-1]
        if base in KEYWORDS or name.startswith("std::") or line.rstrip().endswith(";") or "=" in line.split("(")[0]:
            continue
        length = function_length(lines, i)
        if length is None:
            continue
        if length <= min_lines:
            continue
        total += 1
        if "//" in line or base in in_header:
            continue
        j = i - 1
        # Nad funkcją mogą stać: szablon, atrybuty C++ ([[nodiscard]]) i Slanga ([numthreads(8, 8, 1)], [shader("...")]).
        while j >= 0 and (not lines[j].strip() or lines[j].strip().startswith(("template", "[", "inline", "static", "#"))):
            if not lines[j].strip() and j < i - 2:
                break
            j -= 1
        if j >= 0 and is_comment_line(lines[j]):
            continue
        missing.append((i + 1, name, length))
    return total, missing


def walk(roots):
    for root in roots:
        if os.path.isfile(root):
            yield root
            continue
        for d, dirs, files in os.walk(root):
            dirs[:] = sorted(x for x in dirs if x not in SKIP_DIRS and not x.startswith("KTX-Software"))
            for name in sorted(files):
                if name.endswith(EXTS) and name not in SKIP_FILES:
                    yield os.path.join(d, name)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    summary = "--summary" in sys.argv or not args
    min_lines = 3
    for a in sys.argv[1:]:
        if a.startswith("--min-lines="):
            min_lines = int(a.split("=")[1])
    roots = args or ["engine", "examples", "tests"]
    per_dir = {}
    for path in walk(roots):
        total, missing = audit_file(path, min_lines)
        if not total:
            continue
        key = os.path.dirname(path)
        t, m = per_dir.get(key, (0, 0))
        per_dir[key] = (t + total, m + len(missing))
        if not summary:
            for line, name, length in missing:
                print(f"{path}:{line} {name} ({length} linii)")
    if summary:
        all_t = sum(t for t, _ in per_dir.values())
        all_m = sum(m for _, m in per_dir.values())
        for key in sorted(per_dir):
            t, m = per_dir[key]
            if m:
                print(f"{key:55s} {t - m:4d}/{t:<4d} opisanych ({100 * (t - m) // t:3d}%)")
        print(f"{'RAZEM':55s} {all_t - all_m:4d}/{all_t:<4d} opisanych ({100 * (all_t - all_m) // max(all_t, 1):3d}%)")


if __name__ == "__main__":
    main()
