# RawDev: wywoływarka zdjęć RAW w C++

[![CI](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml/badge.svg)](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml)

RawDev to studencka aplikacja w C++23 do wywoływania zdjęć RAW z podglądem na żywo. Pliki RAW odczytujemy biblioteką
LibRaw, a cały potok obróbki (demozaikowanie, balans bieli, krzywe tonalne, odszumianie, wyostrzanie) piszemy
samodzielnie i przyspieszamy wielowątkowo. Interfejs powstanie w Dear ImGui, a tryb wsadowy w CLI.

## Status prac

| Etap | Zakres | Stan |
|---|---|---|
| 1 | Szkielet repozytorium, CMake + vcpkg, CI na Windows/Linux/macOS, prototyp modułów C++20, `std::mdspan` i `std::jthread` | gotowe |
| 2 | `Image<T, N>`, wczytywanie RAW przez LibRaw z błędami w `std::expected`, metadane, Bayer vs ProRAW | gotowe |
| 3 | Potok bazowy: czerń, balans bieli, demozaikowanie bilinearne, macierz koloru do Rec.2020, gamma sRGB, orientacja, eksport JPEG/PNG16/TIFF16, proste CLI | gotowe |
| 4 | Silnik: kafelki liczone równolegle przez pulę wątków, anulowanie renderu, cache etapów (Boost.Signals2), profiler, benchmark wątków | gotowe |
| 5 | Okno (GLFW + OpenGL 3.3 + Dear ImGui): podgląd na żywo, suwaki, histogram, eksport, pomoc | gotowe |
| 6 | Odzyskiwanie świateł, krzywa tonalna, nasycenie, auto-ekspozycja, odszumianie, wyostrzanie, gorące piksele | gotowe |
| 9 | Ustawienia w JSON obok zdjęcia, presety, undo/redo, tryb wsadowy CLI (Boost.Program_options) | w review |

## Użycie

```bash
rawdev                                            # okno programu (GUI)
rawdev --help                                     # opcje wiersza poleceń
rawdev --info zdjecie.cr3                         # metadane pliku RAW
rawdev zdjecie.nef -o wynik.tif                   # jeden plik do TIFF 16 bit
rawdev --preset wyglad.json --out ./jpg ./zdjecia/*.dng   # cała seria
rawdev --format png --threads 8 --wb 5500K ./zdjecia      # wszystkie RAW-y z folderu
rawdev --build-info                               # informacje o buildzie
```

Tryb wsadowy (Boost.Program_options): wejściem mogą być pliki, foldery (wszystkie pliki RAW w środku) lub wzorce
`*`/`?` (program rozwija je sam, bo na Windows nie robi tego powłoka; pliki filtrowane przez `std::ranges`). Każdy plik
jest wywoływany z ustawieniami z `--preset`, a bez niego z własnego pliku `.rawdev.json` obok zdjęcia albo z domyślnymi;
`--wb` nadpisuje balans bieli. Zapis gotowego pliku idzie w tle, równolegle z wywoływaniem następnego. Plik, którego nie
da się wczytać, jest pomijany z komunikatem; kod wyjścia: 0 wszystko się udało, 2 część się nie udała, 1 nic się nie
udało. Na Windows program startuje przez `wmain`, więc ścieżki z polskimi znakami działają.

Format wyjściowy: `--format jpg|png|tif` (lub rozszerzenie przy `-o`): JPEG 8 bit (jakość `--quality`), PNG 16 bit,
TIFF 16 bit (deflate), zawsze z profilem ICC sRGB. Balans bieli (`--wb`): `camera` (domyślnie), `daylight`, mnożniki
`R,G,B` albo temperatura `5500K[:odcień]`. Orientacja z aparatu jest zawsze stosowana.

## Ustawienia, presety, cofanie (etap 9)

* Ustawienia każdego zdjęcia są zapisywane w pliku `zdjecie.cr3.rawdev.json` obok niego (nlohmann/json) po każdej
  zmianie i wczytywane automatycznie przy ponownym otwarciu. Uszkodzony plik ustawień daje komunikat
  (`std::expected` z błędem), a zdjęcie otwiera się z ustawieniami domyślnymi.
* Preset to ten sam JSON zapisany w dowolnym pliku: w oknie sekcja *Preset* (*Load preset* / *Save preset*), w wierszu
  poleceń `--preset`.
* Cofanie i ponawianie: *Edit → Undo/Redo* albo Ctrl+Z / Ctrl+Y. Historia przechowuje zmiany grup parametrów
  (ekspozycja, balans bieli, ton, szczegóły) jako `std::variant`; jeden krok to jedno puszczenie suwaka.

## Okno programu (etap 5)

`rawdev` bez argumentów otwiera okno:

* **Otwieranie**: ścieżka pliku RAW w polu po lewej i *Open* (albo Enter), lub przeciągnięcie pliku na okno. Błąd
  wczytywania (brak pliku, nieobsługiwany aparat, uszkodzony plik) pojawia się na czerwono pod polem.
* **Podgląd**: zmniejszona kopia (dane z matrycy łączone 2×2 i uśredniane do ok. 1600 px) liczona przez silnik na
  osobnym wątku. Ruch suwaka przerywa trwający render i uruchamia nowy, więc okno się nie blokuje. Obok czas renderu
  w ms i histogram RGB.
* **Suwaki**: ekspozycja (EV), balans bieli (*As shot* z aparatu albo temperatura w K i odcień), kontrast (krzywa
  potęgowa wokół szarości 18%), *Reset*.
* **Eksport**: ścieżka z rozszerzeniem `.jpg`, `.png` lub `.tif`; plik w pełnej rozdzielczości liczony w tle.
* **Help** (menu u góry): krótka pomoc. Teksty interfejsu są po angielsku, bo domyślna czcionka Dear ImGui nie ma
  polskich znaków.

Na Linuksie GLFW wymaga nagłówków X11/OpenGL: `sudo apt install libxinerama-dev libxcursor-dev xorg-dev
libglu1-mesa-dev pkg-config`.

## Ton i filtry (etap 6)

Wszystko napisane ręcznie, na kafelkach z marginesem równym promieniowi filtra (wynik bez szwów, test
`TiledRender.FiltersHaveNoSeamsBetweenTiles`):

* **Gorące piksele**: na mozaice przed demozaikowaniem; piksel ponad 2× jaśniejszy od wszystkich 8 sąsiadów tego samego
  koloru zastępuje mediana sąsiadów.
* **Odzyskiwanie świateł**: balans bieli bez obcinania; kanał przepalony na matrycy jest odtwarzany z najjaśniejszego
  nieprzepalonego (więc przepalone niebo nie robi się różowe), a światła powyżej 0,8 są łagodnie „zawijane” zamiast
  obcięte. Na próbce iPhone XS przepalony obszar spada z 0,13% do 0,016% pikseli.
* **Krzywa tonalna**: monotoniczny spline kubiczny (Fritsch–Carlson) przez cztery punkty sterowane suwakami *Shadows*
  i *Highlights*; spline monotoniczny nie odwraca tonów.
* **Nasycenie**: w liniowej Rec.2020 względem luminancji piksela (luminancja się nie zmienia).
* **Auto-ekspozycja** (przycisk *Auto*): mediana luminancji z histogramu podglądu sprowadzana do szarości 18%.
* **Odszumianie**: filtr bilateralny (waga odległości × waga różnicy luminancji, krawędzie zostają).
* **Wyostrzanie**: unsharp mask na separowalnym rozmyciu Gaussa (siła, promień).

Na podglądzie promienie filtrów są zmniejszone proporcjonalnie do skali podglądu (przybliżenie), eksport używa pełnych.

## Potok przetwarzania (etap 3)

Każdy algorytm jest napisany ręcznie w module `rawdev.pipeline` ([src/pipeline](src/pipeline)); każdy etap to osobny typ
z własnymi parametrami, spełniający koncept `PipelineStage` (`process(wejście, wyjście, parametry)`):

1. **Czerń i normalizacja** (`BlackLevelStage`): odjęcie czerni wspólnej, per kanał i wzorca DNG, skalowanie do
   `float` [0, 1] (biel → 1).
2. **Balans bieli** (`WhiteBalanceStage`): mnożniki z aparatu, światło dzienne z macierzy aparatu, ręczne RGB albo
   temperatura/odcień (punkt bieli z krzywej światła dziennego CIE lub krzywej Plancka, przeliczony macierzą aparatu);
   po pomnożeniu obcięcie do 1, żeby prześwietlenia nie robiły się różowe.
3. **Demozaikowanie bilinearne** (`BilinearDemosaicStage`): brakujący kolor to średnia sąsiadów 3×3 tego koloru;
   działa dla RGGB, BGGR, GRBG i GBRG. Apple ProRAW (liniowe RGB) pomija ten krok.
4. **Kolor** (`ColorMatrixStage`): kamera → XYZ → liniowa Rec.2020 (przestrzeń robocza), wiersze macierzy
   znormalizowane tak, że biel kamery daje biel.
5. **Wyjście** (`OutputEncodeStage`): Rec.2020 → sRGB (macierz `constexpr`), obcięcie i krzywa sRGB z tablicy LUT
   liczonej w czasie kompilacji (`constexpr` exp/log, interpolacja liniowa, błąd < 2·10⁻⁵).
6. **Orientacja** (`OrientationStage`): wszystkie 8 przypadków EXIF.

Zgodność z wzorcem: test `DcrawReferenceTest` wywołuje te same pliki przez `dcraw_process` z LibRaw (tylko w testach)
ustawione na te same założenia i porównuje wynik 16-bitowy. Zmierzone PSNR: 74,6–83,8 dB na sześciu próbkach (Panasonic,
Sony, Nikon, Canon, iPhone Bayer i ProRAW); próg w teście to 60 dB i średnia różnica kanału poniżej 0,1 %.

## Wymagania

| System | Kompilator | Narzędzia |
|---|---|---|
| Windows 10/11 | MSVC z Build Tools for Visual Studio 2022 (17.10 lub nowszy) | CMake ≥ 3.28, Ninja, vcpkg |
| Linux | GCC 14 lub Clang 19 (z `clang-scan-deps-19`) | CMake ≥ 3.28, Ninja ≥ 1.11, vcpkg |
| macOS | LLVM z Homebrew (nie Apple Clang) | CMake ≥ 3.28, Ninja, vcpkg |

Zależności (LibRaw, libjpeg-turbo, libpng, libtiff, Boost.Signals2, Boost.Program_options, nlohmann/json, GLFW,
Dear ImGui, GoogleTest, Google Benchmark i kokkos/mdspan) instaluje automatycznie vcpkg w trybie manifestu (`vcpkg.json`, wersje
przypięte przez `builtin-baseline`). CLion ma wbudowane CMake i Ninja, więc w nim wystarczy kompilator i vcpkg.

### vcpkg (jednorazowo)

```powershell
git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
C:\dev\vcpkg\bootstrap-vcpkg.bat
[Environment]::SetEnvironmentVariable("VCPKG_ROOT", "C:\dev\vcpkg", "User")
```

Na Linuksie i macOS analogicznie: `git clone ... ~/vcpkg && ~/vcpkg/bootstrap-vcpkg.sh`, a w `~/.bashrc` lub
`~/.zshrc` dopisać `export VCPKG_ROOT=~/vcpkg`. Po ustawieniu zmiennej uruchom ponownie terminal lub CLion.

## Budowanie

Każdy preset workflow wykonuje konfigurację, kompilację i testy jednym poleceniem.

### Windows (MSVC + Ninja)

W **Developer PowerShell for VS 2022** (żeby `cl.exe` był w `PATH`):

```powershell
cmake --workflow --preset windows-msvc-debug
```

Program: `build\windows-msvc-debug\src\rawdev.exe`. Wersja zoptymalizowana: preset `windows-msvc-release`.

### Linux (GCC 14 lub Clang 19)

```bash
sudo apt install g++-14 clang-19 clang-tools-19 ninja-build
cmake --workflow --preset linux-gcc-debug     # albo linux-clang-debug
```

Build z AddressSanitizer i UndefinedBehaviorSanitizer: `cmake --workflow --preset linux-clang-asan`.

### macOS

Instrukcja dla CLion i LLVM z Homebrew: [docs/BUILD_macOS.md](docs/BUILD_macOS.md).

### CLion

1. *File → Open* i wskaż katalog repozytorium.
2. CLion wczyta `CMakePresets.json`. W *Settings → Build, Execution, Deployment → CMake* włącz preset dla swojego
   systemu (na Windows `Windows MSVC Debug`), a profile, których nie używasz, możesz wyłączyć.
3. Na Windows w *Settings → Build, Execution, Deployment → Toolchains* musi istnieć toolchain **Visual Studio**
   (wskazujący na Build Tools 2022, architektura `amd64`). Preset jest z nim powiązany.
4. Zmienna `VCPKG_ROOT` musi być widoczna dla CLion (ustawiona przed jego uruchomieniem).

### Ręcznie, krok po kroku

```bash
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug
ctest --preset linux-gcc-debug
```

## Silnik (etap 4)

Biblioteka `rawdev::engine` ([src/engine](src/engine)) wykonuje etapy potoku na kafelkach 256×256 równolegle:

* **Pula wątków** (`ThreadPool`): stałe wątki `std::jthread`, kafelki pobierane dynamicznie ze wspólnego licznika
  atomowego, więc szybkie rdzenie P biorą więcej kafelków niż wolniejsze E. Liczba wątków od 1 do
  `hardware_concurrency`. Wyjątek z kafelka jest przechowywany i rzucany w wątku wywołującym.
* **Anulowanie**: `std::stop_token` sprawdzany między kafelkami; `CancellableTask` uruchamia render na `std::jthread`
  i przechowuje wyjątek pracy jako `std::exception_ptr` zamiast kończyć program.
* **Fuzja operacji punktowych**: balans bieli, ekspozycja, macierz kamera → Rec.2020, Rec.2020 → sRGB i gamma w jednym
  przejściu po kafelku (`pipeline::FusedPointStage`). Balans bieli jest za demozaikowaniem, więc wynik demozaikowania
  nie zależy od ustawień użytkownika.
* **Cache etapów** (`DevelopSession`): wynik każdego etapu jest przechowywany; setter parametru emituje sygnał
  Boost.Signals2, który unieważnia jego etap i kolejne. Demozaikowanie liczy się raz na plik.
* **Profiler**: czas każdego etapu (`std::chrono::steady_clock`) w `last_profile()`.

Wynik z kafelkami jest bit w bit taki sam jak bez kafelków (test `TiledRenderTest` dla różnych rozmiarów kafelków,
liczby wątków, orientacji i nierównych wymiarów). Benchmark (`bench/`, Release, i7-1260P, 24 Mpx, cały potok):

| Wątki | Czas | Przepustowość |
|---|---|---|
| 1 | 816 ms | 29 Mpx/s |
| 2 | 504 ms | 48 Mpx/s |
| 4 | 484 ms | 50 Mpx/s |
| 8 | 399 ms | 60 Mpx/s |
| 16 | 259 ms | 93 Mpx/s |

## Testy

Testy jednostkowe są napisane w GoogleTest i uruchamiane przez `ctest` (krok `test` w presetach workflow). Sprawdzają
moduł `rawdev.core` (`Image<T, N>`, widoki `mdspan`, ochronę przed przepełnieniem rozmiaru, macierze 3×3), anulowanie
zadań `std::jthread` oraz wczytywanie RAW: brak pliku, plik z losowych bajtów, obcięty plik i DNG z JPEG XL zwracają
właściwy `LoadError`, a poprawne pliki dają metadane zgodne z tym, co raportuje LibRaw. Testy potoku sprawdzają kryterium
każdego algorytmu (czerń → 0, szara karta → R = G = B, jednolity Bayer w czterech układach, powrót XYZ ↔ sRGB/Rec.2020,
LUT zgodna ze wzorem, 8 orientacji), eksport dekodują z powrotem libjpeg/libpng/libtiff (wymiary, wartości, profil ICC),
a całość jest porównywana z `dcraw_process` (PSNR).

### Pliki testowe RAW

Testy na prawdziwych zdjęciach używają próbek z [raw.pixls.us](https://raw.pixls.us) (licencja CC0). Pliki nie
trafiają do repozytorium: skrypt pobiera je do katalogu `testdata/raw/` (ignorowanego przez git) i sprawdza ich SHA-256.
Działa tak samo na Windows, Linux i macOS:

```bash
cmake -P scripts/fetch_test_data.cmake                          # zestaw CI (~85 MB)
cmake -DRAWDEV_SAMPLE_SET=full -P scripts/fetch_test_data.cmake  # dodatkowe aparaty
```

Zestaw CI: Panasonic RW2, Canon CR3, Sony ARW, Nikon NEF, iPhone XS DNG (Bayer), iPhone 12 Pro (Apple ProRAW) i Fujifilm X-S10
(X-Trans). Bez pobranych plików testy na próbkach są pomijane (`SKIPPED`); w CI zmienna `RAWDEV_REQUIRE_TEST_DATA=1`
zamienia brak pliku w błąd. Inny katalog z próbkami można wskazać zmienną `RAWDEV_TEST_DATA_DIR`.

## Styl kodu

* Formatowanie: `.clang-format` (sprawdzane w CI przez clang-format 18.1.8). Lokalnie:
  `pip install clang-format==18.1.8`, potem `clang-format -i` na zmienionych plikach.
* Analiza statyczna: `.clang-tidy` z zestawem reguł opartym na C++ Core Guidelines.
* Kod, komentarze i commity po angielsku.

## Struktura repozytorium

```
src/
  core/      moduł rawdev.core: Image<T, N>, widoki mdspan, macierze 3x3, później kafelki i LUT-y
  engine/    silnik: pula wątków, kafelki, anulowanie, cache etapów (Boost.Signals2), profiler
  io/        moduł rawdev.io: wczytywanie RAW (LibRaw), eksport JPEG/PNG16/TIFF16 z profilem ICC, później JSON
  pipeline/  moduł rawdev.pipeline: etapy potoku (czerń, balans bieli, demozaikowanie, kolor, gamma, orientacja)
  ui/        okno: GLFW + OpenGL 3.3 + Dear ImGui (app.cpp) i testowalna logika (moduł rawdev.ui)
  cli/       moduł rawdev.cli: opcje wiersza poleceń (Boost.Program_options)
  batch/     tryb wsadowy: rozwijanie wejść, równoległy eksport
  settings/  ustawienia w JSON (pliki obok zdjęć, presety)
  main.cpp
tests/       testy GoogleTest
bench/       benchmark Google Benchmark (1..N wątków)
cmake/       moduły CMake (flagi kompilatora, wybór implementacji mdspan), triplety vcpkg
scripts/     pobieranie plików testowych RAW
docs/        dokumentacja, w tym OGRANICZENIA.md
```

## Zagadnienia zaawansowanego C++

| Zagadnienie | Gdzie |
|---|---|
| Moduły C++20 | [src/core/core.cppm](src/core/core.cppm), import w [src/main.cpp](src/main.cpp) i testach |
| `std::mdspan` (z planem B: kokkos/mdspan) | [src/core/include/rawdev/core/mdspan.hpp](src/core/include/rawdev/core/mdspan.hpp), [cmake/MdspanBackend.cmake](cmake/MdspanBackend.cmake) |
| `std::jthread` + `std::stop_token` | [src/engine/cancellable_task.cpp](src/engine/cancellable_task.cpp) |
| Szablon klasy + koncept typu piksela: `Image<T, Channels>`, `PixelComponent` | [src/core/image.cppm:30](src/core/image.cppm#L30), [src/core/image.cppm:69](src/core/image.cppm#L69) |
| Partycje modułów (`rawdev.core:image`, `rawdev.core:matrix`) | [src/core/core.cppm](src/core/core.cppm) |
| Widoki `mdspan` na płaszczyznach obrazu bez kopiowania | [src/core/image.cppm:116](src/core/image.cppm#L116) |
| `std::expected`: rozmiar obrazu bez przepełnienia, błędy wczytywania RAW | [src/core/image.cppm:88](src/core/image.cppm#L88), [src/io/io.cppm:225](src/io/io.cppm#L225) |
| `std::variant`: Bayer albo liniowe RGB (ProRAW) | [src/io/io.cppm:209](src/io/io.cppm#L209), użycie w [src/main.cpp:43](src/main.cpp#L43) |
| `constexpr`: macierze 3×3 i ich odwracanie (sprawdzane `static_assert`) | [src/core/matrix.cppm:47](src/core/matrix.cppm#L47), [tests/matrix_test.cpp](tests/matrix_test.cpp) |
| `std::jthread` + `std::stop_token`: pula wątków i anulowanie renderu między kafelkami | [src/engine/thread_pool.cpp](src/engine/thread_pool.cpp), [src/engine/engine.cpp](src/engine/engine.cpp) |
| Koncept `TileableStage` (etapy dzielone na kafelki) | [src/pipeline/pipeline.cppm](src/pipeline/pipeline.cppm) |
| `std::views` + `std::ranges::to`: lista kafelków siatki | [src/engine/engine.cpp](src/engine/engine.cpp) |
| Boost.Signals2: unieważnianie cache etapów | [src/engine/invalidation_signal.cpp](src/engine/invalidation_signal.cpp) |
| Koncept `PipelineStage` dla etapów potoku | [src/pipeline/pipeline.cppm:56](src/pipeline/pipeline.cppm#L56) |
| `std::variant`: historia undo/redo (zmiany grup parametrów) | [src/ui/ui.cppm](src/ui/ui.cppm), [src/ui/ui.cpp](src/ui/ui.cpp) |
| `std::ranges`/`std::views`: wybór plików wejściowych trybu wsadowego | [src/batch/batch.cpp](src/batch/batch.cpp) |
| `std::expected`: błędy plików ustawień JSON | [src/settings/include/rawdev/settings/settings_file.hpp](src/settings/include/rawdev/settings/settings_file.hpp) |
| `std::variant` + `std::visit`: tryby balansu bieli | [src/pipeline/pipeline.cppm:190](src/pipeline/pipeline.cppm#L190), [src/pipeline/develop.cpp:89](src/pipeline/develop.cpp#L89) |
| `constexpr`: LUT gamma sRGB i macierze Rec.2020/sRGB liczone w czasie kompilacji | [src/pipeline/gamma.cppm:113](src/pipeline/gamma.cppm#L113), [src/pipeline/color.cppm:30](src/pipeline/color.cppm#L30) |
| `std::ranges` (algorytmy) | [src/io/raw_loader.cpp:132](src/io/raw_loader.cpp#L132), [src/io/tiff_scan.cpp:92](src/io/tiff_scan.cpp#L92) |

Lista będzie uzupełniana wraz z kolejnymi etapami.

## Znane ograniczenia

Ograniczenia platform i kompilatorów oraz przyjęte obejścia: [docs/OGRANICZENIA.md](docs/OGRANICZENIA.md).

## Licencja

Kod RawDev: MIT, zobacz [LICENSE](LICENSE).

Eksport korzysta z libjpeg-turbo (licencje IJG/BSD), libpng (licencja libpng) i libtiff (licencja libtiff), które
pozwalają na linkowanie statyczne. RawDev korzysta też z biblioteki [LibRaw](https://www.libraw.org) (licencja LGPL-2.1 lub CDDL-1.0, do wyboru). Żeby nie
przenosić wymagań LGPL na kod projektu, LibRaw jest zawsze linkowana **dynamicznie**: na Windows jako DLL
(`raw_r.dll` obok `rawdev.exe`), na Linux i macOS jako biblioteka współdzielona dzięki własnym tripletom vcpkg
(`cmake/triplets/x64-linux-rawdev.cmake`, `cmake/triplets/arm64-osx-rawdev.cmake`), które budują dynamicznie tylko
LibRaw. Użytkownik może więc podmienić bibliotekę na własną wersję. LibRaw służy wyłącznie do odczytu pliku
i metadanych; całą obróbkę obrazu RawDev wykonuje własnym kodem.
