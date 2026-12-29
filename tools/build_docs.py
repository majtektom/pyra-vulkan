#!/usr/bin/env python3
"""Składa rozdziały z katalogu doc/ (razem z diagramami PlantUML) w jeden plik PDF.

Użycie (z dowolnego katalogu):
    tools/build_docs.py             sprawdza odnośniki i pisze dist/dokumentacja-engine3d.pdf
    tools/build_docs.py check       tylko sprawdzenie odnośników (niczego nie instaluje i nie uruchamia)
To samo przez CMake: cmake --build build --target docs

Diagramy rysuje lokalny serwer PlantUML w Dockerze (tools/plantuml/compose.yml) - ten sam, z którego korzysta podgląd
w VS Code; gdy nie działa, skrypt go uruchamia. Biblioteki Pythona trafiają przy pierwszym użyciu do build/docs-venv.
"""
import base64
import html
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DOC = ROOT / "doc"
OUTPUT = ROOT / "dist" / "dokumentacja-engine3d.pdf"
VENV = ROOT / "build" / "docs-venv"
PACKAGES = ["weasyprint==70.0", "markdown-it-py==4.4.0", "pygments==2.21.1"]

PLANTUML_SERVER = "http://localhost:8765"  # ten sam adres: tools/plantuml/compose.yml i .vscode/settings.json
PLANTUML_COMPOSE = ROOT / "tools" / "plantuml" / "compose.yml"

# Kolejność działów w PDF (rozdziały w dziale idą według numeru w nazwie pliku).
SECTIONS = {
    "1_podstawy": "Podstawy", "2_renderer": "Renderer", "3_swiat": "Świat", "4_fizyka": "Fizyka",
    "5_gra": "Gra", "6_praktyka": "Praktyka", "osadnicy": "Osadnicy",
}


def chapters():
    """Pliki dokumentacji w kolejności czytania: wstęp, działy, słownik."""
    files = [DOC / "README.md"]
    for section in SECTIONS:
        files += sorted((DOC / section).glob("*.md"))
    return files + [DOC / "slownik.md"]


# --- diagramy -------------------------------------------------------------------------------------------------------

def server_works():
    """Czy lokalny serwer PlantUML odpowiada."""
    try:
        with urllib.request.urlopen(PLANTUML_SERVER, timeout=2):
            return True
    except OSError:
        return False


def ensure_server():
    """Uruchamia serwer PlantUML w Dockerze, jeśli jeszcze nie działa, i czeka, aż odpowie."""
    if server_works():
        return
    print("Uruchamianie serwera PlantUML w Dockerze", flush=True)
    try:
        subprocess.run(["docker", "compose", "-f", str(PLANTUML_COMPOSE), "up", "-d"], check=True)
    except (OSError, subprocess.CalledProcessError):
        sys.exit("Nie udało się uruchomić serwera PlantUML - czy Docker jest zainstalowany i działa?")
    for _ in range(60):
        if server_works():
            return
        time.sleep(1)
    sys.exit(f"Serwer PlantUML nie odpowiada: {PLANTUML_SERVER}")


def draw_diagram(source):
    """Wysyła jeden diagram do serwera i zwraca gotowy znacznik <img> z rysunkiem SVG w środku."""
    request = urllib.request.Request(PLANTUML_SERVER + "/svg/", data=source.encode("utf-8"),
                                     headers={"Content-Type": "text/plain; charset=utf-8"})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            svg = response.read().decode("utf-8")
    except urllib.error.HTTPError as error:
        sys.exit(f"Błąd w diagramie ({error.headers.get('X-PlantUML-Diagram-Error', error)}):\n{source}")
    # Łuk o promieniu 0 to według normy zwykła linia, ale WeasyPrint rysuje z niego kleksy.
    svg = re.sub(r"A0,0 \S+ \S+ \S+ ", "L", svg)
    return f'<img alt="" src="data:image/svg+xml;base64,{base64.b64encode(svg.encode("utf-8")).decode()}">'


def draw_all_diagrams():
    """Rysuje równolegle wszystkie bloki ```plantuml z dokumentacji: słownik źródło -> znacznik <img>."""
    ensure_server()
    sources = [block for path in chapters()
               for block in re.findall(r"(?ms)^```plantuml\n(.*?)^```", path.read_text(encoding="utf-8"))]
    with ThreadPoolExecutor(8) as pool:
        return dict(zip(sources, pool.map(draw_diagram, sources)))


# --- odnośniki ------------------------------------------------------------------------------------------------------

def slug(heading):
    """Nazwa kotwicy nagłówka - ta sama reguła co na GitHubie i w VS Code."""
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", heading).strip().lower()
    return re.sub(r"[^\w\- ]", "", text).replace(" ", "-")


def without_code(text):
    """Tekst bez bloków kodu - żeby `#` i `[i](x)` w kodzie nie udawały nagłówków i odnośników."""
    return re.sub(r"(?ms)^```.*?^```", "", text)


def anchors(path):
    """Wszystkie kotwice pliku; powtórzony nagłówek dostaje dopisek -1, -2..."""
    seen, result = {}, set()
    for match in re.finditer(r"(?m)^#{1,6} (.+)$", without_code(path.read_text(encoding="utf-8"))):
        name = slug(match[1])
        count = seen.get(name, 0)
        seen[name] = count + 1
        result.add(f"{name}-{count}" if count else name)
    return result


def check():
    """Zwraca listę problemów: odnośniki donikąd i pliki spoza spisu działów."""
    problems = []
    listed = set(chapters())
    for path in sorted(DOC.rglob("*.md")):
        if path not in listed:
            problems.append(f"{path.relative_to(ROOT)}: rozdziału nie ma w spisie działów (SECTIONS)")
        for match in re.finditer(r"\[[^\]\n]*\]\(([^)\s]+)\)", without_code(path.read_text(encoding="utf-8"))):
            if re.match(r"\w+:", match[1]):
                continue
            target, _, anchor = match[1].partition("#")
            file = (path.parent / target).resolve() if target else path
            if not file.exists():
                problems.append(f"{path.relative_to(ROOT)}: brak pliku {match[1]}")
            elif anchor and file.suffix == ".md" and anchor not in anchors(file):
                problems.append(f"{path.relative_to(ROOT)}: brak nagłówka {match[1]}")
    return problems


# --- PDF ------------------------------------------------------------------------------------------------------------

STYLE = """
@page { size: A4; margin: 20mm 17mm 18mm; @bottom-center { content: counter(page); font: 9pt "Noto Sans", sans-serif; color: #666 }
        @top-right { content: string(chapter); font: 8pt "Noto Sans", sans-serif; color: #888 } }
@page cover { margin: 0; @bottom-center { content: none } @top-right { content: none } }
body { font: 10pt/1.45 "Noto Sans", "DejaVu Sans", sans-serif; color: #1c1c1c; }
.cover { page: cover; text-align: center; padding-top: 95mm } .cover h1 { font-size: 30pt; border: 0; string-set: none; bookmark-level: none }
.toc { break-before: page } .toc h1 { bookmark-level: 1 } .toc ul { list-style: none; padding: 0 } .toc .part { font-weight: bold; margin-top: 3mm }
.toc a { color: inherit; text-decoration: none } .toc a::after { content: leader(".") target-counter(attr(href), page) }
.chapter { break-before: page }
h1 { font-size: 20pt; line-height: 1.2; border-bottom: 1.5pt solid #2b5a8c; padding-bottom: 2mm; string-set: chapter content() }
h2 { font-size: 14pt; color: #2b5a8c; margin-top: 7mm } h3 { font-size: 11.5pt } h1, h2, h3, h4 { break-after: avoid }
a { text-decoration: none } a[href] { color: #1f5fa8 }
code, pre { font-family: "DejaVu Sans Mono", "Liberation Mono", monospace; }
code { font-size: 8.4pt; background: #f1f3f5; overflow-wrap: anywhere }
td:first-child code { overflow-wrap: break-word }
pre { font-size: 7.3pt; line-height: 1.35; background: #f6f8fa; border: .5pt solid #dde1e6; padding: 2.5mm; white-space: pre-wrap; overflow-wrap: anywhere }
pre code { font-size: inherit; background: none }
table { border-collapse: collapse; width: 100%; font-size: 8.6pt; margin: 3mm 0 } tr { break-inside: avoid }
th, td { border: .5pt solid #cfd5db; padding: 1.2mm 1.8mm; text-align: left; vertical-align: top; overflow-wrap: anywhere } th { background: #e9eef4; overflow-wrap: break-word }
img { max-width: 100%; max-height: 165mm; display: block; margin: 3mm auto }
hr { border: 0; border-top: .5pt solid #ccc; margin: 5mm 0 } blockquote { border-left: 2pt solid #9db4cc; margin-left: 0; padding-left: 4mm; color: #444 }
"""


def enter_venv():
    """Uruchamia skrypt od nowa w środowisku z bibliotekami do PDF (przy pierwszym razie je instaluje)."""
    python = VENV / "bin" / "python"
    marker = VENV / "packages.txt"
    if not marker.exists() or marker.read_text() != "\n".join(PACKAGES):
        print("Instalowanie bibliotek do PDF w", VENV)
        subprocess.run([sys.executable, "-m", "venv", str(VENV)], check=True)
        subprocess.run([str(python), "-m", "pip", "install", "-q", "--disable-pip-version-check", *PACKAGES], check=True)
        marker.write_text("\n".join(PACKAGES))
    if Path(sys.prefix).resolve() != VENV.resolve():
        sys.stdout.flush()
        os.execv(python, [str(python), str(Path(__file__).resolve()), "pdf"])


def chapter_id(path):
    """Kotwica początku rozdziału we wspólnym dokumencie, np. doc-2_renderer-06_cienie."""
    return "doc-" + str(path.relative_to(DOC).with_suffix("")).replace("/", "-")


def render_chapter(markdown, path, diagrams):
    """Zamienia rozdział na HTML; odnośniki między plikami stają się odnośnikami wewnątrz PDF."""
    text = path.read_text(encoding="utf-8")
    text = re.sub(r"\n---\n+(?=[^\n]*\[Spis treści\]\([^\n]*\n*\Z)[^\n]*\n*\Z", "\n", text)  # stopka "poprzedni / następny"
    tokens = markdown.parse(text)
    known, seen, base = set(chapters()), {}, chapter_id(path)
    for index, token in enumerate(tokens):
        if token.type == "heading_open":
            name = slug(tokens[index + 1].content)
            count = seen.get(name, 0)
            seen[name] = count + 1
            token.attrSet("id", base if token.tag == "h1" else f"{base}--{name}" + (f"-{count}" if count else ""))
        elif token.type == "fence" and token.info == "plantuml":
            token.type, token.content = "html_block", diagrams[token.content]
        for child in token.children or []:
            if child.type == "image":
                child.attrSet("src", (path.parent / child.attrGet("src")).resolve().as_uri())
            elif child.type == "link_open" and not re.match(r"\w+:", child.attrGet("href")):
                target, _, anchor = child.attrGet("href").partition("#")
                file = (path.parent / target).resolve() if target else path
                if file in known:
                    child.attrSet("href", f"#{chapter_id(file)}" + (f"--{anchor}" if anchor else ""))
                else:  # plik źródłowy z repozytorium: w PDF zostaje sam tekst
                    child.attrs.pop("href")
    return f'<section class="chapter">{markdown.renderer.render(tokens, markdown.options, {})}</section>'


def build_pdf():
    """Składa wszystkie rozdziały w jeden dokument z okładką, spisem treści i zakładkami."""
    enter_venv()
    from markdown_it import MarkdownIt
    from pygments import highlight
    from pygments.formatters import HtmlFormatter
    from pygments.lexers import get_lexer_by_name
    from weasyprint import HTML

    formatter = HtmlFormatter(nowrap=True, style="friendly")
    aliases = {"slang": "hlsl", "": "text"}

    def color_code(code, language, _attributes):
        return highlight(code, get_lexer_by_name(aliases.get(language, language)), formatter)

    markdown = MarkdownIt("commonmark", {"highlight": color_code}).enable(["table", "strikethrough"])
    diagrams = draw_all_diagrams()
    toc, part = [], None
    for path in chapters():
        name = SECTIONS.get(path.parent.name)
        if name != part:
            part = name
            if part:
                toc.append(f'<li class="part">{part}</li>')
        title = re.search(r"(?m)^# (.+)$", path.read_text(encoding="utf-8"))[1]
        toc.append(f'<li><a href="#{chapter_id(path)}">{html.escape(title.replace("`", ""))}</a></li>')

    body = "".join(render_chapter(markdown, path, diagrams) for path in chapters())
    document = (f'<html lang="pl"><head><meta charset="utf-8"><title>engine3d - dokumentacja</title><style>{STYLE}'
                f'{formatter.get_style_defs("pre")}</style></head><body><div class="cover"><h1>engine3d</h1>'
                f'<p>Silnik 3D na Vulkanie 1.4: możliwości, algorytmy i implementacja</p></div>'
                f'<nav class="toc"><h1>Spis treści</h1><ul>{"".join(toc)}</ul></nav>{body}</body></html>')
    OUTPUT.parent.mkdir(exist_ok=True)
    print("Składanie PDF (ok. minuty)...", flush=True)
    HTML(string=document, base_url=str(DOC)).write_pdf(OUTPUT)
    print("Gotowe:", OUTPUT.relative_to(ROOT))


def main():
    """Najpierw sprawdza odnośniki; bez argumentu `check` składa też PDF."""
    task = sys.argv[1] if len(sys.argv) > 1 else "pdf"
    if task not in {"check", "pdf"}:
        sys.exit(__doc__)
    problems = check()
    if problems:
        sys.exit("\n".join(problems))
    if task == "check":
        print("Odnośniki: w porządku")
    else:
        build_pdf()


if __name__ == "__main__":
    main()
