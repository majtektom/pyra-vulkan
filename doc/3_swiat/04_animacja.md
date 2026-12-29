# Animacja: klatki, kości i mieszanie póz

## W skrócie

Są dwa sposoby na ruszającą się postać. MD2 zapisuje **wszystkie punkty** w każdej klatce i miesza sąsiednie klatki. glTF zapisuje ruch **kości**, a skórę wygina karta graficzna.
`GltfAnimator` dokłada to, czego potrzebuje gra: klipy po nazwie, płynne przejścia i ciosy grane jeden raz.

Pliki: `object/model_md2.*`, `object/gltf/model_gltf.*`, `gltf_animator.*`, `gltf_ragdoll.*`, shader `gbuffer/gbuffer_skinned.slang`.

## Klatki i kości

MD2 przechowuje kolejne pozy wierzchołków. Interpolacja między dwiema klatkami
pozwala uzyskać płynny ruch, ale wymaga zmieniania geometrii. Animacja
szkieletowa opisuje zamiast tego transformacje kości i wagi ich wpływu.

W glTF CPU oblicza animowane transformacje węzłów i macierze kości:
`jointWorld × inverseBind`. Macierz inverse bind cofa powiązanie z pozą
spoczynkową. Vertex shader sumuje pozycje przekształcone przez maksymalnie
cztery kości, z odpowiednimi wagami. Wagi powinny dawać łącznie 1; sama liczba
indeksów kości bez wag nie określa deformacji.

Dlatego określenie „animacja na GPU” dotyczy tu przede wszystkim deformacji
wierzchołków — nie całej oceny animacji. Dane kości muszą mieć bezpieczny
czas życia dla klatek w locie, a przebieg cieni musi wykonać ten sam skinning.
Kod: [`model_gltf.cpp`](../../engine/object/gltf/model_gltf.cpp),
[`gbuffer_skinned.slang`](../../engine/shaders/gbuffer/gbuffer_skinned.slang).
API i obsługiwane formaty: [Modele 3D: 3DS, MD2, glTF](03_modele.md).

### Wzór skinningu

```
macierz kości  M[k] = światKości[k] * inverseBind[k]
pozycja punktu p'   = Σ waga[i] * M[kość[i]] * p          najwyżej 4 kości na punkt, suma wag = 1
```

`inverseBind` przenosi punkt z pozy spoczynkowej do układu kości („jak daleko od łokcia jest ta plamka na skórze”), a `światKości` odstawia go w miejsce, w którym kość jest teraz.

### Jak liczy się świat kości

`poseToJointMatrices` idzie od korzenia: `świat(dziecko) = świat(rodzic) * lokalna(dziecko)`. Dlatego obrót barku porusza dłonią, choć klip dłoni nie zmienia.

### Przejścia między klipami: mieszanie póz

Postać w grze nie odtwarza jednego klipu - biegnie, staje, zadaje cios. Przełączenie klipu z klatki na
klatkę daje skok pozy. Dlatego ocena animacji ma trzy kroki:

1. `sampleAnimationPose` - klip w chwili t daje **pozę**: lokalne T/R/S każdego węzła,
2. `blendPoses(a, b, w)` - dwie pozy tego samego szkieletu mieszamy: pozycja i skala liniowo, rotacja
   znormalizowanym lerpem kwaternionów (po krótszej drodze - kwaternion `q` i `-q` to ten sam obrót),
3. `poseToJointMatrices` - złożenie macierzy świata od korzenia i `świat × inverseBind` dla każdej kości.

Mieszamy pozy lokalne, a nie gotowe macierze kości: liniowa mieszanka dwóch macierzy obrotu nie jest
obrotem (ściska i skaluje kości), a lerp kwaternionów zostaje obrotem. `GltfAnimator`
([`gltf_animator.h`](../../engine/object/gltf/gltf_animator.h)) trzyma klip bieżący i poprzedni, przez czas
przejścia (np. 0,2 s) waga rośnie od 0 do 1. Klip jednorazowy (cios) zatrzymuje się na ostatniej klatce
i zgłasza `finished()`; tempo (`setSpeed`) gra ustawia tak, by kroki pasowały do prędkości postaci
(prędkość / naturalna prędkość klipu), a cios trwał tyle, ile atak w symulacji. Przykład: `11_rpg`.

## Od animacji do fizyki i z powrotem

Pokonana postać w 11_rpg i 12_physics przestaje odtwarzać klip i spada jako ragdoll: 11 kapsuł połączonych stawami. Kości dostają wtedy obroty z ciał, a przez 0,2 s poza z fizyki miesza się
z ostatnią klatką animacji. Szczegóły: [Przeguby, ragdoll, pojazdy, postać i woda](../4_fizyka/04_przeguby_pojazdy_postac.md).

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| skinning w shaderze wierzchołków | liczenie na CPU | punktów są tysiące, a CPU wysyła najwyżej 64 macierze |
| ten sam skinning w cieniach | cień z pozy spoczynkowej | cień musi machać mieczem razem z postacią |
| osobny skinning w compute dla promieni | - | struktura BVH potrzebuje gotowych punktów w buforze; robimy to tylko przy włączonym RT |
| liniowe mieszanie macierzy (LBS) | dual quaternion skinning | prostsze i zgodne z glTF; przy mocno skręconym nadgarstku skóra się zwęża („papierek od cukierka”) |
| tempo klipu dobiera symulacja | trafienie w ustalonej klatce animacji | wynik walki nie zależy od grafiki, więc można go testować bez okna |

## Koszt i ograniczenia

* Najwyżej 64 kości (`kMaxBones`) i 4 na punkt.
* Pozy liczą się równolegle: po jednej instancji na zadanie `JobSystem`.
* Brak odwrotnej kinematyki (stopy nie dopasowują się do schodów) i warstw (nogi biegną, ręce strzelają).

## Zobacz sam

1. 11_rpg: zmień czas przejścia w `GltfAnimator` na 0 i na 1 s. Przy którym postać „ślizga się”?
2. 03_flyaround: goblin MD2 obok postaci glTF. Kto zużywa więcej pamięci na sekundę animacji i dlaczego?
3. Zastąp w `blendPoses` mieszanie kwaternionów mieszaniem gotowych macierzy. Obejrzyj łokcie w połowie przejścia.

---

← [Modele 3D: 3DS, MD2, glTF](03_modele.md) · [Spis treści](../README.md) · [Niebo: atmosfera, chmury, gwiazdy i skybox](05_niebo.md) →
