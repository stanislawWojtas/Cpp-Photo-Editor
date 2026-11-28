# Ograniczenia znane

Lista ograniczeń platform, kompilatorów i bibliotek, które wpływają na projekt RawDev, wraz z obejściem.
Każdy wpis: czego dotyczy, skutek, co robimy, status.

| # | Ograniczenie | Platforma | Skutek | Obejście | Status |
|---|---|---|---|---|---|
| 1 | Apple Clang (Xcode) może nie mieć `std::jthread` i `std::stop_token`. W libc++ były one długo dostępne tylko jako eksperymentalne, a Apple Clang zwykle opiera się na starszej wersji libc++ niż aktualne LLVM. | macOS | Kod anulowania renderów (`engine/`) nie skompiluje się na domyślnym kompilatorze Maca. | Wymaganie projektu: na macOS nowszy Clang z obsługą `std::jthread`, czyli LLVM z Homebrew (`brew install llvm`), opisane w instrukcji budowania dla macOS. Jeśli to okaże się niewystarczające: własna klasa zastępcza oparta na `std::thread` + `std::atomic<bool>` z tym samym interfejsem, włączana tylko na tej platformie. | do potwierdzenia na prototypie w CI |
