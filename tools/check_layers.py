#!/usr/bin/env python3
"""Pilnuje kierunku zależności między katalogami silnika: niższa warstwa nie może dołączać plików z wyższej.

Dzięki temu np. engine/core/ da się użyć i przetestować bez Vulkana, a renderer nie wie o grze ani o pętli Engine.
Uruchamiany jako test (ctest: layers_check); ręcznie: python3 tools/check_layers.py
"""
import re
import sys
from pathlib import Path

ENGINE = Path(__file__).resolve().parent.parent / "engine"

# Warstwa -> katalogi, z których wolno jej korzystać (oprócz samej siebie). Katalogi nieopisane (app, scene, object,
# feature, camera) leżą wyżej i mogą używać wszystkich.
ALLOWED = {
    "threading": set(),
    "core": {"threading"},
    "profiling": {"core"},
    "platform": {"core"},
    "physics": {"core", "threading", "profiling"},
    "render": {"core", "threading", "profiling", "platform"},
}
INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"')


def violations():
    """Zwraca listę opisów 'plik:linia dołącza X' dla każdego dołączenia pliku z wyższej warstwy."""
    layers = {d.name for d in ENGINE.iterdir() if d.is_dir()}
    found = []
    for layer, allowed in ALLOWED.items():
        for path in sorted((ENGINE / layer).rglob("*")):
            if path.suffix not in {".h", ".cpp", ".inl"}:
                continue
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                match = INCLUDE.match(line)
                target = match.group(1).split("/")[0] if match and "/" in match.group(1) else layer
                if target in layers and target != layer and target not in allowed:
                    found.append(f"{path.relative_to(ENGINE.parent)}:{number} dołącza {match.group(1)}")
    return found


if __name__ == "__main__":
    problems = violations()
    print("\n".join(problems) or "Warstwy silnika: w porządku")
    sys.exit(1 if problems else 0)
