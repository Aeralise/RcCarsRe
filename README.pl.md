# RcCarsRe

[English](README.md) | [Magyar](README.hu.md) | [Русский](README.ru.md) | **Polski**

RcCarsRe to fanowski projekt, w którym plik wykonywalny gry **RC Cars** (Creat Studio, 2003, PC) jest budowany
od nowa z odtworzonego kodu źródłowego w C, aby gra działała na dzisiejszych systemach i dało się ją modyfikować.

![RcCarsRe: szybki wyścig na pierwszej trasie plażowej](docs/preview.webp)

*Szybki wyścig w odbudowanym pliku wykonywalnym w rozdzielczości 2560 x 1440, z włączonymi cieniami i odbiciami
w czasie rzeczywistym.*

> To repozytorium zawiera odtworzony kod źródłowy w C, ten opis i dokumentację; **wersja exe dla Windows** jest na stronie [Releases](https://github.com/FrankHUN88453/RcCarsRe/releases/latest).
> Żadna część oryginalnej gry nigdy nie zostanie tu opublikowana.

## Pobieranie i instalacja (Windows)

1. Pobierz `RcCarsRe.exe` z najnowszego [wydania](https://github.com/FrankHUN88453/RcCarsRe/releases/latest).
2. Skopiuj go do folderu RC Cars, obok oryginalnego `RCCARS.exe` (instalacja z DVD lub wydanie Steam).
   Exe korzysta z danych gry z tego folderu; bez zainstalowanej gry nie działa.
3. Uruchom `RcCarsRe.exe`. Przy pierwszym uruchomieniu zapisuje obok siebie `RcCarsRe.ini` ze wszystkimi opcjami i ich
   wartościami. (Można go też uruchomić z innego folderu: `-gamedir "<folder gry>"`.)

Windows 10 / 11, 64 bity, karta graficzna z Direct3D 11. Exe nie jest podpisany cyfrowo, więc Windows SmartScreen
może ostrzegać o nieznanym wydawcy. Sumy kontrolne: `SHA256SUMS.txt` w wydaniu; biblioteki
zewnętrzne i ich licencje: `THIRD_PARTY_LICENSES.txt` w wydaniu (w kodzie źródłowym każdy folder `third_party` ma
własne pliki licencji). Oryginalny
`RCCARS.exe` i twoje zapisy pozostają nietknięte; obu exe można używać obok siebie.

## Czym jest ten projekt

- Nowy `RcCarsRe.exe`, napisany w C na podstawie udokumentowanego zachowania oryginalnej gry.
- Korzysta z plików danych zainstalowanej, legalnie posiadanej kopii gry (wydanie DVD lub wydanie Steam).
  Bez niej nie działa.
- Celem jest zachowanie wierne oryginałowi. Podstawowe procedury są porównywane bit po bicie z funkcjami
  oryginału w środowisku testowym.
- Nowoczesne zmiany są opcjonalne i można je przełączać w pliku `RcCarsRe.ini`; na początku pliku wymienione są
  wszystkie opcje i ich możliwe wartości.

## Nowoczesne opcje

- Rysowanie gry w Direct3D 8 przeniesione na natywny renderer Direct3D 11
- Natywna rozdzielczość, okno bez ramki, szerokoekranowe pole widzenia, skalowanie interfejsu i HUD
- Wygładzanie krawędzi (MSAA / FXAA), filtrowanie anizotropowe, najlepsza jakość tekstur
- Cienie w czasie rzeczywistym (kaskadowe mapy cieni) zamiast oryginalnych plam cienia
- Odbicia w czasie rzeczywistym na samochodach i ładniejsze morze (odbicie lustrzane, efekt Fresnela,
  przejrzyste płycizny)
- Ustawienia limitu klatek i VSync (bez ograniczenia do 64 kl./s), licznik FPS; przy wyłączonym VSync liczba klatek
  jest nieograniczona, nawet częstotliwością odświeżania (DXGI tearing)
- Menu działają w 60 kl./s, a filmy wprowadzające w 30 kl./s; w wyścigu obowiązuje limit klatek ustawiony przez gracza
- Przy pierwszym uruchomieniu domyślnie 1920 x 1080 w oknie bez ramki (dopasowane do monitora)
- Czcionka menu w jakości HD, poprawki HUD dla szerokich ekranów
- Okluzja otoczenia w przestrzeni ekranu (SSAO), punktowe światła w czasie rzeczywistym przy lampach i latarniach
- 1280 x 800 (Steam Deck) i każda inna rozdzielczość; menu i HUD skalują się z oknem
- Kontrolery Xbox, PlayStation 4 i DualSense: wibracje, adaptacyjne spusty DualSense, pasek świetlny podążający
  za strzałką GPS w wyścigu (żółty w menu), strzały odczuwalne przez haptykę DualSense;
  przy wyjściu pad wraca do ustawień domyślnych
- Podzielony ekran dla dwóch graczy (klawiatura i mysz albo dwa pady), kamera sterowana myszą
- Status w Discordzie w czterech językach (VR przez OpenXR i renderera Vulkan nie ma w exe wersji 0.4.0; ich opcje
  są ignorowane)
- Wiersz pogody w Quick race i wyścigach sieciowych (ustawia ją host); same rodzaje pogody pochodzą z modów.
  Tekstury emisyjne dla świateł namalowanych na aucie
- Nowości w 0.4.0, domyślnie wyłączone, włączane pojedynczo w `RcCarsRe.ini`: materiały z reliefem, ślady opon 3D, trawa
  3D i gęstsze drzewa, sierść psów, światło odbite, smugi światła, świecące lampy, deszcz i śnieg 3D, kurz, dym i
  chmury 3D (włączone wszystkie naraz wymagają mocnej karty graficznej)
- DualSense: dźwięk uderzonych przedmiotów może wydobywać się z głośnika pada (`PadSpeaker=1`, tylko przez kabel USB)
- Lua API 1.31 dla modów: własna scena 3D menu głównego moda (domyślnie wyłączona; `Menu3d=1` trzeba ręcznie dopisać
  w sekcji `[Modern]` pliku `RcCarsRe.ini`), przeładowanie modów w locie z `-dev`, światła i animacja obiektów z
  dodatku RcCarsRe-Blender

## Tryb wieloosobowy

Do sześciu graczy przez LAN, bezpośredni adres IP albo zaproszenie na Discordzie, na własnym kodzie sieciowym UDP
(bez DirectPlay, bez wspólnej gry z oryginalnym exe). Host otwiera port przez UPnP, jeśli router na to pozwala. W
lobby i w wyścigu jest czat, host ma polecenia serwera (kick, ban, say, trasa i liczba okrążeń), są też głosowania.
Do testów na jednym PC można uruchomić dwie kopie. Jak to działa:
[English](docs/MULTIPLAYER.md) | [Magyar](docs/MULTIPLAYER.hu.md) | [Русский](docs/MULTIPLAYER.ru.md) | [Polski](docs/MULTIPLAYER.pl.md).

Otwarte gry są na **[liście internetowej](https://frankhun88453.github.io/RcCarsRe/)** i na ekranie dołączania w grze; swoją dodasz poleceniem `/list` na czacie
poczekalni ([szczegóły](docs/serverlist.md)).

Gracze są widoczni pod swoją nazwą ze Steam, a w tabeli wyników także ze swoim obrazkiem ze Steam; bez Steam używane są
nazwa i obrazek z profilu kampanii. Gra odczytuje je z plików klienta Steam na komputerze i wysyła tylko graczom tej
sesji; `SteamProfile=0` to wyłącza. Wszyscy gracze potrzebują tej samej wersji RcCarsRe.

## Mody

Pliki gry można zastępować z folderu `mods` obok exe: foldery lub archiwa zip, tekstury w CSI, PNG lub DDS, dźwięki i
muzyka w AU, WAV, MP3 lub OGG, bez limitów rozmiaru. Menu Mody ustawia ich kolejność, włącza je i stosuje zmiany bez
restartu. Jak to działa:
[English](docs/MODDING.md) | [Magyar](docs/MODDING.hu.md) | [Русский](docs/MODDING.ru.md) | [Polski](docs/MODDING.pl.md).

## Skrypty Lua w modach

Mody mogą zawierać małe skrypty Lua działające w piaskownicy: teksty i obrazy na HUD, dźwięki, zdarzenia okrążeń i
punktów kontrolnych oraz stronę ustawień w menu Mody. Skrypty działają tylko lokalnie (HUD, dźwięk, dziennik); nie
mogą zmieniać wyścigu ani plików gry. Dokumentacja z pełnym API i przykładowymi modami (zdarzenia, kamera, mgła, słońce i woda, wibracje i pasek świetlny, własne statystyki, tryb
zdjęć oraz **Zombie** — cały nowy tryb gry zbudowany tylko z API: nowe tryby pojawiają się w wierszu Mode w Quick race):
[English](docs/modding/LUA_SCRIPTING.en.md) | [Magyar](docs/modding/LUA_SCRIPTING.hu.md) |
[Русский](docs/modding/LUA_SCRIPTING.ru.md) | [Polski](docs/modding/LUA_SCRIPTING.pl.md).
Lua 5.4 jest używane na licencji MIT ([LUA_LICENSE.txt](docs/modding/LUA_LICENSE.txt)).

**RC Cars i Smash Cars (PS2).** Czym różni się gra na PC od wersji na PlayStation 2 (samochody, fizyka, silniki odrzutowe, triki w powietrzu, dźwięki, poziomy); ustalono to przy przenoszeniu samochodów PS2 i poziomu samouczka do odtworzonej gry jako modów:
[English](docs/PS2_DIFFERENCES.md) | [Magyar](docs/PS2_DIFFERENCES.hu.md) | [Русский](docs/PS2_DIFFERENCES.ru.md) | [Polski](docs/PS2_DIFFERENCES.pl.md).

## Stan prac

Prace trwają. Szybki wyścig i mistrzostwa można rozegrać od początku do końca, wyścig sieciowy działa w sieci
lokalnej, przez bezpośredni IP i przez Internet (UPnP lub przekierowany port, zaproszenia na Discordzie), świat
hosta widzą wszyscy; zakupy w garażu nie są jeszcze gotowe.

| Obszar | Stan |
|---|---|
| Intro, menu główne, ekrany Options i Quick race | działa |
| Muzyka, dźwięki interfejsu i wyścigu | działa |
| Wczytywanie i rysowanie poziomów, morze, piana przy brzegu, strumienie, wodospady | działa |
| Fizyka samochodu gracza: kolizje, zawieszenie, opony, silnik, układ kierowniczy, antena | działa |
| Przeciwnicy SI | działa (ich oryginalny wybór trasy w toku) |
| Wyścig: odliczanie, okrążenia, punkty kontrolne, pozycje, HUD, mapa, lista zawodników, tabela wyników | działa |
| Przedmioty z fizyką, ludzie, mewy, kraby, psy, ruch uliczny, strażnicy, pająki, sępy | działa, w trakcie dopracowywania |
| Efekty samochodów: ślady opon, kurz, dym z wydechu, brud, rozbryzgi wody | działa |
| Mgła, menu pauzy | działa |
| Strzały strażników i transportera opancerzonego | w toku |
| Mistrzostwa z nagrodami pieniężnymi, profile graczy, zapisy w oryginalnym formacie | działa |
| Garaż | ekrany działają, zakupy w toku |
| Podzielony ekran dla dwóch graczy; kontrolery Xbox, PlayStation 4 i DualSense z wibracjami | działa |
| VR (OpenXR), status w Discordzie | Discord działa; VR nie ma w obecnym exe |
| Tryb wieloosobowy: LAN, bezpośredni IP, zaproszenie na Discordzie, UPnP, czat, polecenia serwera i głosowania | działa (ruch uliczny, ludzie, psy, strażnicy, kraby, przedmioty i strzały hosta są synchronizowane) |
| Obsługa modów (folder `mods`, menu Mody, skrypty Lua) | działa |

## Budowanie ze źródeł

W katalogu głównym repozytorium jest odtworzony kod źródłowy w C: `src`, `include`, `harness`, `res`, `third_party`
(Lua, OpenXR SDK, SDL3, glslang, stb, dr_libs, pl_mpeg, volk, nagłówki Vulkan), `tools` i skrypty budowania.

- Wymaga Visual Studio 2026 (18) Community z obciążeniem „Desktop development with C++”; skrypty wywołują jego
  `vcvars64.bat` / `vcvars32.bat` w domyślnym miejscu instalacji.
- `build_game.bat` buduje wydawany exe z natywnym rendererem Direct3D 11 (`out\RcCarsRe.exe`).
- `build_vulkan.bat` buduje starszy exe emulujący Direct3D 8, z backendami Direct3D 11 / Vulkan i VR
  (`out\RcCarsRe_vulkan.exe`; zachowany jako odniesienie).
- `build.bat` buduje 32-bitowe środowisko testów porównawczych `out\difftest.exe`. Porównuje ono funkcje z
  oryginalnym `RCCARS.exe`, więc potrzebuje zainstalowanej gry.
- Więcej o kodzie źródłowym i testach (po angielsku): [README_tech.md](README_tech.md).

Kod źródłowy jest rekonstrukcją na podstawie zachowania oryginału (utworem zależnym). Nie zawiera danych gry; do
uruchomienia potrzebne są dane legalnie posiadanej kopii gry.

## Czego to repozytorium nie będzie zawierać

- Pliku wykonywalnego, bibliotek, poziomów, modeli, tekstur, dźwięków ani żadnych innych zasobów oryginalnej gry
- Narzędzi do obchodzenia zabezpieczeń przed kopiowaniem ani cheatów
- Samochodów PS2 ani poziomu samouczka PS2 przeniesionych do odtworzonej gry (powstały z prywatnej płyty)

## Informacje prawne

RC Cars oraz wszystkie związane z nią nazwy i zasoby należą do ich właścicieli. To nieoficjalny, niekomercyjny
projekt, który nie jest z nimi powiązany ani przez nich wspierany. Do korzystania z niego potrzebna jest własna,
legalnie nabyta kopia gry. Obrazek podglądu pokazuje odbudowany plik wykonywalny działający z danymi oryginalnej
gry.

## Języki

Ten opis jest dostępny po angielsku, węgiersku, rosyjsku i polsku. Wersją odniesienia jest wersja angielska.
