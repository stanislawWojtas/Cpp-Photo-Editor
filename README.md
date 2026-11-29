# RawDev: wywoływarka zdjęć RAW w C++

[![CI](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml/badge.svg)](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml)

RawDev to studencki program w C++23 do „wywoływania” zdjęć RAW, czyli zamiany surowych danych z matrycy aparatu
na gotowe zdjęcie. Plik RAW odczytuje biblioteka LibRaw, a cały potok obróbki (czerń, balans bieli, demozaikowanie,
kolor, odzyskiwanie świateł, krzywa tonalna, odszumianie, wyostrzanie) jest napisany ręcznie i liczony równolegle na
kafelkach. Program ma okno z podglądem na żywo (Dear ImGui) i tryb wsadowy w wierszu poleceń.

![Okno RawDev](docs/screenshot.png)

## Funkcje

* Wczytywanie RAW z większości aparatów (CR2, CR3, NEF, ARW, RW2, ORF, RAF z matrycą Fujifilm X-Trans, DNG, także
  Apple ProRAW) z czytelnymi błędami dla brakujących, uszkodzonych i nieobsługiwanych plików (Foveon, DNG z JPEG XL).
* Potok napisany ręcznie: czerń, usuwanie gorących pikseli, demozaikowanie dwuliniowe (mozaika Bayera 2×2 i Fujifilm
  X-Trans 6×6), balans bieli (z aparatu,
  temperatura/odcień, ręczny), macierz koloru kamera → XYZ → Rec.2020 → sRGB, odzyskiwanie przepalonych świateł,
  ekspozycja, kontrast, cienie/światła (monotoniczny spline), nasycenie, filtr bilateralny, unsharp mask, gamma sRGB
  z tablicy liczonej w czasie kompilacji, orientacja z aparatu, obrót o 90°, prostowanie o dowolny kąt (interpolacja
  dwuliniowa, bez pustych rogów) i kadrowanie.
* Zgodność z wzorcem: wynik bez dodatkowych korekt różni się od `dcraw_process` z LibRaw o 66–84 dB PSNR (66 dB to
  X-Trans, reszta to aparaty z mozaiką Bayera).
* Silnik: kafelki 256×256 na puli wątków, anulowanie przestarzałego renderu, pamięć podręczna etapów (Boost.Signals2),
  pomiar czasu etapów.
* Okno: podgląd na żywo z licznikiem ms, histogram RGB, auto-ekspozycja, cofanie/ponawianie (Ctrl+Z / Ctrl+Y),
  ustawienia zapisywane obok zdjęcia, presety, eksport w pełnej rozdzielczości, okno pomocy.
* Eksport JPEG (8 bit), PNG i TIFF (16 bit) z profilem ICC sRGB.
* Tryb wsadowy (Boost.Program_options): foldery i wzorce `*.dng`, preset, równoległy zapis, pomijanie złych plików.

## Budowanie krok po kroku

Potrzebne: CMake ≥ 3.28, Ninja ≥ 1.11, vcpkg i kompilator C++23 z modułami: MSVC 2022 (17.10+), GCC 14, Clang 19 albo
LLVM z Homebrew na macOS. Wszystkie biblioteki (LibRaw, libjpeg-turbo, libpng, libtiff, Boost.Signals2,
Boost.Program_options, nlohmann/json, GLFW, Dear ImGui, portable-file-dialogs, GoogleTest, Google Benchmark,
kokkos/mdspan) instaluje vcpkg
z pliku `vcpkg.json`; pierwsza konfiguracja trwa przez to kilkanaście minut.

### 1. vcpkg (jednorazowo)

Windows (PowerShell):

```powershell
git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
C:\dev\vcpkg\bootstrap-vcpkg.bat
[Environment]::SetEnvironmentVariable("VCPKG_ROOT", "C:\dev\vcpkg", "User")
```

Linux / macOS:

```bash
git clone https://github.com/microsoft/vcpkg.git ~/vcpkg && ~/vcpkg/bootstrap-vcpkg.sh
echo 'export VCPKG_ROOT="$HOME/vcpkg"' >> ~/.bashrc     # na macOS: ~/.zshrc
```

Po ustawieniu `VCPKG_ROOT` uruchom ponownie terminal i CLion.

### 2a. Windows: CLion z MSVC

1. Zainstaluj *Build Tools for Visual Studio 2022* (składnik „Programowanie aplikacji klasycznych w C++”) i CLion.
2. CLion: *File → Open* → katalog repozytorium. CLion wczyta `CMakePresets.json`.
3. *Settings → Build, Execution, Deployment → Toolchains*: dodaj toolchain **Visual Studio** (Build Tools 2022,
   architektura `amd64`).
4. *Settings → Build, Execution, Deployment → CMake*: włącz profil **Windows MSVC Release** (do pracy także *Debug*).
5. Zbuduj cel `rawdev` i uruchom go (okno). Testy: cel `rawdev_tests` albo *Run → All CTest*.

Ten sam build z wiersza poleceń, w *Developer PowerShell for VS 2022*:

```powershell
cmake --workflow --preset windows-msvc-release
.\build\windows-msvc-release\src\rawdev.exe
```

### 2b. Linux (Ubuntu 24.04)

```bash
sudo apt install g++-14 ninja-build cmake pkg-config \
    libxinerama-dev libxcursor-dev xorg-dev libglu1-mesa-dev autoconf autoconf-archive automake libtool
cmake --workflow --preset linux-gcc-release
./build/linux-gcc-release/src/rawdev
```

Okno wyboru pliku (*Browse...*) korzysta na Linuksie z programu `zenity` albo `kdialog` (`sudo apt install zenity`).
Bez nich ścieżkę wpisuje się ręcznie albo przeciąga plik na okno.

Clang: `sudo apt install clang-19 clang-tools-19` i preset `linux-clang-release` (Clang 18 nie wystarcza, zobacz
[OGRANICZENIA.md](docs/OGRANICZENIA.md) #9). Build z AddressSanitizer i UBSan: `cmake --workflow --preset
linux-clang-asan`.

### 2c. macOS (krótko)

Potrzebny jest LLVM z Homebrew (`brew install llvm cmake ninja`), bo Apple Clang nie ma `std::jthread`. Preset
`macos-llvm-*` zakłada prefiks Homebrew `/opt/homebrew` (Apple Silicon); na Macu z procesorem Intel Homebrew jest
w `/usr/local` i trzeba nadpisać ścieżki w `CMakeUserPresets.json`. Szczegóły: [docs/BUILD_macOS.md](docs/BUILD_macOS.md).

## Skąd wziąć pliki RAW

* [raw.pixls.us](https://raw.pixls.us): próbki z setek aparatów na licencji CC0. Zestaw używany w testach pobiera
  skrypt (sprawdza SHA-256, pliki trafiają do ignorowanego katalogu `testdata/raw/`):
  ```bash
  cmake -P scripts/fetch_test_data.cmake                          # zestaw testowy (~85 MB)
  cmake -DRAWDEV_SAMPLE_SET=full -P scripts/fetch_test_data.cmake  # dodatkowe aparaty
  ```
* iPhone: zdjęcie w formacie RAW/ProRAW (Ustawienia → Aparat → Formaty) daje plik DNG; aplikacje w trybie
  „Pro” (np. Lightroom Mobile) zapisują DNG z mozaiką Bayera także na modelach bez ProRAW.

## Użycie

### Okno

```bash
rawdev                      # samo okno
rawdev --gui zdjecie.cr3    # okno od razu z tym zdjęciem
```

* **Otwieranie**: *Browse...*, **File → Open...** albo Ctrl+O otwiera systemowe okno wyboru pliku (startuje w folderze
  otwartego zdjęcia i pokazuje pliki RAW). Można też wpisać ścieżkę w polu *RAW file* i nacisnąć *Open* (Enter) albo
  przeciągnąć plik na okno. Błąd wczytywania pojawia się na czerwono.
* **Develop**: ekspozycja (EV) z przyciskiem *Auto* (z histogramu), balans bieli (*As shot* albo temperatura
  i odcień), kontrast, odzyskiwanie świateł, cienie, światła, nasycenie. **Detail**: odszumianie, wyostrzanie
  (siła, promień).
* **Suwaki**: obok każdego jest pole, w które można wpisać dokładną wartość. Podwójne kliknięcie nazwy suwaka
  przywraca wartość domyślną. Nazwa suwaka lub checkboxa, który różni się od wartości domyślnej, jest pomarańczowa.
* **Preview**: *Show original* (klawisz `\`) pokazuje zdjęcie bez twoich zmian, do porównania przed/po. *Show
  clipping* (klawisz `J`) zaznacza przepalone światła na czerwono i czarne cienie na niebiesko. Pod spodem czas
  ostatniego renderu w ms i histogram RGB. Ruch suwaka przerywa trwający render, więc okno się nie blokuje.
* **Presets**: lista zapisanych presetów (wybór od razu stosuje preset, Ctrl+Z cofa), pole nazwy z *Save* i *Delete*.
  Presety to pliki JSON w `~/Library/Application Support/RawDev/presets` (macOS), `%APPDATA%\RawDev\presets`
  (Windows) albo `~/.config/rawdev/presets` (Linux). W *Preset file* można wczytać lub zapisać preset pod dowolną
  ścieżką, np. dla wiersza poleceń.
* **Crop & rotate**: *Rotate left/right* obraca o 90° (kadr obraca się razem ze zdjęciem), *Straighten* prostuje
  o ±45°. *Crop...* pokazuje całe zdjęcie z ramką kadru: przeciąga się rogi, krawędzie albo środek, *Ratio* trzyma
  proporcje (1:1, 4:3, 3:2, 16:9, pionowe, oryginalne), Enter zatwierdza, Esc cofa. Kadr i obrót zapisują się
  w ustawieniach zdjęcia (tryb wsadowy też je stosuje), ale nie w presetach ani przy *Paste settings*.
* **Zoom**: kółko myszy przybliża w miejscu kursora (do 400%), przeciąganie przesuwa zdjęcie, podwójne kliknięcie
  przełącza *Fit* / *100%* (Ctrl+0 / Ctrl+1). Powyżej rozdzielczości podglądu w tle liczy się całe zdjęcie w pełnej
  rozdzielczości, więc przy 100% widać prawdziwe piksele.
* **Export**: ścieżka `.jpg`, `.png` lub `.tif`, plik w pełnej rozdzielczości liczony w tle.
* **Edit → Undo/Redo** (Ctrl+Z / Ctrl+Y), **Edit → Copy/Paste settings** (Ctrl+Shift+C / Ctrl+Shift+V: ustawienia
  przez schowek, np. na następne zdjęcie) i **Help**.

Ustawienia każdego zdjęcia zapisują się w `zdjecie.cr3.rawdev.json` obok niego i wracają przy ponownym otwarciu.
Teksty okna są po angielsku, bo domyślna czcionka Dear ImGui nie ma polskich znaków.

### Wiersz poleceń

```bash
rawdev --help                                             # wszystkie opcje
rawdev --info zdjecie.nef                                 # metadane pliku RAW
rawdev zdjecie.nef -o wynik.tif                           # jeden plik, TIFF 16 bit
rawdev --preset wyglad.json --out ./jpg ./zdjecia/*.dng   # cała seria z presetem
rawdev --format png --threads 8 --wb 5500K ./zdjecia      # wszystkie RAW-y z folderu
rawdev --build-info                                       # kompilator, biblioteki
```

Wejściem mogą być pliki, foldery albo wzorce `*`/`?` (na Windows program rozwija je sam). Bez `--preset` każdy plik
dostaje swoje ustawienia z `.rawdev.json`, jeśli istnieje. Plik, którego nie da się wywołać, jest pomijany
z komunikatem; kod wyjścia 0 oznacza sukces, 2 częściowy błąd, 1 brak udanych plików. Pliki o tej samej nazwie z różnych
folderów dostają końcówkę `_2`, `_3`. Ścieżki z polskimi znakami działają (na Windows `wmain`).

## Jak to działa

```mermaid
flowchart LR
  A[plik RAW] -->|LibRaw| B[mozaika 16 bit + metadane]
  B --> C[czerń, normalizacja]
  C --> D[gorące piksele]
  D --> E[demozaikowanie bilinearne]
  E --> F["jedno przejście punktowe:<br/>balans bieli, odzyskiwanie świateł,<br/>ekspozycja, macierz → Rec.2020,<br/>kontrast, nasycenie, → sRGB, gamma, krzywa"]
  F --> G[odszumianie bilateralne]
  G --> H[unsharp mask]
  H --> I["orientacja z aparatu<br/>+ obrót o 90°"]
  I --> K[prostowanie]
  K --> L[kadr]
  L --> J[podgląd / JPEG, PNG, TIFF]
```

Każdy etap to osobny typ spełniający koncept `PipelineStage`; etapy dzielone na kafelki spełniają `TileableStage`
i zapisują tylko swój kafelek wyniku (filtry czytają co najwyżej `radius` pikseli poza nim, etapy geometrii dowolne
piksele niezmienianego wejścia), więc wynik z kafelkami jest bit w bit taki sam jak bez nich. Demozaikowanie nie
zależy od żadnego suwaka, więc w oknie liczy się raz na plik; zmiana suwaka przelicza tylko etapy za nim
(unieważnianie przez Boost.Signals2), a obrót, prostowanie i kadr tylko etapy geometrii na końcu.

```
src/
  core/      moduł rawdev.core: Image<T, N>, widoki mdspan, macierze 3×3, Region
  io/        moduł rawdev.io: wczytywanie RAW (LibRaw), eksport JPEG/PNG/TIFF z profilem ICC
  pipeline/  moduł rawdev.pipeline: etapy potoku, krzywa tonalna, filtry
  engine/    silnik: pula wątków, kafelki, anulowanie, cache etapów, profiler (nagłówek + .cpp)
  settings/  ustawienia w JSON (pliki obok zdjęć, presety)
  batch/     tryb wsadowy: rozwijanie wejść, równoległy zapis
  cli/       moduł rawdev.cli: opcje wiersza poleceń (Boost.Program_options)
  ui/        okno (app.cpp) i testowalna logika okna (moduł rawdev.ui)
  main.cpp   bez argumentów okno, z argumentami wiersz poleceń
tests/       GoogleTest
bench/       Google Benchmark
```

## Testy i benchmark

```bash
ctest --preset windows-msvc-release          # albo linux-gcc-debug itd.
```

Testy (GoogleTest) obejmują po jednym prostym teście na algorytm (czerń → 0, szara karta → R = G = B, krzywa zachowuje
0 i 1, gorący piksel znika, Gauss na stałym obrazie nic nie zmienia…), wczytywanie uszkodzonych plików, eksport
(pliki dekodowane z powrotem), kafelki bez szwów, anulowanie renderu, JSON, undo/redo, tryb wsadowy z uszkodzonym
plikiem i porównanie całości z `dcraw_process` (PSNR ≥ 60 dB). Testy na prawdziwych zdjęciach używają plików
z `scripts/fetch_test_data.cmake`; bez nich są pomijane.

Benchmark całego potoku na klatce 24 Mpx, 1 i N wątków (build Release):

```bash
./build/windows-msvc-release/bench/rawdev_bench --benchmark_counters_tabular=true
```

| Wątki | Czas (24 Mpx) | Przepustowość |
|---|---|---|
| 1 | 3958 ms | 6 Mpx/s |
| 2 | 1843 ms | 13 Mpx/s |
| 4 | 964 ms | 25 Mpx/s |
| 8 | 601 ms | 40 Mpx/s |
| 16 | 613 ms | 39 Mpx/s |

Pomiar: Intel i7-1260P (4 rdzenie P + 8 E, 16 wątków), Windows, MSVC Release, ustawienia domyślne (czerń, gorące
piksele, demozaikowanie, operacje punktowe). Osiem wątków daje 6,6× przyspieszenia; powyżej ograniczeniem jest
przepustowość pamięci i wolniejsze rdzenie E.

CI (GitHub Actions) przy każdym PR: format (clang-format 18.1.8), Windows MSVC i Linux GCC 14. Pełna macierz (Windows
Debug, Linux Clang 19, Clang z ASan + UBSan, macOS z Homebrew LLVM) uruchamia się ręcznie:
`gh workflow run ci.yml -f full=true`.

## Zagadnienia C++ w kodzie

| Zagadnienie | Gdzie |
|---|---|
| Moduły C++20 (z partycjami) | [src/core/core.cppm:14](src/core/core.cppm#L14), [src/core/image.cppm:23](src/core/image.cppm#L23), [src/pipeline/pipeline.cppm:36](src/pipeline/pipeline.cppm#L36) |
| Szablon klasy + koncept typu piksela: `Image<T, Channels>`, `PixelComponent` | [src/core/image.cppm:30](src/core/image.cppm#L30), [src/core/image.cppm:70](src/core/image.cppm#L70) |
| Koncepty etapów potoku `PipelineStage`, `TileableStage` | [src/pipeline/pipeline.cppm:67](src/pipeline/pipeline.cppm#L67), [src/pipeline/pipeline.cppm:83](src/pipeline/pipeline.cppm#L83) |
| `std::variant` + `std::visit`: tryby balansu bieli, Bayer vs ProRAW, historia undo/redo | [src/pipeline/pipeline.cppm:404](src/pipeline/pipeline.cppm#L404), [src/io/io.cppm:209](src/io/io.cppm#L209), [src/ui/ui.cppm:108](src/ui/ui.cppm#L108), [src/ui/ui.cpp:134](src/ui/ui.cpp#L134) |
| `std::expected`: błędy wczytywania RAW, eksportu, ustawień JSON, rozmiaru obrazu | [src/io/io.cppm:225](src/io/io.cppm#L225), [src/io/io.cppm:274](src/io/io.cppm#L274), [src/settings/include/rawdev/settings/settings_file.hpp:37](src/settings/include/rawdev/settings/settings_file.hpp#L37), [src/core/image.cppm:88](src/core/image.cppm#L88) |
| `std::ranges` / `std::views`: siatka kafelków, wybór plików trybu wsadowego | [src/engine/engine.cpp:33](src/engine/engine.cpp#L33), [src/batch/batch.cpp:132](src/batch/batch.cpp#L132) |
| `std::chrono`: profiler etapów | [src/engine/clock.cpp:9](src/engine/clock.cpp#L9), [src/engine/include/rawdev/engine/engine.hpp:87](src/engine/include/rawdev/engine/engine.hpp#L87) |
| `std::mdspan` (plan B: kokkos/mdspan): widoki 2D na płaszczyznach obrazu | [src/core/include/rawdev/core/mdspan.hpp:18](src/core/include/rawdev/core/mdspan.hpp#L18), [src/core/image.cppm:116](src/core/image.cppm#L116) |
| `std::jthread` + `std::stop_token`: pula wątków, anulowanie renderu między kafelkami | [src/engine/thread_pool.cpp:75](src/engine/thread_pool.cpp#L75), [src/engine/thread_pool.cpp:42](src/engine/thread_pool.cpp#L42), [src/engine/cancellable_task.cpp:8](src/engine/cancellable_task.cpp#L8) |
| `constexpr`: tablica gamma sRGB i macierze Rec.2020/sRGB liczone w czasie kompilacji | [src/pipeline/gamma.cppm:113](src/pipeline/gamma.cppm#L113), [src/pipeline/color.cppm:30](src/pipeline/color.cppm#L30) |

Boost:

| Biblioteka | Gdzie i po co |
|---|---|
| Boost.Signals2 | [src/engine/invalidation_signal.cpp:11](src/engine/invalidation_signal.cpp#L11): zmiana parametru emituje sygnał, a cache silnika unieważnia swój etap i kolejne ([src/engine/engine.cpp:165](src/engine/engine.cpp#L165)) |
| Boost.Program_options | [src/cli/cli.cpp:120](src/cli/cli.cpp#L120): opcje wiersza poleceń i `--help` |

## Znane ograniczenia

Ograniczenia kompilatorów, platform i bibliotek oraz przyjęte obejścia (m.in. GCC 14 i moduły, Clang 18 bez
`std::expected`, tolerancja 64 KiB przy wykrywaniu obciętych plików RAW): [docs/OGRANICZENIA.md](docs/OGRANICZENIA.md).
Scenariusz prezentacji: [docs/DEMO.md](docs/DEMO.md).

## Autorzy i podział prac

Projekt zrobiliśmy we dwóch. Każdy odpowiadał za swoją część programu, razem z jej testami i dokumentacją.

**Stanisław Wojtas: rdzeń programu i obróbka obrazu**

* Architektura: moduły C++20, koncepty `PipelineStage` i `TileableStage`, budowanie (CMake, vcpkg, presety) i CI
  na Windows, Linux i macOS, z obejściami ograniczeń kompilatorów opisanymi w
  [docs/OGRANICZENIA.md](docs/OGRANICZENIA.md).
* Wczytywanie RAW przez LibRaw z czytelnymi błędami oraz eksport JPEG, PNG i TIFF z profilem ICC.
* Potok obróbki: czerń, gorące piksele, demozaikowanie Bayera, balans bieli, kolor, ekspozycja, odzyskiwanie świateł,
  krzywa tonalna, nasycenie, odszumianie i wyostrzanie, z testem zgodności z `dcraw_process`.
* Silnik renderu: kafelki, pula wątków, anulowanie, pamięć podręczna etapów, profiler.
* Wiersz poleceń i tryb wsadowy, zapis ustawień w JSON, cofanie i ponawianie.
* Pierwsza wersja okna (podgląd, suwaki, histogram, eksport, pomoc) i scenariusz prezentacji.

**Marcin Wolder: edycja zdjęcia w oknie i rozszerzenia potoku**

* Geometria zdjęcia: obrót o 90° złożony z orientacją z aparatu, prostowanie o dowolny kąt bez pustych rogów
  i kadrowanie. To nowe etapy potoku z obsługą w silniku (zmiana kadru nie przelicza obróbki), zapisem w ustawieniach
  i w trybie wsadowym.
* Obsługa matryc Fujifilm X-Trans: wzór kolorów 6×6 w całym potoku i demozaikowanie X-Trans zgodne z `dcraw_process`.
* Narzędzie kadrowania z proporcjami oraz zoom i przesuwanie podglądu z renderem w pełnej rozdzielczości.
* Wygoda edycji: pola wartości przy suwakach, reset i oznaczanie zmienionych ustawień, porównanie przed/po, ostrzeżenie
  o przepaleniach, biblioteka presetów, kopiowanie ustawień między zdjęciami i systemowe okno wyboru pliku.
* Sekcja [AI policy](#ai-policy).

## Licencja

Kod RawDev: MIT, zobacz [LICENSE](LICENSE).

RawDev korzysta z biblioteki [LibRaw](https://www.libraw.org) (licencja LGPL-2.1 lub CDDL-1.0, do wyboru). Żeby nie
przenosić wymagań LGPL na kod projektu, LibRaw jest zawsze linkowana dynamicznie: na Windows jako DLL obok
`rawdev.exe`, na Linux i macOS jako biblioteka współdzielona dzięki własnym tripletom vcpkg
(`cmake/triplets/`), które budują dynamicznie tylko LibRaw. LibRaw służy wyłącznie do odczytu pliku i metadanych.
Pozostałe biblioteki (libjpeg-turbo, libpng, libtiff, Boost, nlohmann/json, GLFW, Dear ImGui) mają licencje
pozwalające na linkowanie statyczne.

## AI policy

> [!WARNING]
> Przy pracy nad RawDev używaliśmy autorskiego systemu agentowego opartego na **Claude Code**. Pomagał przy **kodzie, testach, dokumentacji, przeglądzie zmian i debugowaniu**. Nie pisał gotowej aplikacji: pomysł, architektura i plan są nasze, a system bazował na naszym opisie i wejściu.

Praca szła funkcja po funkcji:

1. Opisujemy system i dzielimy go na kolejne funkcje do zrobienia.
2. Dla danej funkcji system, na podstawie reszty kodu i ogólnego planu, pomaga ją zaimplementować.
3. Dopisuje do niej testy i dokumentację.

Każdy krok jest mały i sprawdzany, zanim przejdziemy do następnego. Dzięki temu aplikacja powstała szybko,
a jednocześnie w sposób kontrolowany i w miarę bezpieczny.
