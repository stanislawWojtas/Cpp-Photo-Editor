# Scenariusz prezentacji (9 minut)

Przygotowanie przed zajęciami (5 minut):

* Zbudowany Release: `cmake --workflow --preset windows-msvc-release` (Windows) albo `linux-gcc-release`.
* Pobrane próbki: `cmake -P scripts/fetch_test_data.cmake` (pliki w `testdata/raw/`).
* Folder `demo/` z kilkoma kopiami próbek i jednym uszkodzonym plikiem, np. `zly.dng` z dowolnym tekstem w środku.
* Preset `demo/wyglad.json` zapisany wcześniej z okna (*Save preset*).
* Otwarty terminal w katalogu repozytorium i drugi z `bench/`.

| Czas | Co pokazać | Co powiedzieć |
|---|---|---|
| 0:00–1:00 | `rawdev --gui testdata/raw/apple_iphone_xs_bayer.dng` | Czym jest RAW (surowe dane z matrycy, mozaika Bayera, 12–14 bit) i co robi wywoływarka. LibRaw tylko czyta plik, reszta jest nasza. |
| 1:00–2:30 | **Niebo**: wyłącz i włącz *Highlight recovery*, potem suwak *Highlights* w dół | Bez odzyskiwania przepalony kanał zielony obcięty przy jedynce zostawia nad sobą czerwony i niebieski, więc niebo robi się różowe. Odtwarzamy przepalony kanał z najjaśniejszego nieprzepalonego i łagodnie „zawijamy” światła; na tej próbce przepalony obszar spada z 0,13% do 0,016% pikseli (test `HighlightSampleTest`). |
| 2:30–4:00 | **Suwaki na żywo**: ekspozycja, temperatura/odcień, kontrast, nasycenie, cienie; obserwuj licznik ms i histogram | Podgląd to zmniejszona kopia (łączenie 2×2 bez demozaikowania). Ruch suwaka przerywa trwający render (`std::stop_token` sprawdzany między kafelkami) i startuje nowy, więc okno się nie zacina. Demozaikowanie liczy się raz na plik; zmiana suwaka przelicza tylko etapy za nim (cache + Boost.Signals2). Przycisk *Auto* ustawia ekspozycję z histogramu. Ctrl+Z / Ctrl+Y cofa i ponawia (historia na `std::variant`). |
| 4:00–5:00 | Zamknij i otwórz zdjęcie ponownie; pokaż plik `.rawdev.json` obok zdjęcia | Ustawienia wracają same (nlohmann/json, błędy w `std::expected`). Ten sam JSON to preset. |
| 5:00–6:15 | **1 vs N wątków**: `build\windows-msvc-release\bench\rawdev_bench --benchmark_counters_tabular=true` | Cały potok na 24 Mpx. Pula wątków rozdaje kafelki z licznika atomowego, więc szybkie rdzenie P biorą więcej kafelków niż wolne E. Wynik z kafelkami jest bit w bit taki sam jak bez nich (test `TiledRender`). |
| 6:15–7:30 | **Tryb wsadowy**: `rawdev --preset demo\wyglad.json --out demo\jpg "demo\*.dng"`, potem `echo $LASTEXITCODE` | Boost.Program_options, wzorce `*.dng` rozwijane przez program i filtrowane `std::ranges`, zapis pliku w tle równolegle z liczeniem następnego. Uszkodzony plik jest pominięty z komunikatem, kod wyjścia 2 oznacza częściowy błąd. Działają polskie znaki w ścieżkach (`wmain`). |
| 7:30–9:00 | **Architektura**: README, diagram potoku i tabela „Zagadnienia C++” | Moduły (`rawdev.core`, `io`, `pipeline`, `cli`, `ui`), koncepty `PipelineStage`/`TileableStage`, `std::expected`, `std::variant`, `std::ranges`, `std::mdspan`, `std::jthread`, `constexpr` tablica gamma, `std::chrono` w profilerze. Zgodność koloru sprawdzana testem PSNR względem `dcraw_process` (66–84 dB, X-Trans 66 dB). Ograniczenia kompilatorów w `docs/OGRANICZENIA.md` (GCC 14 i moduły). |

Pytania, które mogą paść:

* *Dlaczego nie OpenCV?* Algorytmy wizyjne miały być napisane ręcznie; OpenCV i `dcraw_process` są tylko wzorcem w
  testach.
* *Dlaczego silnik nie jest modułem?* GCC 14 nie radzi sobie z modułem, który importuje kilka innych i dołącza
  `<memory>`/`<stop_token>` (OGRANICZENIA #15); silnik jest zwykłą biblioteką nagłówek + `.cpp`.
* *Dlaczego Rec.2020 jako przestrzeń robocza?* Ma szerszy gamut niż sRGB, więc nasycone kolory z matrycy nie są
  obcinane przed końcową konwersją.
