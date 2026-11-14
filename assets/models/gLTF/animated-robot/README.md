# Animated Robot (Quaternius)

- plik: `Robot.glb`
- autor: Quaternius
- licencja: **CC0 1.0** — `License.txt`
- animacje: 14 klipów (m.in. `Robot_Running`, `Robot_Wave`, `Robot_Idle`)
- skinning: ręce mają `JOINTS_0/WEIGHTS_0`; reszta części to sztywne siatki
  podpięte pod węzły-kości

## Dlaczego wcześniej nie było kolorów

`Robot.blend` pochodzi z Blendera 2.79 i ma stare materiały z wieloma węzłami
wyjścia:

- `Wyjście materiału` (EEVEE) → `Pryncypialna BSDF` (Principled BSDF),
- `Wyjście materiału.001` (CYCLES) → `Rozproszona BSDF` (Diffuse BSDF),
- dodatkowy `Material Output` (ALL) → `Diffuse BSDF`.

Eksporter glTF wybierał niewłaściwe wyjście i gubił `baseColorFactor`, dlatego
w `Robot.glb` materiały miały tylko nazwy `Main`, `Grey`, `Black` i renderowały
się na biało.

## Poprawka

W materiale zostawiono jedno wyjście podłączone do `Principled BSDF`, usunięto
zbędne `Output Material`/`Diffuse BSDF`, a następnie wyeksportowano `Robot.glb`
ponownie. Kolory pochodzą wprost z `Robot.blend` (wartości liniowe):

| Materiał | Kolor sRGB | Base Color (linear) |
|---|---|---|
| `Main` | `#FDD14B` (żółty) | `0.7379, 0.3641, 0.0479` |
| `Grey` | `#FAEECF` (kremowy) | `0.4672, 0.4641, 0.4187` |
| `Black` | `#645D53` (ciemnoszary) | `0.0578, 0.0578, 0.0578` |

Model pozostaje na licencji CC0. Jeśli będziesz eksportować go ponownie z
`Robot.blend`, najpierw posprzątaj materiały (jedno wyjście → Principled BSDF),
inaczej eksporter znowu pominie kolory.
