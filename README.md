# RawDev: wywoływarka zdjęć RAW w C++

[![CI](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml/badge.svg)](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml)

RawDev to studencka aplikacja w C++23 do wywoływania zdjęć RAW z podglądem na żywo. Pliki RAW odczytujemy biblioteką
LibRaw, a cały potok obróbki (demozaikowanie, balans bieli, krzywe tonalne, odszumianie, wyostrzanie) piszemy
samodzielnie i przyspieszamy wielowątkowo. Interfejs powstanie w Dear ImGui, a tryb wsadowy w CLI.

## Status prac

| Etap | Zakres | Stan |
|---|---|---|
| 1 | Szkielet repozytorium, CMake + vcpkg, CI na Windows/Linux/macOS, prototyp modułów C++20, `std::mdspan` i `std::jthread` | gotowe |
| 2 | `Image<T, N>`, wczytywanie RAW przez LibRaw z błędami w `std::expected`, metadane, Bayer vs ProRAW | w review |
| 3+ | potok przetwarzania, GUI, CLI, benchmarki | zaplanowane |

Program `rawdev` bez argumentów wypisuje informacje o buildzie, a z plikiem RAW (`rawdev zdjecie.cr3`) wczytuje go i
wypisuje metadane: aparat, wymiary, wzór CFA, poziomy czerni i bieli, balans bieli i orientację.

## Wymagania

| System | Kompilator | Narzędzia |
|---|---|---|
| Windows 10/11 | MSVC z Build Tools for Visual Studio 2022 (17.10 lub nowszy) | CMake ≥ 3.28, Ninja, vcpkg |
| Linux | GCC 14 lub Clang 19 (z `clang-scan-deps-19`) | CMake ≥ 3.28, Ninja ≥ 1.11, vcpkg |
| macOS | LLVM z Homebrew (nie Apple Clang) | CMake ≥ 3.28, Ninja, vcpkg |

Zależności (LibRaw, GoogleTest i kokkos/mdspan) instaluje automatycznie vcpkg w trybie manifestu (`vcpkg.json`, wersje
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

## Testy

Testy jednostkowe są napisane w GoogleTest i uruchamiane przez `ctest` (krok `test` w presetach workflow). Sprawdzają
moduł `rawdev.core` (`Image<T, N>`, widoki `mdspan`, ochronę przed przepełnieniem rozmiaru, macierze 3×3), anulowanie
zadań `std::jthread` oraz wczytywanie RAW: brak pliku, plik z losowych bajtów, obcięty plik i DNG z JPEG XL zwracają
właściwy `LoadError`, a poprawne pliki dają metadane zgodne z tym, co raportuje LibRaw.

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
  engine/    wątki i anulowanie renderów (std::jthread), później cache etapów i profiler
  io/        moduł rawdev.io: wczytywanie RAW (LibRaw) do std::expected, później eksport i JSON
  pipeline/  etapy potoku przetwarzania (kolejne etapy)
  ui/        Dear ImGui (kolejne etapy)
  cli/       tryb wsadowy i --help (kolejne etapy)
  main.cpp
tests/       testy GoogleTest
bench/       benchmarki Google Benchmark (kolejne etapy)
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
| Widoki `mdspan` na płaszczyznach obrazu bez kopiowania | [src/core/image.cppm:114](src/core/image.cppm#L114) |
| `std::expected`: rozmiar obrazu bez przepełnienia, błędy wczytywania RAW | [src/core/image.cppm:88](src/core/image.cppm#L88), [src/io/io.cppm:224](src/io/io.cppm#L224) |
| `std::variant`: Bayer albo liniowe RGB (ProRAW) | [src/io/io.cppm:208](src/io/io.cppm#L208), użycie w [src/main.cpp:51](src/main.cpp#L51) |
| `constexpr`: macierze 3×3 i ich odwracanie (sprawdzane `static_assert`) | [src/core/matrix.cppm:47](src/core/matrix.cppm#L47), [tests/matrix_test.cpp](tests/matrix_test.cpp) |
| `std::ranges` (algorytmy) | [src/io/raw_loader.cpp:99](src/io/raw_loader.cpp#L99), [src/io/tiff_scan.cpp:89](src/io/tiff_scan.cpp#L89) |

Lista będzie uzupełniana wraz z kolejnymi etapami.

## Znane ograniczenia

Ograniczenia platform i kompilatorów oraz przyjęte obejścia: [docs/OGRANICZENIA.md](docs/OGRANICZENIA.md).

## Licencja

Kod RawDev: MIT, zobacz [LICENSE](LICENSE).

RawDev korzysta z biblioteki [LibRaw](https://www.libraw.org) (licencja LGPL-2.1 lub CDDL-1.0, do wyboru). Żeby nie
przenosić wymagań LGPL na kod projektu, LibRaw jest zawsze linkowana **dynamicznie**: na Windows jako DLL
(`raw_r.dll` obok `rawdev.exe`), na Linux i macOS jako biblioteka współdzielona dzięki własnym tripletom vcpkg
(`cmake/triplets/x64-linux-rawdev.cmake`, `cmake/triplets/arm64-osx-rawdev.cmake`), które budują dynamicznie tylko
LibRaw. Użytkownik może więc podmienić bibliotekę na własną wersję. LibRaw służy wyłącznie do odczytu pliku
i metadanych; całą obróbkę obrazu RawDev wykonuje własnym kodem.
