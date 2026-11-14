# Czcionki

W przykładach używana jest **Liberation Serif Regular**:

- plik: `LiberationSerif-Regular.ttf`
- wersja: Liberation Fonts 2.1.5
- źródło: https://github.com/liberationfonts/liberation-fonts/releases/tag/2.1.5
- licencja: **SIL Open Font License 1.1** — pełny tekst w
  [`LICENSES/OFL-1.1.txt`](../../LICENSES/OFL-1.1.txt)
- polskie znaki: tak (Latin Extended-A: ą, ć, ę, ł, ń, ó, ś, ź, ż)
- SHA-256 pliku: `058ea80864aef09a23f45cbec2bb5400bc3dfbdea01c3f10538a21fcb497fb74`

Liberation Serif jest metrycznie zgodny z Times New Roman, więc zastępuje
dawniej używany `times.ttf`. Nazwa logiczna czcionki w kodzie to `"ui"`
(`engine.loadFont("ui", "assets/fonts/LiberationSerif-Regular.ttf", ...)`).

Pliki `times.ttf`, `comic.ttf` i `l_10646.ttf` zostały usunięte, ponieważ były
czcionkami własnościowymi (Monotype, Microsoft, Bigelow & Holmes) i nie mogły
być rozpowszechniane razem z projektem.
