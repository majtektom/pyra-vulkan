# O tej dokumentacji i o komentarzach w kodzie

## Jak są zbudowane rozdziały

Większość rozdziałów odpowiada po kolei na te same pytania: co to daje, jaki problem rozwiązuje, jak działa, gdzie jest w kodzie, **dlaczego wybrano to rozwiązanie** i jak samemu je sprawdzić. Tabele „Dlaczego tak” wymieniają też
odrzucone metody.

Powody są dwojakiego rodzaju. Gdy tekst podaje liczbę albo pisze o pomiarze czy próbie, decyzja została sprawdzona na działającym silniku. Bez tego jest to decyzja projektowa: prostszy kod, łatwiejsza nauka albo powszechna praktyka.
Czasy w milisekundach dotyczą karty i sceny podanych obok, więc porównuj je między sobą, a nie ze swoim komputerem.

## PDF i diagramy

Diagramy to bloki `plantuml` w tekście rozdziałów. Rysuje je lokalny serwer PlantUML w Dockerze, więc nic nie wychodzi poza Twój komputer:

```bash
docker compose -f tools/plantuml/compose.yml up -d    # start; potem wstaje sam razem z Dockerem
docker compose -f tools/plantuml/compose.yml down     # wyłączenie
```

W VS Code potrzebne jest rozszerzenie PlantUML (`jebbs.plantuml`); adres serwera (`http://localhost:8765`) jest już w `.vscode/settings.json`. Podgląd Markdown domyślnie blokuje obrazki spoza `https`, dlatego raz trzeba
zezwolić na lokalne: `Ctrl+Shift+P` → „Markdown: Change Preview Security Settings” → „Allow insecure local content”.

```bash
cmake --build build --target docs     # PDF; albo wprost: tools/build_docs.py
tools/build_docs.py check             # tylko sprawdź odnośniki (robi to też ctest: docs_check)
```

Wynik to `dist/dokumentacja-engine3d.pdf`: wszystkie rozdziały ze spisem treści, zakładkami i działającymi odnośnikami. Diagramy rysuje ten sam serwer (skrypt uruchomi go, gdy nie działa). Pierwsze uruchomienie potrzebuje
internetu, bo pobiera biblioteki Pythona do `build/docs-venv`.

Nowy rozdział wystarczy zapisać w katalogu działu z kolejnym numerem - do PDF trafi sam. Do spisu w [README](../README.md) dopisz go ręcznie.

## Komentarze w kodzie

Rozdziały opisują mechanizmy, a drugi poziom nauki to **komentarze w kodzie**. Nad każdą funkcją jest 1-3 zdania „co robi i po co”, a trudniejsze fragmenty (wzory, kolejność kroków, synchronizacja, pułapki) są opisane
także w środku. Dobre miejsca na początek: `PhysicsWorld::step`, `RendererImpl::render`, `SunShadowCascades::aim`, `Ephemeris::chunk` oraz shadery `ao/gtao.slang` i `fog/fog_volume.slang`.

Pokrycie mierzy skrypt `tools/doc_audit.py`. Uważa funkcję za opisaną, gdy bezpośrednio nad jej definicją stoi komentarz; najkrótsze funkcje pomija. Nie sprawdza, czy opis jest prawdziwy:

```bash
python3 tools/doc_audit.py                    # podsumowanie wg katalogów (engine, examples, engine/shaders, tests)
python3 tools/doc_audit.py engine/physics     # lista nieopisanych funkcji: plik:linia nazwa (długość)
python3 tools/doc_audit.py --min-lines=1 engine   # także krótkie funkcje
```

Komentarz, który nie zgadza się z kodem, jest gorszy niż jego brak: przy zmianie funkcji zmieniaj też jej opis. Po dopisaniu kodu uruchom `doc_audit.py` na zmienionym katalogu.

---

← [Znane ograniczenia i plan rozwoju](04_ograniczenia_i_plan.md) · [Spis treści](../README.md) · [10_settlers — Osadnicy (gra przykładowa)](../osadnicy/01_gra.md) →
