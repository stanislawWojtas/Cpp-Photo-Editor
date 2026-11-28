# Budowanie RawDev na macOS

Na macOS projekt budujemy kompilatorem **LLVM z Homebrew**, a nie domyślnym Apple Clang z Xcode. Powód opisuje wpis #1
w [OGRANICZENIA.md](OGRANICZENIA.md): projekt potrzebuje nowszej libc++ (`std::jthread`, `std::stop_token`,
`std::mdspan`) i pełnej obsługi modułów C++20 przez `clang-scan-deps`.

## 1. Narzędzia

```bash
xcode-select --install          # SDK macOS i narzędzia linkera
brew install llvm cmake ninja git
```

Preset `macos-llvm-*` zakłada, że LLVM jest w `/opt/homebrew/opt/llvm` (Mac z Apple Silicon). Na Macu z procesorem
Intel Homebrew instaluje się w `/usr/local`; wtedy utwórz w katalogu repozytorium plik `CMakeUserPresets.json`
(jest w `.gitignore`):

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "macos-intel-debug",
      "inherits": "macos-llvm-debug",
      "environment": {
        "LLVM_ROOT": "/usr/local/opt/llvm",
        "CC": "/usr/local/opt/llvm/bin/clang",
        "CXX": "/usr/local/opt/llvm/bin/clang++"
      }
    }
  ]
}
```

## 2. vcpkg

```bash
git clone https://github.com/microsoft/vcpkg.git ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh
echo 'export VCPKG_ROOT="$HOME/vcpkg"' >> ~/.zshrc
```

Otwórz nowy terminal, żeby zmienna była widoczna.

## 3. Budowanie z terminala

```bash
cmake --workflow --preset macos-llvm-debug
./build/macos-llvm-debug/src/rawdev
```

Polecenie konfiguruje projekt, kompiluje go i uruchamia testy. Wersja zoptymalizowana: `macos-llvm-release`.

## 4. CLion

1. Uruchom CLion **z terminala** (`open -a CLion`) albo ustaw `VCPKG_ROOT` w
   *Settings → Build, Execution, Deployment → CMake → Environment*. Aplikacje uruchamiane z Docka nie widzą zmiennych
   z `~/.zshrc`.
2. *File → Open* i wskaż katalog repozytorium. CLion wczyta `CMakePresets.json`.
3. W *Settings → Build, Execution, Deployment → CMake* włącz profil `macOS Homebrew LLVM Debug`.
4. Kompilator i linker są ustawione w presecie (`$LLVM_ROOT/bin/clang++` oraz libc++ z Homebrew), więc nie trzeba
   zmieniać toolchaina w CLion. Wystarczy domyślny toolchain systemowy, z którego CLion weźmie tylko CMake i Ninja.

## Typowe problemy

* **`clang-scan-deps` not found**: LLVM z Homebrew nie jest zainstalowany albo jest w innym katalogu niż `LLVM_ROOT`.
* **Błędy linkera z symbolami `std::__1::...`**: program linkuje się z systemową libc++ zamiast z Homebrew. Sprawdź,
  czy w `CMAKE_EXE_LINKER_FLAGS` jest `-L$LLVM_ROOT/lib/c++` (preset robi to automatycznie).
* **Pakiety vcpkg zbudowane starym kompilatorem**: usuń katalog `build/<preset>` i skonfiguruj ponownie.
