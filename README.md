# RawDev: wywoływarka zdjęć RAW w C++

[![CI](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml/badge.svg)](https://github.com/stanislawWojtas/Cpp-Photo-Editor/actions/workflows/ci.yml)

RawDev to studencka aplikacja w C++23 do wywoływania zdjęć RAW z podglądem na żywo. Pliki RAW odczytujemy biblioteką
LibRaw, a cały potok obróbki (demozaikowanie, balans bieli, krzywe tonalne, odszumianie, wyostrzanie) piszemy
samodzielnie i przyspieszamy wielowątkowo. Interfejs powstanie w Dear ImGui, a tryb wsadowy w CLI.

## Status prac

| Etap | Zakres | Stan |
|---|---|---|
| 1 | Szkielet repozytorium, CMake + vcpkg, CI na Windows/Linux/macOS, prototyp modułów C++20, `std::mdspan` i `std::jthread` | gotowe, w review |
| 2+ | `Image<T, N>`, LibRaw, potok przetwarzania, GUI, CLI, benchmarki | zaplanowane |

Na tym etapie program `rawdev` wypisuje tylko informacje o buildzie i uruchamia prototyp (`rawdev --help`).

## Wymagania

| System | Kompilator | Narzędzia |
|---|---|---|
| Windows 10/11 | MSVC z Build Tools for Visual Studio 2022 (17.10 lub nowszy) | CMake ≥ 3.28, Ninja, vcpkg |
| Linux | GCC 14 lub Clang 18 (z `clang-scan-deps-18`) | CMake ≥ 3.28, Ninja ≥ 1.11, vcpkg |
| macOS | LLVM z Homebrew (nie Apple Clang) | CMake ≥ 3.28, Ninja, vcpkg |

Zależności (na razie GoogleTest i kokkos/mdspan) instaluje automatycznie vcpkg w trybie manifestu (`vcpkg.json`, wersje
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

### Linux (GCC 14 lub Clang 18)

```bash
sudo apt install g++-14 clang-18 clang-tools-18 ninja-build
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

Testy jednostkowe są napisane w GoogleTest i uruchamiane przez `ctest` (krok `test` w presetach workflow). Obecnie
sprawdzają prototyp: import modułu `rawdev.core`, widok 2D `mdspan` na buforze `float` oraz anulowanie zadania
`std::jthread` przez `std::stop_token`.

## Styl kodu

* Formatowanie: `.clang-format` (sprawdzane w CI przez clang-format 18.1.8). Lokalnie:
  `pip install clang-format==18.1.8`, potem `clang-format -i` na zmienionych plikach.
* Analiza statyczna: `.clang-tidy` z zestawem reguł opartym na C++ Core Guidelines.
* Kod, komentarze i commity po angielsku.

## Struktura repozytorium

```
src/
  core/      moduł rawdev.core: widoki mdspan, później Image<T, N>, kafelki, LUT-y
  engine/    wątki i anulowanie renderów (std::jthread), później cache etapów i profiler
  io/        wczytywanie RAW (LibRaw), eksport, JSON (etap 2+)
  pipeline/  etapy potoku przetwarzania (kolejne etapy)
  ui/        Dear ImGui (kolejne etapy)
  cli/       tryb wsadowy i --help (kolejne etapy)
  main.cpp
tests/       testy GoogleTest
bench/       benchmarki Google Benchmark (kolejne etapy)
cmake/       moduły CMake (flagi kompilatora, wybór implementacji mdspan)
docs/        dokumentacja, w tym OGRANICZENIA.md
```

## Zagadnienia zaawansowanego C++

| Zagadnienie | Gdzie |
|---|---|
| Moduły C++20 | [src/core/core.cppm](src/core/core.cppm), import w [src/main.cpp](src/main.cpp) i testach |
| `std::mdspan` (z planem B: kokkos/mdspan) | [src/core/include/rawdev/core/mdspan.hpp](src/core/include/rawdev/core/mdspan.hpp), [cmake/MdspanBackend.cmake](cmake/MdspanBackend.cmake) |
| `std::jthread` + `std::stop_token` | [src/engine/cancellable_task.cpp](src/engine/cancellable_task.cpp) |

Lista będzie uzupełniana wraz z kolejnymi etapami (koncepty, `std::expected`, `std::variant`, `std::ranges`).

## Znane ograniczenia

Ograniczenia platform i kompilatorów oraz przyjęte obejścia: [docs/OGRANICZENIA.md](docs/OGRANICZENIA.md).

## Licencja

MIT, zobacz [LICENSE](LICENSE).
