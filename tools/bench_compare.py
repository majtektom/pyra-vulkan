#!/usr/bin/env python3
"""Porównanie przebiegów pomiaru wydajności (ENGINE_BENCHMARK) z pliku CSV obok siebie.

Użycie:
    python3 tools/bench_compare.py [plik.csv] [etykieta1 etykieta2 ...]

Bez etykiet - dwa ostatnie przebiegi z pliku (domyślnie bench/benchmark.csv). Ostatnia kolumna to zmiana
ostatniego przebiegu względem pierwszego (w ms i procentach); miary GPU są ułożone od najdroższej.
"""
import csv
import sys


def load(path):
    """Wczytuje CSV "przebieg;miara;wartosc" do słownika {przebieg: {miara: wartość}} w kolejności przebiegów."""
    runs = {}
    with open(path, newline="", encoding="utf-8") as f:
        for row in csv.DictReader(f, delimiter=";"):
            runs.setdefault(row["przebieg"], {})[row["miara"]] = float(row["wartosc"])
    return runs


def main():
    """Wypisuje tabelę: miary w wierszach, przebiegi w kolumnach, na końcu różnica ostatni - pierwszy."""
    args = sys.argv[1:]
    path = args.pop(0) if args and args[0].endswith(".csv") else "bench/benchmark.csv"
    runs = load(path)
    labels = args if args else list(runs)[-2:]
    missing = [l for l in labels if l not in runs]
    if missing:
        sys.exit(f"brak przebiegów {missing} w {path}; są: {list(runs)}")

    first, last = runs[labels[0]], runs[labels[-1]]
    general = [m for m in first if not m.startswith("gpu:")]
    gpu = sorted((m for m in first if m.startswith("gpu:")), key=lambda m: -first[m])
    width = max(len(m) for m in general + gpu)
    print(f"{'miara':<{width}} " + " ".join(f"{l[:14]:>14}" for l in labels) + "        zmiana")
    for metric in general + gpu:
        if metric.startswith("gpu:") and first.get(metric, 0) < 0.005 and last.get(metric, 0) < 0.005:
            continue   # puste sekcje dodatków
        values = [runs[l].get(metric, float("nan")) for l in labels]
        a, b = values[0], values[-1]
        change = f"{b - a:+9.3f} ({(b - a) / a * 100:+5.1f}%)" if a else ""
        print(f"{metric:<{width}} " + " ".join(f"{v:14.3f}" for v in values) + f"  {change}")


if __name__ == "__main__":
    main()
