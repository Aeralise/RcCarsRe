# Lua szkriptek a modokban

[English](LUA_SCRIPTING.en.md) | **Magyar** | [Русский](LUA_SCRIPTING.ru.md) | [Polski](LUA_SCRIPTING.pl.md)

Az RcCarsRe futtatni tudja a modokhoz mellékelt kis Lua szkripteket. Egy szkript olvashatja a versenyt (pálya,
körök, autók, helyezések, köridők), reagálhat eseményekre (kör, ellenőrzőpont, ütközés, ugrás, előzés, szünet, a
verseny vége ...), és helyi dolgokat tehet: szöveget, képet és téglalapot rajzol a HUD-ra, hangot játszik le,
mozgatja a kamerát, megváltoztatja a ködöt, a napot és a fényeket, rezegteti a kontrollert, a naplóba ír, és
megőrzi a saját beállításait és statisztikáit. A szkriptek nem változtathatják meg a versenyt, az autókat és a
játék fájljait, egy kivétellel: egy játékmód szkriptje (6. fejezet, API 1.4) vezeti a saját versenyei
szabályait (egyelőre egyjátékos módban).

A nyelv a [Lua 5.4](https://www.lua.org/manual/5.4/) (Lua 5.4.9, MIT-licenc, lásd
[LUA_LICENSE.txt](LUA_LICENSE.txt)). Ez a leírás az API **1.32**-es verziójáé minden buildben. A natív Direct3D 11 megjelenítőt igénylő függvények (`rc.addLight`, `rc.objectPose`, `rc.menu3d` és kapcsolódó események) csak ezzel a megjelenítővel fordított buildekben érhetők el; használat előtt ellenőrizd a jelenlétüket. A 0.4.0-s exe
csak Direct3D 11-es, VR (OpenXR) és Vulkan nélkül: a lenti VR-megjegyzések csak a VR-t tartalmazó buildekre vonatkoznak.

## 1. Áttekintés

- Minden bekapcsolt mod (mappa vagy zip egy `mods` mappában, lásd [MODDING.hu.md](../MODDING.hu.md)) tartalmazhat `.lua` fájlokat.
- Minden mod saját Lua állapotot kap. A modok nem látják egymás globális változóit.
- A modok a Modok képernyő sorrendjében töltődnek be alulról felfelé: először a legkisebb prioritású, utoljára a
  lista teteje.
- A játék meghívja a szkript globális eseményfüggvényeit (`onFrame`, `onLap`, ...), ha léteznek.
- Minden, amit egy szkript tesz, a saját gépeden marad: HUD, hang, kamera, köd, fények, kontroller, napló, a saját
  fájljai. A szkriptek soha nem küldenek semmit a hálózaton, és nem hatnak a többi játékosra egy hálózati versenyben.

## 2. Fájlok elrendezése

```
mods\
  my_mod\                 (vagy my_mod.zip ugyanezzel a tartalommal)
    main.lua              belépő szkript (bármely *.lua a mod gyökerében)
    scripts\
      hud.lua             belépő szkript (bármely *.lua közvetlenül a scripts\ mappában)
      lib\util.lua        magától nem töltődik be: rc.include("scripts/lib/util.lua") tölti be
    sounds\ding.wav       a mod saját hangja az rc.playSound("ding") híváshoz
    textures\icon.png     a mod saját képe az rc.hudImage(..., "icon", ...) híváshoz
```

- Belépő szkriptek: minden `*.lua` a mod gyökerében és közvetlenül a `scripts\` mappában, név szerinti sorrendben.
- A mélyebb mappák fájljait csak az `rc.include` tölti be.
- A szkriptek és a szövegek UTF-8 kódolásúak. A szövegek a játék betűtípusának az aktuális nyelvhez tartozó
  kódlapjára alakulnak.

## 3. Bekapcsolás

A `RcCarsRe.ini` fájlban (a `RcCarsRe.exe` mellett), a `[Mods]` szakaszban:

| Kulcs | Értékek | Alapérték | Jelentés |
|---|---|---|---|
| `Mods` | 0 / 1 | 1 | a mods mappák beolvasása (a szkriptekhez kell) |
| `LuaScripts` | 0 / 1 | 1 | a modok Lua szkriptjei futnak |
| `LuaBudget` | 10000 .. 100000000 | 1000000 | ennyi Lua utasítást futtathat egy eseményhívás |

A Modok képernyő (főmenü, „Modok”) kapcsolja be és ki a modokat. Az **Alkalmaz** azonnal újratölt minden
szkriptet: a régi állapotok bezárulnak, és az új modkészlet töltődik be.

A kontroller függvényei a saját kontrollerbeállításaidat is követik a `[Controls]` szakaszban: `Rumble` (0 = nincs
rezgés), `LightBar` (`off` = a fénysáv soha nem változik) és `AdaptiveTriggers` (0 = nincs ravaszhatás). Egy
szkript nem kapcsolhatja be azt, amit te kikapcsoltál.

## 4. Események

Ezeket globális függvényként kell megadni. Mind elhagyható.

| Esemény | Mikor |
|---|---|
| `onLoad()` | a mod belépő szkriptjeinek betöltése után |
| `onMenu(name)` | a legfelső képernyő megváltozott: `main`, `options`, `quickrace`, `multiplayer`, `twoplayers`, `twosetup`, `players`, `newplayer`, `credits`, `ghost`, `garage`, `championship`, `champwin`, `mods`, `modsettings`, `modpage`, `pause`, `lobby`, `nethost`, `netjoin`, `race`, `results`, `none`, `other` |
| `onRaceStart(info)` | a rajtnál (GO); az `info` az `rc.race()` táblája |
| `onFrame(dt)` | minden képkockában (a menükben is); `dt` = a képkocka ideje másodpercben |
| `onLap(car, lap, lapTime)` | egy autó befejezte a `lap` sorszámú kört `lapTime` másodperc alatt |
| `onCheckpoint(car, index)` | egy autó áthaladt az `index` ellenőrzőponton (1 = a rajt-cél vonal) |
| `onHit(car, strength)` | a játék ütést ítélt meg: 1 = „Hit!”, 2 = „Great hit!” |
| `onWater(car)` | egy autó vízbe ért |
| `onRespawn(car)` | egy autót visszatett a játék a pályára |
| `onObjectHit(car, name)` | (1.9) egy autó fellökte a pálya egy laza tárgyát (doboz, labda, palack ...); a `name` a tárgy neve a pályán. Lökésenként egyszer |
| `onRaceEnd(results)` | versenyenként egyszer, amikor a célszkript indul (minden játékos célba ért) |
| `onOptionChanged(key, value)` | a mod Beállítások oldalán megváltozott egy opció |
| `onBoost(car, on)` | (1.1) egy autó boostere bekapcsolt (`true`) vagy leállt (`false`) |
| `onJump(car)` | (1.1) egy versenyző autó 0,25 másodperce a levegőben van (a kis zökkenők nem számítanak) |
| `onLand(car, airTime)` | (1.1) az autó újra a földön van; `airTime` = a levegőben töltött másodpercek |
| `onLanding(car, info)` | (1.25) egy játékos autója (ezen a gépen az 1. / 2. játékosé) legalább 0,3 s levegőben töltött idő után egy kerékkel földet ért, minden módban; `info` = `{airTime, pitch, roll, yaw, upDot}`: a levegőben töltött idő másodpercben, az alatt megtett fordulatok úgy, mint az `rc.car(i).trick`-ben, és `upDot` = az autó felfelé tengelye · a világ felfelé iránya a földetéréskor (1 = a kerekein, 0 = az oldalán, -1 = a tetején), a landolás minőségéhez. Visszahelyezés, felállítás vagy a borulás utáni visszabillenés ezen esemény nélkül zárja le a levegőben töltött időt |
| `onOvertake(car, otherCar, newPlace)` | (1.1) a `car` elvette a `newPlace` helyet az `otherCar` autótól (verseny közben képkockánként egyszer vizsgálva) |
| `onCollision(car1, car2, strength, kind)` | (1.1) érintkezés: `kind` = `"car"` (két versenyző; `strength` = a közeledési sebesség km/h-ban) vagy `"roadcar"` (versenyző egy úton közlekedő autóval; a `car2` `nil`, a `strength` a versenyző sebessége km/h-ban). Páronként egy hívás, amíg az érintkezés tart (0,5 s érintkezés nélkül újra) |
| `onDogAttack(car)` | (1.1) egy kutya támadásba kezd a `car` ellen: megáll és ugat rá (a játék kutyái nem harapnak; egy kutya elütése „Great hit!”, lásd `onHit`) |
| `onPause(kind)` | (1.1) a verseny szünetel: `kind` = `"menu"` (a szünetmenü) vagy `"quick"` (a gyors szünet) |
| `onResume()` | (1.1) a verseny folytatódik a szünet után |
| `onChat(name, text)` | (1.1) hálózati chatsor érkezett (a saját soraid is); `name` = a küldő, szerver- és játéksoroknál `""`. Csak olvasható |
| `onCountdown(n)` | (1.1) a verseny visszaszámlálása, a számokkal és a sípszóval egy pillanatban: `n` = 3, 2, 1, és 0 a GO-nál |
| `onProfile(event, name)` | (1.29) `event` = `"created"` (a játékosképernyőn új profil készült) vagy `"newchampionship"` (az „Új bajnokság” megerősítése után a profil elölről indul); `name` = a profil neve. A változás életbe lépése után fut; megszakított névbevitelnél vagy elutasított kérdésnél nincs esemény. Minden buildben megvan, azokban is, amelyekben az `rc.version` `"1.32"`; ellenőrzés: `rc.events and rc.events.onProfile` |
| `onCareer()` | (1.30) megváltozott az aktuális profil vagy az `rc.career()` valamelyik értéke; képkockánként legfeljebb egyszer. Minden buildben megvan, mint az `onProfile` |

A `car` az autó sorszáma, 1 .. `rc.race().cars`. A `results` helyezési sorrendű lista; minden eleme: `car`,
`place`, `finished`, `time`, `bestLap` (hiányzik, ha nincs), `lap`, `name`.

## 5. API referencia (`rc` tábla)

### Olvasás

| Függvény | Visszaad |
|---|---|
| `rc.version` | az API verziója: `"1.32"` minden buildben. A natív Direct3D 11 megjelenítőt igénylő függvények (például `rc.addLight`, `rc.objectPose`, `rc.menu3d`) és a hozzájuk tartozó események nem minden buildben érhetők el; használat előtt ellenőrizd a jelenlétüket |
| `rc.events` | (1.29) az exe által hívott események halmazként: `{onLoad = true, onLap = true, ...}`, a 6. fejezet játékmód-eseményeivel együtt. Amit nem hív, az `nil`, például a natív megjelenítő nélkül az `rc.events.onMenu3dFrame` |
| `rc.modName` | a mod neve |
| `rc.mods()` | (1.31) az összes mod listája, és hogy kell-e újraindítani a játékot (6b. fejezet, „Magát kikapcsoló mod”) |
| `rc.race()` | `{track, trackIndex, laps, time, state, cars, mode, checkpoints}`. `time` = a HUD versenyórája másodpercben (a rajt előtt -1). `state` = `menu`, `prestart`, `racing`, `paused`, `finished` (az 1. játékos célba ért), `results` |
| `rc.checkpoint(n)` | (1.18) a pálya `n`-edik checkpointja (1 = `cp_1`, a rajt-/célvonal; ugyanaz a szám, mint az `onCheckpoint` `index`-e) `{index, name, x, y, z, distance}` táblaként: `name` = a jelölő neve (`"cp_2"`), `x, y, z` = a helye ugyanabban a világkoordinátában, mint az `rc.car` autóié, `distance` = a pálya mentén mért távolság a `cp_1`-től, méterben. `nil` versenyen kívül, vagy ha a pályának nincs ilyen számú checkpointja; a számuk `rc.race().checkpoints`. A `checkpoints = false` játékmódban is megvannak, csak nem használja őket |
| `rc.car(i)` | `{index, x, y, z, speed, gear, lap, lapTime, bestLap, raceTime, place, isPlayer, isAi, isGhost, player, finished, name}` vagy `nil`. `speed` km/h-ban; `player` = 1 / 2 egy játékos autójánál; `raceTime` = az autó ideje a rajt óta (megáll, amikor az autó célba ér); (1.8) `airTime` = másodpercek azóta, hogy az autó valamelyik kereke utoljára földet ért (a földön 0), `vy` = a függőleges sebessége m/s-ban (esés közben negatív); az ellenfeleknél mindkettő 0; (1.9) `dir` és `up` = az autó előre és felfelé mutató tengelye `{x, y, z}` alakban, `spin` = a szögsebessége rad/s-ban a világ tengelyei körül (az ellenfeleknél 0); (1.25) `trick` = `{active, pitch, roll, yaw}` egy játékos autójánál ezen a gépen: `active` = egyik kerék sem ér földet; a mostani levegőben töltött idő fordulatai (földetérés után az utolsóé, a következő elrugaszkodásig) teljes fordulatban, előjelesen, a test saját koordináta-rendszerében mért forgásából az elrugaszkodás óta: `pitch` + = az orra lefelé (előre szaltó), `roll` + = a teteje jobbra, `yaw` + = az orra jobbra; a többi autónál nullák |
| `rc.player(n)` | az `n`. játékos autójának táblája (1 vagy 2, alapból 1), vagy `nil` |
| `rc.screen()` | `{w, h, menu, vr, split}`: a renderelés mérete pixelben, az aktuális képernyő neve, VR be, osztott képernyő |
| `rc.formatTime(seconds, format)` | (1.1) egy idő úgy, ahogy a játék írja: `"m:ss.hh"`, mint a HUD órája (`0:15.89`), vagy `format = "short"` esetén `"m:ss"` |

A köridők úgy működnek, mint a játékban: a `lap` 0, amíg az autó először át nem halad a rajt-cél vonalon, és
minden köridő (az 1. köré is) a vonalon való áthaladástól számít. Az 1. kör alatt ezért a `lapTime` annyival
kisebb az `rc.race().time` értékénél, amennyi idő alatt az autó a rajthelyéről a vonalig ért. A játék kör-felirata,
eredménytáblája és az `onLap` ugyanezeket a köridőket használja.

### HUD (csak ebben a képkockában rajzolódik: minden képkockában hívd az `onFrame`-ből)

A koordináták egy virtuális 800 x 600-as képernyőé, amely az egész képre nyúlik (osztott képernyőn mindkét nézetre,
VR-ben a HUD rétegre). A színek `0xAARRGGBB` alakúak.

| Függvény | Jelentés |
|---|---|
| `rc.hudText(x, y, text, color, size, align)` | szöveg a játék betűtípusával; `size` 1 = a HUD szövegmérete (követi a UI-skálát és a `HudScale`-t); `align` = `"left"` (alap), `"center"`, `"right"` (az x a bal szél, a közép vagy a jobb szél) |
| `rc.hudRect(x, y, w, h, color)` | kitöltött téglalap (alapszín `0x80000000`) |
| `rc.hudImage(x, y, w, h, texture, color, u0, v0, u1, v1)` | kép; a `texture` a mod saját fájlja (a név útvonalként, `.png` / `.dds` / `.csi` kiterjesztéssel is, a `textures\` mappában is), különben a játék ilyen nevű textúrája; az uv alapból 0, 0, 1, 1 |

Képkockánként legfeljebb 512 HUD elem, modonként legfeljebb 64 kép.

### Hang és napló

| Függvény | Jelentés |
|---|---|
| `rc.playSound(name, volume)` | egyszer lejátssza: a mod saját fájlját (a név útvonalként, `.wav` / `.ogg` / `.mp3` / `.au` kiterjesztéssel is, a `sounds\` vagy `sound\` mappában is), különben a játék ilyen nevű hangját; `volume` 0 .. 1 (alapból 1, szorozva a játék effekthangerejével). `true`, ha szól |
| `rc.log(...)` / `print(...)` | egy sor a `game_dbg.log` fájlba (és a -dev konzolra) |
| `rc.warn(...)` / `warn(...)` | figyelmeztető sor (sárga a -dev konzolon) |

### Kamera (1.1)

| Függvény | Jelentés |
|---|---|
| `rc.camera{pos =, offset =, target =, car =, fov =, blend =}` | az 1. játékos versenykamerája lecserélődik az `rc.camera(nil)` hívásig. `pos = {x, y, z}`: a kamera helye a világban; vagy `offset = {x, y, z}` a `car` mellett: a hely az autóhoz képest, annak saját tengelyeiben (x jobbra, y fel, z előre); egyik nélkül sem a játék kamerájának helye marad. `target = {x, y, z}` vagy `car = i`: amire néz (egyik nélkül sem a játék iránya marad). `fov` = függőleges látószög fokban, 10 .. 150 (a játék egyetlen nézete kb. 64). `blend` = ennyi másodperc alatt siklik át a játék kamerájából (0: azonnal) |
| `rc.camera(nil)` | vissza a játék kamerájához (ugyanannyi `blend` idő alatt siklik vissza) |
| `rc.cameraInfo()` | az 1. játékos versenykamerája most: `{pos = {x, y, z}, dir = {x, y, z}, fov, override, blend}`, versenyen kívül `nil`. A `pos` / `dir` mezői `.x .y .z` néven is elérhetők; `override` = szkriptkamera van bekapcsolva, `blend` 0 .. 1 |

A kamera felülírása csak versenyben és csak az 1. játékos nézetén hat: osztott képernyőn a 2. játékos nézete
megtartja a játék kameráját, VR-ben pedig a headset mozgatja a kamerát, ezért ott a felülírás figyelmen kívül marad
(egy figyelmeztetés a naplóban). A menük kamerái soha nem változnak. A verseny elhagyása és a modok újratöltése
kikapcsolja a felülírást.

### Időjárás és hangulat (1.1)

Ezek csak azt változtatják meg, amit a saját géped rajzol. Mindegyiket kikapcsolja a saját reset függvénye, a
`nil` átadása, automatikusan a verseny vége (közvetlenül az `onRaceEnd` előtt, így egy szkript ott új hangulatot
állíthat be), a verseny elhagyása és a modok újratöltése. Ha több mod állítja ugyanazt a hatást, az utolsó hívás nyer.

| Függvény | Jelentés |
|---|---|
| `rc.fog{color =, near =, far =, density =}` | a pálya ködje: `color` = `0xRRGGBB`; `density` méterenként 0 .. 1 (a játék ködje exponenciális, a pályái 0,006 .. 0,026 értéket használnak); `near` / `far` méterben: ezekkel és `density` nélkül a köd lineáris a `near` és a `far` között. A hiányzó mezők a pálya értékét tartják meg. A köd csak akkor látszik, ha a játék ködje be van kapcsolva (Videó beállítások) |
| `rc.resetFog()` | ismét a pálya ködje (mint az `rc.fog(nil)`) |
| `rc.sun{dir = {x, y, z}}` vagy `rc.sun{elevation =, azimuth =}` | a nap iránya (a nap felé; a szögek fokban, az azimut a +z felől a +x felé fordul): a valós idejű árnyékok (`Shadows=realtime`) és az autók fénye |
| `rc.resetSun()` | ismét a pálya napja |
| `rc.lights{intensity =, color =}` | a pályák lámpái (csak `PointLights=1` mellett): `intensity` 0 .. 8-szoros erősség, `color` = `0xRRGGBB` a saját színük helyett. `true`, ha a pontfények be vannak kapcsolva |
| `rc.resetLights()` | ismét a lámpák saját fénye |
| `rc.water{color =, alpha =}` | a tenger: `color` = `0xRRGGBB` színezés, `alpha` 0 .. 1-szeres átlátszóság (`WaterFx=1` mellett a színezés a sekély vizet is színezi) |
| `rc.resetWater()` | ismét a tenger saját kinézete |
| `rc.veil{color =, alpha =}` | (1.21) egy szín a kész 3D kép fölött, a játék HUD-ja és a szkript saját HUD-ja alatt: `color` = `0xRRGGBB`, `alpha` 0 .. 1 (alapból 0.5). Az `rc.veil(nil)` leveszi; a verseny végén és kilépéskor magától is eltűnik |

### A verseny időjárása és az autók lámpái (1.16)

| Függvény | Jelentés |
|---|---|
| `rc.weather()` | a verseny időjárása (a Quick race oldal / a hálózati lobbi Időjárás sora): a sor értéke és az azonosító: `0, "default"` (a pálya saját időjárása; Quick race-en kívül is), különben egy mod által regisztrált időjárás azonosítója (1.20, lásd „Időjárások”) |
| `rc.carLamps(car, kind, places, size)` | egy autómodell éjszakai lámpái az automatikusak helyett (az első lámpákhoz előbb egy beépített, autónkénti táblázat: a Buggynak és néhány PS2-es autónak nincs; aztán a modell `FAR…` / `…LAMP…` hálói, ezek nélkül a karosszéria doboza): `car` = a modell neve (egy autópéldányé, pl. egy `rc.registerModel`-lel regisztrálté, vagy a modell gyökeréé, pl. `"OVERKILL_MERG"`); `kind` = `"head"` (első), `"tail"` (hátsó), `"roof"` (tető) vagy `"siren"` (1.17: villogó, csak gyorsításkor (boost) világít: villogó narancs izzás és a fénye); `places` = `{{x, y, z}, ...}` az autó saját tengelyeiben, méterben (x jobbra, y fel, z előre, az autó origójától), legfeljebb 12; `{}` = ilyen lámpa nincs; `nil` = újra az automatikusak; `size` = egy lámpa átmérője méterben (elhagyva 0,024). Első és hátsó: 1 vagy 2 helyet úgy használ, ahogy van, többet oldalanként átlagol; tető: minden helyen egy izzás, oldalanként egy fénynyaláb. Az egész játékmenetre szól (a későbbi versenyekre is), a verseny végén nem áll vissza. `false`-t ad, ha már 32 autónak van saját lámpája |
| `rc.carPart(car, kind, level, {move =, rotate =, scale =})` | egy autómodell upgrade-alkatrésze vagy antennája máshová téve, ahogy az alkatrész-szerkesztő (tools\rccars_carparts) a `scripts/lib/carparts.lua`-ba menti: `car` = a modell neve (mint az `rc.carLamps`-nál); `kind` = `"engine"` (a `booster_<level>` rész, a rezonátor), `"booster"` (`compressor_<level>`) vagy `"antenna"` (az `ANTENNA` háló; a `level` nem számít, csak a `move`); `level` = 1 .. 4; `move` = `{x, y, z}` méter, `rotate` = `{x, y, z}` fok (előbb x, aztán y, aztán z), `scale` = szorzó (elhagyva 1), mind az autó saját tengelyeiben, a rész saját helye körül: egy csúcs ide kerül: (v - hely) scale rotate + hely + move. Minden alkalommal érvényesül, amikor az autó összeáll (menük, garázs, verseny); az egész játékmenetre szól. Nincs még: másik hely vagy autó alkatrészének áttétele (a szerkesztő `from`-ja). `false`-t ad, ha már 64 alkatrész van elhelyezve |
| `rc.carTires(car, texture)` | (API 1.19) egy hozzáadott autómodell gumitextúrája a gumi upgrade szerint, ahogy a játék autói váltják: az 1. szint a `texture` (ami a modellen van), a 2 .. 4. szint a mod `Textures` mappájának `<texture>_2` .. `<texture>_4` fájlja (ha hiányzik: az alatta lévő szint). A `car` a modell neve; a LOD modellek követik |

### Kontroller-visszajelzés (1.1)

A `player` 1 vagy 2 (alapból 1). A függvények `true` értéket adnak, ha egy kontroller most meg tudja jeleníteni a
hatást.

| Függvény | Jelentés |
|---|---|
| `rc.rumble(strength, seconds, player)` | rezgésimpulzus: `strength` 0 .. 1 (szorozva a `Rumble` beállításoddal), legfeljebb 3 másodperc. Csak akkor érezhető, amikor a játékos autója versenyez, mint a játék saját rezgése |
| `rc.lightBar(r, g, b, player)` | a DualSense / DualShock 4 fénysávja ebben a színben (mindegyik 0 .. 255) az `rc.lightBar(nil, player)` hívásig. Erősebb a játék színénél; `LightBar=off` mellett semmi sem változik |
| `rc.triggers{right =, left =, player =}` | DualSense adaptív ravaszok, amíg a játékos autója versenyez: mindkét ravasz `"off"` vagy `{mode = "resistance", start = 0 .. 1, force = 0 .. 1}` (folyamatos ellenállás a lenyomás `start` részétől). Az `rc.triggers(nil, player)` hívásig; `AdaptiveTriggers=0` mellett nem hat |
| `rc.padHaptics(name, player, volume)` | a hang (a mod saját fájlja vagy a játéké) a DualSense hangtekercses haptikáján, Bluetooth-on és USB-n: `PadHaptics=1` és 0-nál nagyobb `Rumble` kell; nem hat, ha a játék a háttérben van vagy a verseny szünetel. `volume` 0 .. 1, szorozva a `PadHapticsVolume`-mal. A DualShock 4-ben nincs hangtekercs |

A modok újratöltése megszünteti a szkript fénysávját és ravaszhatásait.

### A saját mod fájljai

| Függvény | Jelentés |
|---|---|
| `rc.readFile(path)` | a fájl bájtjai szövegként, vagy `nil, üzenet`. Csak a szkript saját modja olvasható |
| `rc.readUserFile(suffix)` | (1.2) a játékos saját fájlja, `Saves\Mods\<mod>.<suffix>` a `RcCarsRe.exe` mellett (például `"controls.ini"`: a mod frissítéseit túlélő beállítások), vagy `nil, üzenet`. Csak ez a mappa és a mod saját neve; `suffix`: betűk, számjegyek, `_ . -` |
| `rc.recording.start()` | (1.32) új felvételt indít az aktuális verseny összes autójáról: játékosok, AI-k, szellemek és hálózati résztvevők; törli az előző felvételt, és azonnal elmenti az aktuális helyzetet nulla időpontú első képkockaként. Siker esetén `true` |
| `rc.recording.stop()` | (1.32) leállítja a felvételt, de a mentéshez megtartja az adatokat |
| `rc.recording.status()` | (1.32) `{active, seconds, cars, frames, full}`: állapot, időtartam, rögzített autók száma, összes minta és figyelmeztetés a hiányos felvételre (kimaradt résztvevő vagy megtelt képkocka-/kontaktus-puffer) |
| `rc.recording.save(prefix)` | (1.32) leállítja a felvételt, és minden autóhoz külön, `CarProfiles` / `GhostRecords` kompatibilis `.dat` fájlt ír a `Saves\Mods\<prefix>_<track>_<driver>_<vehicle>.dat` helyre; eredmény: `{saved, {file, name, vehicle, track, racer, car, frames, seconds}, ...}`; `prefix`: 1..32 betű, számjegy, `_` vagy `-`. A szóközök és fájlnévben tiltott karakterek `_` karakterre változnak; azonos nevek numerikus utótagot kapnak |
| `rc.include(path)` | a saját mod egy `.lua` fájlját egyszer lefuttatja és visszaadja az eredményét (a későbbi hívások ugyanazt adják), mint a `require` |

### Beállítások

Tárolás: `Saves\Mods\<mod>.ini` a `RcCarsRe.exe` mellett (zip modnál `<mod>.zip.ini`), `[Settings]` szakasz.

| Függvény | Jelentés |
|---|---|
| `rc.setting(key, default)` | a tárolt érték a `default` típusára alakítva (logikai, szám, szöveg); tárolt érték nélkül a `default`, vagy az opció alapértéke |
| `rc.setSetting(key, value)` | logikai értéket, számot vagy szöveget tárol (`nil` törli); azonnal fájlba ír, ezért ne hívd minden képkockában |
| `rc.options{ ... }` | a mod Beállítások oldalának opciói (lent) |

Kulcsok: betűk, számjegyek, `_`, `.`, `-`, legfeljebb 63 karakter. Értékek: legfeljebb 1000 bájt, sortörés nélkül.

### Statisztikák (1.1)

Modonként a `Saves\Mods\<mod>.stats.ini` fájlban a `RcCarsRe.exe` mellett (zip modnál `<mod>.zip.stats.ini`), a
beállításoktól külön, és soha nem egy játékos mentésében. Az értékek számok vagy szövegek (legfeljebb 1000 bájt),
modonként legfeljebb 1000 kulcs, a kulcsok a beállításokéhoz hasonlóak. A változások a memóriában maradnak, és
egyszerre íródnak ki a verseny végén, a verseny elhagyásakor, a modok újratöltésekor és a játékból való kilépéskor,
így a függvények bármilyen gyakran hívhatók.

| Függvény | Jelentés |
|---|---|
| `rc.stats.get(key, default)` | a tárolt érték, vagy a `default` (vagy `nil`) |
| `rc.stats.set(key, value)` | számot vagy szöveget tárol; a `nil` törli a kulcsot |
| `rc.stats.add(key, n)` | `n`-t (alapból 1) ad egy számhoz (a hiányzó kulcs 0-nak számít), és visszaadja az új értéket |

### Beállítások oldal

```lua
rc.options{
  {key = "showLap", type = "bool", label = "Show lap time", default = true},
  {key = "size", type = "slider", min = 0, max = 10, step = 1, default = 5, label = "Size"},
  {key = "mode", type = "enum", values = {"small", "big"}, default = "small", label = "Mode",
   labels = {"Small", "Big"}},
}
```

- A `label` (és a `labels` minden eleme) szöveg vagy nyelvenkénti tábla: `{en = "...", hu = "...", ru = "...", pl = "..."}`.
- Egy betöltött, opciókkal rendelkező modnál aktív a Modok képernyő **Beállítások** gombja. Az oldala a játék saját
  menüelemeit használja (kapcsolók, csúszkák, gombok); a változások azonnal tárolódnak, és lefut az
  `onOptionChanged(key, value)`.
- Az `rc.setting(key)` az opció értékét adja; az oldal **Alapértékek** gombja visszaállítja az alapértékeket.
- Az oldal egyszerre 10 opciót mutat; ha több van, mellettük megjelenik a játék saját görgetősávja. Görgetni az
  egérgörgővel, a görgetősávval, a Fel / Le gombbal az első vagy az utolsó sor után, illetve a Page Up / Page Down
  gombbal lehet.

### Bemenet, szünet, HUD és képernyőkép (1.2)

Ezek egy fotómód, egy visszajátszó kamera és hasonló eszközök építőkövei. Mind csak a saját gépeden hatnak.

| Függvény | Jelentés |
|---|---|
| `rc.input.key(name)` | `true`, amíg a billentyű le van nyomva. Nevek: betűk `"A"` .. `"Z"`, számjegyek, `"F1"` .. `"F24"`, `"Space"`, `"Enter"`, `"Esc"`, `"Tab"`, `"Backspace"`, `"Shift"`, `"Ctrl"`, `"Alt"`, `"Up"`, `"Down"`, `"Left"`, `"Right"`, `"PageUp"`, `"PageDown"`, `"Home"`, `"End"`, `"Insert"`, `"Delete"`, `"Plus"`, `"Minus"`, `"Comma"`, `"Period"`, `"MouseLeft"`, `"MouseRight"`, `"MouseMiddle"` |
| `rc.input.pressed(name)` | `true` abban a képkockában, amikor a billentyűt lenyomták |
| `rc.input.mouse()` | `{dx, dy, wheel, left, right, middle}`: az egér mozgása és a görgő kattanásai ebben a képkockában, a gombjai |
| `rc.input.pad(player)` | `{lx, ly, rx, ry, lt, rt, kind, buttons = {..}, pressed = {..}}`, kontroller nélkül `nil`. A karok -1 .. 1 (fel pozitív), a ravaszok 0 .. 1, `kind` = `"xinput"`, `"ds4"`, `"dualsense"`. Gombnevek (mindegyik a `pressed`-ben is, a lenyomás képkockájában igaz): `a` / `cross`, `b` / `circle`, `x` / `square`, `y` / `triangle`, `lb` / `l1`, `rb` / `r1`, `back` / `view` / `share` / `create` / `select`, `start` / `menu` / `options`, `ls` / `l3`, `rs` / `r3`, `guide` / `ps`, `touchpad`, `mute`; a `buttons`-ban a D-pad is ott van: `up`, `down`, `left`, `right` |
| `rc.input.capture(on)` | amíg be van kapcsolva, az autó irányítása és a szünetmenü Esc / Start gombja nem kapja meg a billentyűket és gombokat: a szkript használja őket (például a karokat egy szabad kamerához) |
| `rc.pause(on)` | megállítja a versenyt, mint a szünetmenü (versenyóra, fizika, MI, víz, részecskék, animációk, hangok), menü nélkül. Hálózati versenyben `false` |
| `rc.timeScale(s)` | lassítás, `s` 0,05 .. 1 (1 = normál). Hálózati versenyben `false`. Teljes megállításhoz az `rc.pause` való |
| `rc.hud(show)` | `false` elrejti a játék saját HUD-ját (műszerfal, mérők, nyíl, térkép, versenyzőlista, üzenetek, chatsorok, ShowFps); a szkript `rc.hudText` / `rc.hudImage` / `rc.hudRect` elemei továbbra is rajzolódnak |
| `rc.screenshot{hideScriptHud =, scale =}` | a következő képkockát PNG-ként menti a `RcCarsRe.exe` melletti `Screenshots` mappába, és visszaadja a fájl nevét. A `hideScriptHud` (alapból `true`) kihagyja abból a képkockából a szkript saját HUD-elemeit. Csak `scale = 1` (a kép, ahogy látszik) készül |
| `rc.graphics{shadows =, reflections =}` | (1.3) a `Shadows` / `Reflections` átkapcsolása erre a játékmenetre: mindkettő `"original"`, `"realtime"` vagy `"off"` (a hiányzó mező marad). Az `rc.graphics()` a mostani `{shadows, reflections}` értéket adja. Az ini nem íródik: a játék visszaáll az értékeire a verseny végén, a verseny elhagyásakor, a modok újratöltésekor és szkripthiba esetén. Az első valós idejűre kapcsolás elkészíti az árnyéktérképeket / tükröződő kockákat (rövid akadás, néhány száz MB videomemória); a későbbi kapcsolások ezeket használják. Hálózati versenyben is szabad (csak a saját képed változik) |

- Az `rc.camera{...}` a `roll = fok` mezőt is elfogadja (pozitív: az óramutató járásával egyezően), és a verseny
  szünetelése alatt is működik.
- A bemenet csak akkor olvasható, ha a játék ablaka van elöl, és senki nem gépel szövegmezőbe (egy menü
  szövegmezője, a hálózati chatsor). Csak billentyűzettel és csak kontrollerrel is működik.
- Nem érhető el (a rendererben nincs olcsó út hozzá): mélységélesség, `scale = 2` képernyőkép, expozíció /
  telítettség. A hangulathoz az `rc.fog`, `rc.sun`, `rc.lights` és `rc.water` való.
- Biztonság: a szünetet, az elrejtett HUD-ot, a bemenet lefoglalását, a lassítást és a kamerát a játék visszaadja a
  verseny végén, a verseny elhagyásakor, a modok újratöltésekor, és ha egy szkript hibázik vagy kikapcsol, így egy
  hibás szkript soha nem hagyhatja a játékot megállítva vagy HUD nélkül.

### Fotómód építése

A `photo_mode` példamod (a `docs/modding/examples/` mappában) egy teljes fotómód egyetlen szkriptben. A magja:

```lua
local on, pos, yaw, pitch = false, nil, 0, 0

local function enter()
  local c = rc.cameraInfo()
  if not c or not rc.pause(true) then return end      -- nincs versenykamera, vagy hálózati verseny
  rc.hud(false)
  rc.input.capture(true)
  pos = {c.pos.x, c.pos.y, c.pos.z}
  yaw, pitch = math.atan(c.dir.x, c.dir.z), math.asin(c.dir.y)
  on = true
end

local function leave()
  rc.camera(nil); rc.hud(true); rc.input.capture(false); rc.pause(false)
  on = false
end

function onFrame(dt)
  if rc.input.pressed("P") then if on then leave() else enter() end return end
  if not on then return end
  if rc.input.pressed("Esc") then leave() return end
  local m = rc.input.mouse()
  yaw, pitch = yaw + m.dx * 0.003, math.max(-1.5, math.min(1.5, pitch - m.dy * 0.003))
  local fx, fy, fz = math.sin(yaw) * math.cos(pitch), math.sin(pitch), math.cos(yaw) * math.cos(pitch)
  local go = (rc.input.key("W") and 1 or 0) - (rc.input.key("S") and 1 or 0)
  pos = {pos[1] + fx * go * 6 * dt, pos[2] + fy * go * 6 * dt, pos[3] + fz * go * 6 * dt}
  rc.camera{pos = pos, target = {pos[1] + fx, pos[2] + fy, pos[3] + fz}}
  if rc.input.pressed("F12") then rc.screenshot{hideScriptHud = true}; rc.stats.add("photos") end
  rc.hudText(400, 580, "F12 photo, P leave", 0xffffffff, 0.7, "center")
end
```

A teljes példa szabadon repül: W / S a nézés irányában (fel-le is), A / D oldalra (vízszintesen, a döntés nem
fordítja el), Shift / Ctrl egyenesen fel / le, Q / E döntés, Space gyorsabb, az egér néz, a görgő zoomol, F12 a
fotó, P / Esc kilép; kontrolleren a karok, a ravaszok (le / fel), a vállgombok (döntés), a D-pad (zoom), az A (fotó)
és a Back / View / Share / Create (ki-be). Bemenet nélkül a kamera áll: a karok és a ravaszok holtsávon mennek át
(0,2 / 0,1), tehetetlenség nincs.

A gombkiosztása a mod egy sima szövegfájljában van, `photo_mode\controls.ini`, soronként egy `művelet=gomb`,
megjegyzéssel (`[Keyboard]` és `[Pad]` szakasz, a holtsávok `deadzone=` / `triggerDeadzone=`). A szkript az
`rc.readFile`-lal olvassa betöltéskor (így az Alkalmaznál és a -dev gyors újratöltésnél is: egy mappás mod
megváltozott `.ini` / `.txt` fájlja újratölti a szkriptjeit), és minden bekapcsoláskor; ismeretlen név sárga
figyelmeztetést ad, és az adott műveletnél az alapérték marad. Gombnevek: `A` .. `Z`, `0` .. `9`, `F1` .. `F12`,
`Ctrl`, `Shift`, `Alt`, `Space`, `Tab`, `Enter`, `Esc`, `Up`, `Down`, `Left`, `Right`, `MouseLeft`, `MouseRight`,
`MouseMiddle`, `WheelUp`, `WheelDown`, `None`; a kontroller nevei az `rc.input.pad` szerint. A játékos saját
példánya a `RcCarsRe.exe` melletti `Saves\Mods\photo_mode.controls.ini` fájlban (az
`rc.readUserFile("controls.ini")` olvassa) erősebb nála, és túléli a mod frissítéseit.

Fotómódban az R (kontrolleren Y / Triangle) ki-be kapcsolja a valós idejű árnyékot és tükröződést (`realtimeGfx=` a controls.ini-ben); kilépéskor az ini értékei térnek vissza.

## 6. Játékmódok (1.4)

Egy mod **játékmódot** adhat a játékhoz: saját szabályokat egy normál pályán, a játékos a gépi autók ellen. Az a mod,
amelyik az `onLoad`-ban meghívja az `rc.registerMode`-ot, megjelenik a Gyors verseny képernyő **Mód** sorában (a
verseny összefoglaló oldalán, az ellenfelek ügyessége alatt): *Verseny* (a normál verseny) és minden regisztrált mód,
a játék nyelvén írt nevével. A mód versenye a választott pályát tölti be a megszokott módon; a gépi ellenfelek száma
az ügyességtől függ (könnyű 3, normál 4, nehéz 5), legfeljebb a mód `maxCars` értéke.

### Szövegek négy nyelven

Az API minden szövege lehet egy sztring vagy egy nyelvi tábla `{en = "...", hu = "...", ru = "...", pl = "..."}`.
A játék aktuális nyelve választ (ugyanaz, mint a menüké, `[General] Language`); ha arra nincs szöveg, vagy más a
nyelv, az angol jön, ha az sincs, az első, ami van.

| Függvény | Jelentés |
|---|---|
| `rc.lang()` | a játék nyelve: `"en"`, `"hu"`, `"ru"`, `"pl"`, vagy a nyelvi mappa neve kisbetűvel |
| `rc.text(t)` | a `t` nyelvi tábla szövege az aktuális nyelven (egy sztring változatlanul jön vissza) |

### Mód regisztrálása

```lua
rc.registerMode{
  id = "zombies",                                   -- betűk, számjegyek, _ . - (egyedi)
  name = {en = "Zombies", hu = "Zombik", ru = "Зомби", pl = "Zombie"},
  description = {en = "...", hu = "...", ru = "...", pl = "..."},
  minCars = 2, maxCars = 6,                          -- 1 .. 6
  checkpoints = false,                               -- nincs ellenőrzőpont, GPS-nyíl, kör és célvonal
  laps = false,                                      -- nincs körszámláló (alapból: mint a checkpoints)
  ai = "script",                                     -- "script": a gépi autók az rc.ai-t követik; "race": versenyeznek
  respawn = false,                                   -- a játék nem tesz vissza autót (alapból true)
  hidden = true,                                     -- (1.12) nincs a Quick race Mode sorában: csak az rc.startRace{mode =} indítja
  hud = {racerList = false, place = false, lap = false, wrongWay = false},   -- a HUD részei, amelyeket a mód elrejt
  objects = "ctf_",                                 -- (1.23) a pálya ctf_... nevű példányai csak ebben a módban léteznek
  tracks = {"ps2_croco"},                          -- (1.24) csak ezeken a pályákon választható (nincs: mindegyiken)
  airTricks = true,                                -- (1.25) a levegőben a Jump nyomva tartása forgatja a játékosok autóit (szaltó, orsó, pörgés)
  checkpointOrder = "reverse",                   -- (1.32) cp_1, cp_N, ... cp_2, majd cp_1; alapértelmezés: "forward"
  carProfiles = "CarProfiles/Reverse",            -- (1.32) a mod saját CarProfiles mappája
  aiPace = 0.8, aiCatchUp = false,                  -- (1.23) az AI autók sebességszorzója (0,5 .. 2) / nincs felzárkóztatás
}
```

Az `objects` (1.23) egy névelőtagot ad meg: a pálya azon példányai, amelyek neve így kezdődik (a mód őrei, állatai, tárgyai), csak e mód futásakor töltődnek be; a normál verseny és a többi mód kihagyja őket. Az `aiPace` (1.23) ebben a módban a pálya AI-sebességszorzóját (`CoeffCommonOpponents`) váltja fel, az `aiCatchUp = false` pedig kikapcsolja az AI felzárkózását a játékoshoz. `checkpoints = false` mellett a pálya földi checkpoint-jelei és a felettük lévő nyíl is rejtve maradnak (1.23).

A `tracks` (1.24) felsorolja a pályákat, amelyeken a mód választható: a játék tíz pályája névvel (`"beach_1"` .. `"country_4"`) vagy egy hozzáadott pálya azonosítója; más pályán a Quick race és a hálózati lobby Mód sora nem kínálja, a `/mode` elutasítja, pályaváltáskor a játék visszaáll versenyre, és ha mégis ott indul (`RCCARSRE_MODE`, egy régi választás), sima verseny lesz. `tracks` nélkül minden pályán választható.

A `checkpointOrder = "reverse"` (1.32) megfordítja a fizikai ellenőrzőpontok sorrendjét: először `cp_1` (a rajt/célvonal), utána `cp_N`, `cp_(N-1)` egészen `cp_2`-ig, majd újra `cp_1`. Az `rc.checkpoint(n)` és az `onCheckpoint` továbbra is a pálya eredeti, fizikai számozását használja. A beállítás csak `checkpoints = true` mellett érvényes; a normál verseny és a többi mód változatlan.

A `carProfiles` (1.32) a modon belüli saját CarProfiles mappát jelöli ki. A fájlnevek és az AI-útvonalak kiválasztása továbbra is a szabványos `aiLayouts.ini` alapján történik, de a hozzájuk tartozó `.dat` fájlokat ebből a mappából olvassa a játék. Hiányzó fájl esetén nem helyettesíti azt a normál játék profiljával, így a normál verseny profiljai nem változnak.

Az `rc.recording` (1.32) Lua-szkriptek számára készült útvonalrögzítő. A szkript választja ki a billentyűket, a `status()` adatait a `rc.hudText` segítségével jeleníti meg, és a `save()` függvénnyel ment. A Quick Race, Ghost Race és hálózati verseny összes aktív autóját rögzíti. Minden résztvevőhöz külön, az eredeti `CarProfiles` / `GhostRecords` formátummal kompatibilis `.dat` fájl készül a `Saves\Mods` mappában.

Az `airTricks = true` (1.25) légi trükköket ad a módnak: amíg egy játékos autójának egyik kereke sem ér földet, a **Jump** (ugrás) nyomva tartása forgatja: alapból előre szaltó, **Left** / **Right** mellett orsó arra, **Back** mellett lapos pörgés (jobbra; **Left**-tel együtt balra). A forgás 0,2 s alatt éri el a másodpercenkénti egy teljes fordulatot az autó azon tengelye körül (hozzáadódik a meglévő forgáshoz); földetéréskor a bemenet megszűnik, és a fizika viszi tovább. Billentyűzettel és kontrollerrel egyaránt (a Jump vezérlő), az 1. és 2. játékosnak; más módban a Jump a levegőben semmit sem tesz, mint az eredetiben. A pontozás a szkripté: az `rc.car(i).trick` és az `onLanding` adja a fordulatokat és a landolást.

`checkpoints = false` mellett a versenyben nincs ellenőrzőpont, GPS-nyíl, rossz irány jelzés, körszámlálás és
célvonal; a helyezés képe rejtve van. Csak a rajt (3, 2, 1, GO) a játéké; GO után a mód szkriptje vezeti a versenyt,
és az `rc.mode.finish` zárja. A vízbe vagy a pályáról leeső autót a játék a gépi autók vezetési vonalainak
legközelebbi pontjára teszi vissza (`respawn = false` mellett ehelyett a mód dönt).

### A mód eseményei (csak a mód saját modjának)

| Esemény | Mikor |
|---|---|
| `onModeLoad(info)` | a mód versenye megjelent (az első képkockától, a rajt visszaszámlálása előtt), és újra a *Verseny újra*-nál. Itt állítsd be a mód kinézetét (köd, hangulat) |
| `onModeStart(info)` | GO-nál. `info` = az `rc.race()` táblája, plusz `id`, `player` (a játékos autója), `minCars`, `maxCars` |
| `onModeFrame(dt)` | minden képkockában, amíg a verseny fut (szünetben és a cél után nem) |
| `onModeTimer()` | az `rc.mode.timer` időzítője lejárt |
| `onModeEnd()` | egyszer, az `rc.mode.finish` után |
| `onRespawnBlocked(car, reason)` | `respawn = false` mellett: a játék visszatette volna az autót. `reason` = `"water"` (2 s víz alatt), `"bounds"` (kiesett a pályáról), `"zone"` (leesés-zóna), `"key"` (a játékos Reset gombja), `"flip"` (a tetején fekvő autót nem lehetett talpra állítani), `"stuck"` (a fizika szerint beragadt), `"timed"`, `"aiemu"`. Autónként legfeljebb másodpercenként egyszer |

A normál események (`onRaceStart`, `onCollision`, `onFrame`, ...) továbbra is minden modhoz eljutnak.

### A mód vezérlése (csak a futó mód saját szkriptje hívhatja)

| Függvény | Jelentés |
|---|---|
| `rc.mode.countdown(seconds, text)` | nagy visszaszámlálás a képernyő közepén (a műszerfal számbetűivel), utána a `text` 1,5 másodpercig |
| `rc.mode.message(text, seconds, color)` | üzenet a képernyő közepe alatt (alapból 3 s, fehér; `0xRRGGBB`) |
| `rc.mode.timer(seconds)` | a HUD felső órája a hátralévő időt mutatja (az utolsó 10 s-ban pirosan); `nil` / 0 kikapcsolja |
| `rc.mode.timeLeft()` | a hátralévő másodpercek, időzítő nélkül `nil` |
| `rc.mode.clock()` | másodpercek a mód kezdete (GO) óta, a szünetek nélkül |
| `rc.mode.active()` | a futó mód azonosítója, normál versenyben `nil` (bármelyik mod hívhatja) |
| `rc.mode.freeze(car, on)` | megállít egy autót (nincs gáz, fékez), pl. előnyhöz |
| `rc.mode.listText(car, text, color)` | a HUD versenyzőlistája a különbség helyett ezt a szöveget mutatja (`nil`: újra a különbséget) |
| `rc.mode.finish(results, title)` | lezárja a versenyt: minden autó befut, utána jön a játék célba érése és az eredménylap ezekkel a sorokkal. `results` = `{{car =, place =, text =}, ...}`; a `title` (alapból a mód neve) a szövegoszlop fejléce |
| `rc.mode.holdEnd{seconds =, skippable =}` | az `rc.mode.finish` után: a játék eredménylapja `seconds` (alapból 20, legfeljebb 60) másodperccel később jön, egy zárójelenethez. `skippable = false` (alapból): a játékos gombjai addig semmit sem tesznek, a szünetmenü sem nyílik meg (az ablak bezárása továbbra is kilép). Szkripthiba vagy újratöltés azonnal feloldja |
| `rc.mode.showResults()` | a visszatartott eredménylap most |
| `rc.mode.holdStart(on)` | (1.13) amíg `on`, a rajt visszaszámlálása (3, 2, 1, GO) vár, egy verseny előtti intróhoz (kameraképek, szövegek); a pálya úti autói közben már mennek. `false`-szal újra kikapcsol, magától 90 s játékbeli képkocka után, a verseny elhagyásakor, vagy amikor a mód versenye újra megjelenik (az `onModeLoad` és a *Verseny újra* törli: az `onModeLoad`-ban vagy később állítsd be). Csak egyjátékos versenyben (hálózati versenyben hatástalan). Az új állapotot adja vissza; a naplóban "Game modes: the start's countdown held / released" |
| `rc.mode.respawn(on)` | a játék autó-visszahelyezései be / ki erre a versenyre (a kezdőérték a `registerMode` `respawn`-ja). Kikapcsolva az oldalán vagy tetején fekvő autót 2 s után a helyén talpra állítja (a játékosét is), de máshová nem viszi |
| `rc.mode.respawnCar(car)` | a mód visszateszi az autót a gépi vezetési vonalak legközelebbi pontjára (`respawn = false` mellett is) |
| `rc.setCarTeam(car, n)` | az autó csapata (bármilyen szám; `rc.car(i).team`) |
| `rc.setCar(car, {model =, paint =, physics =})` | az autó a játék egy másik RC autójává válik: `model` = `"Overkill"`, `"Buggy"` vagy `"Warhammer"`, `paint` = 1 .. 4 (a garázs festései), `physics` = `true` (alapból: annak az autónak a fizikájával is megy) vagy `false` (csak a kinézet). `rc.setCar(car, nil)`: újra a saját autója. Az autó megtartja a fejlesztéseit, a hangjait és a mozgását |
| `rc.carName(car)` | a versenyző neve |
| `rc.distance(car1, car2)` | két autó távolsága méterben |

Intró a rajt előtt (1.13):

```lua
function onModeLoad(info) rc.mode.holdStart(true) end   -- az intró végén rc.mode.holdStart(false)
```

Az `rc.car(i)` táblában (1.4) van még `team`, `model` (`""` a sajátja), `paint` (0 a sajátja), `frozen` és
`contacts`: az autók, amelyekhez ebben a képkockában hozzáért (`{2, 4}`).

### Parancsok a gépi autóknak (`ai = "script"`)

Az `rc.ai(car, order)` egy gépi autót vezet (játékos autóját soha; akkor `false`-t ad vissza). A gépi autó a pálya
gépi vezetési vonalaiból épített úthálón megy (a víz és a szakadékok melletti pontok jelölve: ott lassít és távol
marad attól az oldaltól), a legrövidebb utakat keresi, beragadáskor kitér, és ha a mód engedi a visszahelyezést,
a sokszor beragadt autót visszateszi.

| Parancs | Jelentés |
|---|---|
| `{mode = "chase", target = car}` | nekimegy annak az autónak: amíg messze van, az úton, 8 m-en belül egyenesen (a sebessége szerint kicsit elé célozva) |
| `{mode = "chase", targets = {cars}}` | ugyanez az autók közül az úton legközelebbire; csak akkor vált célt, ha egy másik egyértelműen közelebb van (alapból: minden más csapatbeli autó) |
| `{mode = "flee", from = {cars}, caution = m}` | menekül ezektől az autóktól (alapból: minden más csapatbeli): az úton 30 m-en belüli, tőlük legtávolabbi helyre (a legközelebbi számít legjobban), amelynek az útja `caution` métert (alapból 6) tart tőlük; sarokba szorítva a legtöbb helyet adó úton, az üldöző mellett elmenve; a közvetlenül előtte lévő üldözőt kikerüli |
| `{mode = "stop"}` | fékezve áll |
| `{mode = "path"}` | újra a normál versenyvonal |

Minden parancs elfogad `speed` = 0,1 .. 1 gázt (alapból 1). A beragadt autó (kb. 2 s haladás nélkül) előre balra
és jobbra tapogat (a pálya falai, a víz és a szakadékok akadálynak számítanak), az akadálytól elfordított orral
hátrál, a szabadabb oldalon egy kerülőponton megkerüli, és folytatja; 4 s-ig azon az oldalon marad, hogy ne próbálja
újra ugyanazt a vonalat. Engedélyezett visszahelyezés mellett a 12 s alatt háromszor beragadt autót visszateszi.

### Hangok és a pálya háttérhangjai (1.4)

| Függvény | Jelentés |
|---|---|
| `rc.playSound(name, {volume =, loop =, car =, pos =, object =, minDist =, maxDist =, pan =, panTo =})` | a hang azonosítóval (`false`, ha nem szól). `loop = true`: az `rc.stopSound`-ig. `car = i` / `pos = {x, y, z}`: a világban elhelyezve, DirectSound 3D-vel, mint a játék saját hangjai: `minDist` (5) méteren belül teljes hangerő a kamerától, `maxDist`-ig (60) halkul -20 dB-ig, ennél halkabb nem lesz, az irányából szól (egy autó hangja követi az autót; osztott képernyőn irány nélkül). (1.14) `object = "név"`: a pálya ilyen nevű objektumánál (a pálya egy példánya, pl. egy úti autó vagy egy tárgy), és követi, ahogy egy autó hangja az autót; hiba, ha a pályán nincs ilyen objektum. `pan` = -1 .. 1, vagy `panTo = {x, y, z}`: abból az irányból, ahogy a kamera látja. Modonként egyszerre legfeljebb 16; a verseny elhagyásakor mind elhallgat |
| `rc.stopSound(handle)` | leállítja |
| `rc.soundPlaying(handle)` | `true`, amíg szól |
| `rc.object(name)` | (1.14) a pálya egy objektuma (a pálya egy példánya a neve szerint) a versenyben: `{x, y, z, roadcar, driving}`; `roadcar` = `true` egy úti autónál, `driving` = `true`, amíg az az úti autó az útvonalán megy (nem áll és nem rejtett); `nil`, ha a pályán nincs ilyen objektum, vagy nincs verseny |
| `rc.modeItem(name [, on])` | (1.23) a pálya egy **ModeItem** osztályú példánya (egy mód felvehető tárgya: 120 m-en belül látszik, másodpercenként 90°-ot fordul a függőleges tengelye körül, nem ütközik): `on`-nal megjelenik (`true`) vagy eltűnik (`false`), `true`-t ad, ha létezik; `on` nélkül `true` / `false`, hogy látszik-e, `nil`, ha nincs ilyen. Egy pálya a `"ModeItem"` osztály-chunkkal adja egy példánynak ezt az osztályt (a research\ps2\ps2level2sb.py a PS2 Hot Pot dobozaihoz írja) |
| `rc.roadcarSound(name, on)` | (1.14) `false` elnémítja az úti autó saját osztályhangját (a pálya Roadcar / Roadcar_slow csatornáját) egy szkriptnek, amely saját hangot ad neki (`rc.playSound(name, {object = ..., loop = true})`); `true` (vagy argumentum nélkül) visszaadja. `true`-t ad, ha a pályán van ilyen úti autó; a pálya elhagyásáig marad |
| `rc.listModFiles(folder, pattern)` | a mod saját fájljai abban a mappában, amelyek neve illeszkedik (`*`, `?`), pl. `rc.listModFiles("sounds", "hit*.wav")`; az üres fájlok kimaradnak (figyelmeztetéssel) |
| `rc.levelAmbient(on, music)` | `false` elnémítja a pálya ismétlődő háttérhangjait (a háttérzajokat, a tengert, a patakokat és a vízesést; az egyszeri hangok, pl. egy tárgy vagy kő ütközése és a hangok, beszéd maradnak, ahogy az autók, az effektek és a szkriptek hangjai is); `music` = a verseny zenéjének dB-je (0 ahogy be van állítva, -100 néma; a menük zenéje marad). A verseny elhagyásakor, újratöltéskor és a mod szkriptjeinek leállásakor visszaáll |
| `rc.fog{...}` | (1.4) `true`-t ad vissza, ha a játék köde látszik (Beállítások / Videó köd be) |
| `rc.hudParts{racerList =, place =, lap =, gps =, map =, timer =, speedo =, boost =, wrongWay =}` | `false` elrejti a játék HUD-jának azt a részét (versenyzőlista, helyezés, körszámláló, GPS-nyíl, minitérkép, óra, sebességmérő, gyorsító, a rossz irány jelzése és hangja), `true` újra megmutatja; argumentum nélkül annak táblája, ami látszik. A verseny elhagyásakor, a *Verseny újra*-nál, újratöltéskor és a szkriptek leállásakor visszaáll |
| `rc.textWidth(text, size)` | egy `rc.hudText` szöveg szélessége a 800 x 600-as egységekben, abban a méretben (a felületméretezéssel és a HudScale-lel együtt), a szövegek középre vagy egymás alá igazításához; az `rc.hudText` utolsó argumentuma lehet `{align = "center"}` (vagy `"right"`) is |
| `rc.replaceTexture(gameTexture, modFile)` | a játék ilyen nevű (már betöltött, pl. egy gyalogos vagy egy sirály) textúrája a mod képét mutatja (`.png` / `.dds` / `.csi`, a `textures\` vagy `skins\` alatt is) az `rc.restoreTexture(name)` / `rc.restoreTextures()` hívásig; textúra-újratöltés után is megmarad; a verseny elhagyásakor, a *Verseny újra*-nál, újratöltéskor és a szkriptek leállásakor magától visszaáll. A mod `Textures\` mappájában lévő fájllal szemben csak addig hat, amíg a szkript akarja |

### Kamerautak (1.4)

| Függvény | Jelentés |
|---|---|
| `rc.cameraPath{points = {{pos =, target =, fov =, roll =}, ...}, duration =, ease =, blend =}` | az 1. játékos versenykamerája végigrepül a pontokon: sima görbe a helyeken és egy a célpontokon, a `fov` / `roll` közöttük, `duration` másodperc alatt (alapból 10), `ease` = `"inout"` (alapból), `"in"`, `"out"`, `"linear"`, a játék kamerájától `blend` másodperc alatt átúszva. Utána az utolsó ponton marad. Legfeljebb 16 pont; az `rc.camera(...)` vagy az `rc.cameraPath(nil)` befejezi; a versennyel véget ér |

A mód köde, napja, fényei, vize és kamerája a zárólapján megmarad (a normál verseny a célnál visszaállítja); a
verseny elhagyásakor, a *Verseny újra*-nál és újratöltéskor áll vissza. A *Verseny újra* (az eredménylapon, a
szünetmenü újraindítása, a hálózati újra) mindent felold, mint a verseny elhagyása: a kamerát és az útját, a vég
visszatartását, a szünetet és a lassítást, a rejtett HUD-ot és részeit, a bemenet elfogását, a kinézetet, a hangokat
és a háttérhangot, az `rc.setCar` cseréket (minden autó újra a saját modelljével, festésével és fizikájával), a
csapatokat, a listaszövegeket, a gépi parancsokat, a visszahelyezés tiltását, az időzítőket és az üzeneteket; utána a
mód elölről indul (`onModeLoad`, `onModeStart`). Amíg egy mód
némán tartja a verseny zenéjét (`rc.levelAmbient(false, -100)`), az eredménylap zenéje is néma marad, így a mód saját
zárózenéje hallatszik; a zene a verseny elhagyásakor tér vissza. Hangfájlok: `.wav` (PCM vagy Microsoft ADPCM),
`.ogg`, `.mp3`, `.au`.

### Hálózati versenyek (1.5)

A módok hálózati versenyben is futnak. A gazdagép a lobbiban a `/mode <id>` csevegőparanccsal választ (`/mode`
felsorolja a módokat, `/mode race` újra a sima verseny); a mód modja minden játékosnál kell. A versenyben **minden
gép futtatja a mód szkriptjét, de csak a gazdagépé dönt**:

| Hívás / esemény | Mit csinál |
|---|---|
| `rc.mode.host()` | `true` azon a gépen, amelyiknek a szkriptje dönt: egyjátékos módban mindig, hálózatban csak a gazdagépen |
| `rc.mode.send(name, ...)` | a döntő szkript közli, mit döntött: az `onModeEvent(name, ...)` itt azonnal lefut, a klienseken pedig amikor az üzenet megérkezik. Értékek: `nil`, logikai, szám, szöveg (legfeljebb 32, 1000 bájt). Kliensen nem csinál semmit, `false` az eredménye |
| `onModeEvent(name, ...)` | itt változtasd a kört (`rc.setCar`, `rc.setCarTeam`, `rc.mode.freeze` / `listText` / `message` / `timer` / `finish` ...), így minden gép ugyanazokat a hívásokat teszi |
| `onModeLoad(info)` / `onModeStart(info)` | `info.network` (hálózati verseny) és `info.host` (ez a gép dönt) |

- Csak ott dönts, ahol `rc.mode.host()` igaz (`onCollision`, `onModeTimer`, az `onModeFrame` ellenőrzései), és az időt
  vagy a véletlen választást küldd el, ne vedd újra minden gépen.
- A gazdagép `onCollision` eseménye megkapja azokat az érintéseket is, amelyeket a kliensek a saját autójukról
  jelentenek; az `onRespawnBlocked` csak a gazdagépen fut (a kliens szól a saját autójáról); a gazdagépen az
  `rc.mode.respawnCar(car)` egy másik játékos autóját annak a játékosnak a gépén teszi vissza.
- `rc.options`: a `perPlayer = true` beállítás (kép, hang) minden játékosé marad; a többinek a verseny alatt minden
  gépen a gazdagép értéke él (`rc.setting`).
- Hálózati versenyben nincs gépi autó (`rc.ai` eredménye `false`), az `rc.setCar` csak a gép saját autójának a
  fizikáját cseréli, és a visszatett autó a rajthelyére kerül (az útpontok a gépi autók útvonalaiból vannak).

### A Zombik példa

A `docs\modding\examples\zombies` egy fogócska: 10 másodperc előny után ("Fuss!") egy véletlen autó (a tiéd vagy egy
gépié) lesz a zombi: egy Warhammer zöld terepszínű festéssel, és úgy is megy. A túlélőhöz (a beállított erősségű
autó-autó érintéssel) hozzáérő zombi megfertőzi. A zombik nyernek, ha mindenki fertőzött; a túlélők, ha lejár az idő
(alapból 5:00). Az eredmények mutatják, ki élte túl és ki mikor fertőződött. A gépi zombik az úton elérhető
legközelebbi túlélőt üldözik, a gépi túlélők menekülnek. Szürkészöld köd üli meg a kört, egyre sűrűbb, ahogy fogynak a
túlélők; fertőzéskor a kontroller fénysávja zöld lesz és rezeg; az `rc.stats` számolja a köröket és a győzelmeket
zombiként / túlélőként. A versenyzőlista helyén saját állapotsort mutat (túlélők / zombik, hátralévő idő, a
szereped). Beállítások oldala: időkorlát (1 .. 10 perc), előny, fertőzés erőssége, köd be / sűrűség, a
zombi MI agresszivitása, a túlélő MI óvatossága, háttérhang be / hangerő, szívverés be / hatótáv, mi lesz a kieső
túlélővel (zombi lesz / kiesik), mennyi idő múlva kerül vissza az útra a kiesett zombi, zárókamera be / ki. Minden
szöveg négy nyelven. Ebben a módban a játék nem tesz vissza autót (`respawn = false`): a tetején fekvő autót a helyén
talpra állítja. A kör végén zárójelenet (VR-ben nem): a zombik győzelménél az utolsó áldozat fölül emelkedik a kamera
a zombik fölé, a túlélőknél körbejárja őket; becsúszik egy eredménytábla (túlélési idők, ki kit kapott el, az utolsó
túlélő, az összesítés, a legjobb túlélési időd az `rc.stats`-ból); nem lehet átugrani, a jelenet vagy a zárózene
hosszáig tart (legfeljebb 30 s), utána jön az eredménylap. A játékhoz másold a `zombies` mappát a játék `mods`
mappájába.

A hangjai a mod szerzőjének saját fájljai, és **nem** részei a nyilvános példának; tedd a sajátjaidat a mod `sounds\`
mappájába (a hiányzókat figyelmeztetéssel kihagyja): `zombie_ambient.mp3` (a kör háttérhangja a pályáé helyett),
`thunder01.wav` (új zombi, az egész pályán hallható onnan, ahol történt), `zombie_attack*.wav` (a fertőző érintés,
mindkét autónál), `heart_beat.wav` (a szívverésed a legközelebbi zombi irányából, gyorsabban, ahogy közeledik),
`zombie_outro.mp3` (a zombik nyernek), `humans_win.wav` (a túlélők nyernek).

## 6a. Hozzáadott autók, karosszériák és festések (1.6)

Egy mod úgy is adhat autót, karosszériát és festést a játékhoz, hogy a játék sajátjait nem cseréli le. A szkript
betöltésekor hívd ezeket:

```lua
-- a car with a chassis of its own (it drives as its base car unless it gives physics values)
rc.registerCar{
  id = "mycar", name = {en = "My car", hu = "Az autóm"},
  base = "Buggy",                   -- "Overkill", "Buggy" or "Warhammer" (or 1 .. 3)
  file = "RCCarsDB/mycar.sb",       -- a scene database of the mod
  model = "MyCar",                  -- its models: MyCar, MyCarLOD1, MyCarLOD2, MyCarLOD3
  skin = "mycar_sk", paints = 3,    -- the paints: textures mycar_sk1 .. mycar_sk3
  physics = {springLength = 0.17, wheelRad = {0.063, 0.063, 0.063, 0.063}},   -- optional: its own values
  physicsScale = {speedBaseMax = 0.93, tyresFront = 0.77, tyresRear = 0.77}, -- optional: factors on the base car's
}
-- one more body for a car (the game's or an added one): the same chassis and physics
rc.registerBody{id = "mybody", name = "My body", car = "Buggy",
                file = "RCCarsDB/mybody.sb", model = "MyBody", skin = "mybody_sk", paints = 2}
-- one more paint for a car's own body, or (body = "mybody") for an added body
rc.registerSkin{car = "Buggy", name = "Blue", texture = "myskin_a", texture2 = "myskin_b"}
```

- **`rc.registerCar`**: saját vázú autó. A `base` autó helyét használja a játékos profiljában (akkor lehet vele
  versenyezni, ha az alapautó a játékosé), annak a hangját és fejlesztéseit; semmi újat nem ment. `physics` /
  `physicsScale` nélkül pontosan úgy megy, mint az alapautó. `price` (ár) mezővel (1.15, 6c. fejezet) viszont a
  garázs árulja, saját fejlesztésekkel.
- **`rc.registerBody`**: másik karosszéria egy meglévő vázra: a `car` a játék egyik autója vagy egy hozzáadott autó
  `id`-je. Úgy megy, mint az az autó.
- **`rc.registerSkin`**: egy további festés. Csak `car`: az autó saját karosszériájához; `body`: egy hozzáadott
  karosszériához. A `texture2` a játék Buggy és Warhammer autójának második (B) textúrája, ezek kettőt használnak. A hálózati lobby Car setup oldalán a „Next skin” a regisztrált skineken is végigmegy (2026-12-10 óta); akinél ugyanez a skin megvan (ugyanazok a textúranevek), az látja az autón, a többiek az autó első festését.
- A Gyors verseny autóválasztója a játék autóit sorolja fel, mindegyik után a hozzá adott karosszériákkal, majd a
  hozzáadott autókat az övéikkel. Az előnézet alatti **Skin** (Festés) sor választja a festést (a „-" a profil
  festése). A választásokat nem menti. A Szellemverseny oldala is felkínálja őket (2026-12-10 óta); a szellemed a te autódat vezeti. A hálózati játék és az osztott képernyő a játék autóit használja; a garázs
  és a bajnokság az `price` mezővel regisztrált autókat és karosszériákat is (1.15, 6c. fejezet).
- A `file` a mod egy jelenet-adatbázisa (`.sb`) a `<model>`, `<model>LOD1` .. `<model>LOD3` modellekkel: a teljes
  autó (váz és karosszéria), karosszériánál is. A modell objektumai az alapautóét követik (`WHEEL_FRONT_LEFT`, a
  tengelyek, a `booster_N` / `compressor_N` fejlesztés-alkatrészek ...): a játék a kerekek helyét a modellből veszi.
- A modell textúráinak adj a modhoz tartozó saját nevet, így egy másik autó textúráját sem cseréled le. A `skin` a
  festések textúranevének eleje; a modellnek mindet fel kell sorolnia (`<skin>1` .. `<skin><paints>`).
- A `physics` a játék saját mértékegységeiben ad értéket, a `physicsScale` az alapautó értékét szorozza. Nevek:
  `speedBaseMax`, `speedBoostMax` (km/h), `boostSpeedUp`, `boostSpeedDown`, `boosters`, `resonators`, `resonatorsForce`, `tyreUpgrades` (4 each), `tyresFront`, `tyresRear`, `angleDriftOn`, `speedDriftOn`, `coeffDriftRear`, `coeffDeepSand`, `coeffWater`, `speedAngMaxRel`, `frictionBearings`, `airResistance`, `angleSteer`, `springLength`, `springLenMin`, `springLenMax`, `springKPos`, `springKSpeed`, `springDx`, `springTouchPoint`, `springDz`, `coeffMomentOX`, `coeffMomentOZ`, `lenAxe`, `angleUpMax`, `angleDownMax`, `wheelRad` (6), `bodyRad` (4), `bodyPos` (4 x {x, y, z}), `centreMass`.
- Sugárhajtás (hajtóműves autóhoz, mint a PS2-es játék CCCP-je): ha a `physics` megadja a `jetForceForward` értéket, az autó sugárhajtást kap. A PS2-es játék kódját követi, és **csak a levegőben** hat (amikor egy kerék sem ér földet); a földön az autó a kerekeivel megy, mint bármelyik másik. A levegőben: az autó arra repül, amerre néz (az oldalirányú sodródása `jetSideDecayTime` alatt megszűnik), a gáz a vízszintes haladási iránya mentén tolja `jetForceForward` erővel (hátramenet a felével), a kormány `jetForceRotate` erővel tolja az oldalsó hajtóműnél (`jetLeverLen` távolságra), amíg a fordulási perdület el nem éri a `jetMaxYawImpulse` értéket, és az autó vízszintbe fordul (az iránya megmarad) legfeljebb 160 fok/másodperccel, így a kerekeire érkezik. Az erők nincsenek megszorozva az autó tömegével. Elfogadott, de nem használt kulcsok (a kiolvasott PS2-es kód sem használja őket): `jetStabYawSpeed`, `jetStabRollSpeed`, `jetStabRollAngle`, `jetRotateMinSpeed`, `jetCoeffSand`, `jetCoeffGrass`; a `jetPitchDecayTime` a `jetSideDecayTime` régi neve. A `jetGravitySpeed = {..}` és a `jetGravity = {..}` (legfeljebb hat pont, növekvő sebességek km/h-ban) az autó gravitációját a sebességétől teszi függővé, ahogy a PS2-es autónál van (a játék gravitációja 10); az autó ettől magasabbra és messzebbre is ugrik.
- Hangok (1.7), az `rc.registerCar` és az `rc.registerBody` számára: a `sound = "Overkill" | "Buggy" | "Warhammer"` (vagy 1 .. 3) megadja, melyik gyári autó motorhang-készletével szóljon az autó (alapértelmezés: az alapautóé); a `sounds = {motor_accel1 = "mycar_accel", ...}` egyes hangokat a mod saját fájljából játszik le: a kulcs a játék hangneve (az Overkill nevei minden készletre működnek: `motor_accel1`, `motor_engine`, `motor_idle`, `motor_off`, `motor_reverse`, `motor_decel1` .. `3`, `motor_accel1_ws`, `motor_engine_ws`, `motor_decel1_ws`, `Motor_flying2`, `Motor_flying_end2`, `car_boost`, `car_boost_end`, `car_flying`, `car_landing`, `car_break`, `car_cdt_*`, `car_surf_*`, `car_hit_*`), az érték egy kiterjesztés nélküli fájlnév a mod `Sound` mappájában (`Sound/mycar_accel.wav`). A hiányzó fájl a naplóba kerül, és a játék saját hangja szól. A hangbeállítás nélküli karosszéria úgy szól, mint az autója. Csak a játékos autója használja (az ellenfelek a játék közös AI-hangjaival szólnak). A motorhangnak nincs hangmagasság-váltása: a játék a `motor_accel1` felvételbe a sebességsáv szerint 0 / 1,38 / 3,35 / 6,81 másodpercnél lép be, ezért a csere ugyanígy emelkedjen.
- Mindegyik hívás eredménye `true`; az azonos `id`-jű autót / karosszériát felülírja. Legfeljebb 16 autó,
  48 karosszéria, 1024 festés (egy autóhoz vagy karosszériához legfeljebb 256 jelenik meg).

## 6c. A garázs (1.15)

Az **`price`** (ár) mezővel regisztrált autót vagy karosszériát a garázs úgy árulja, mint a játék saját autóit: a
játékos a profil pénzéből megveszi, ott veszi meg és szereli fel a turbó / motor / abroncs szintjeit, a *Next skin*
gombbal váltogatja a festéseit, és el is adhatja (az árak 90 %-áért, ahogy a játék garázsa fizet). A leírása az
előnézet mellett látszik.

```lua
rc.registerBody{id = "mybody", name = {en = "My body", hu = "A karosszériám"}, car = "Overkill",
                file = "RCCarsDB/mybody.sb", model = "MyBody", skin = "mybody_sk", paints = 3,
                description = {en = "4WD, heavy load\nChassis: Road Rage RR", hu = "4WD, nagy teherbírás"},
                price = 1500,                                 -- a garázsbeli ár
                upgrades = {booster = {90}, engine = {225, 590}, tires = {175, 390, 925}},
                upgradeText = {engine = {"Acceleration: +10%", {en = "Acceleration: +20%", hu = "Gyorsulás: +20%"}}}}
```

- `price`: mennyi pénzbe kerül (0 .. 100000000). `price` nélkül az autó / karosszéria olyan marad, mint 1.15
  előtt: ingyen jár az alapautóval, az alapautó fejlesztéseivel.
- `upgrades`: a garázsban kapható szintek részenként és áraik: a `booster`, `engine` és `tires` egy-egy legfeljebb
  háromelemű árlista (1., 2., 3. szint). Kevesebb ár: csak azok a szintek (a többit az oldal *Nem elérhető*-nek
  mutatja, „Ez a fejlesztés nem szerelhető fel erre az autóra"); `{}`: abból a részből semmi (a füle kikapcsolva
  marad); egy `n` szám: `n` szint az alapautó áraival; a nem említett rész: az alapautó három szintje és ára (a
  játék garázsa az abroncsot a rezonátor táblájából árazza, ez az alapérték is).
- `upgradeText`: a szintek leírása a fejlesztési oldalakon; a `booster` / `engine` / `tires` egy-egy legfeljebb
  háromelemű szöveglista (szöveg vagy nyelvi tábla); ahol nincs, ott a játék saját alkatrész-szövege látszik. Az
  alkatrész neve és képe az alapautóé.
- A `description` (1.6, minden hozzáadott autónak / karosszériának lehet) a garázsban látszik. A nevek és szövegek
  UTF-8-ak.
- A garázsban árult hozzáadott autóval vagy karosszériával csak akkor lehet a Gyors versenyen és a bajnokságban
  versenyezni, ha a játékos **megvette** (különben a Gyors verseny oldala *Nem elérhető*-t ír és a Verseny gomb
  kikapcsolva marad, mint a játék autóinál). A bajnokság akkor vezeti, ha az a garázsban kiválasztott autó. Egy
  szkript `rc.startRace{car = ...}` hívása megvétel nélkül is vezetheti (meg nem vett autó fejlesztés nélkül megy).
  A szellemverseny nem kér tulajdont, mint a játék autóinál sem.
- A verseny a fejlesztéseket és a festést az autó / karosszéria saját bejegyzéséből veszi, sosem az alapautóéból.
- Amit egy profil ezekből vett, az a profil saját `.scp` fájljától (aminek a formátuma az eredeti játéké marad)
  külön van: `Saves\ModCars\<profil>.ini`, egy `[id]` szakasz `owned`, `booster`, `engine`, `tires` és `paint`
  kulcsokkal. A `.scp`-ben csak a profil pénze változik, mint a játék saját vásárlásainál. Egy éppen nem betöltött
  mod bejegyzései megmaradnak, így a mod visszatértével minden újra ott van. Új bajnokság (vagy új profil)
  elfelejti őket; a profil törlése a fájlját is törli.
- A `RcCarsRe.ini` `[Mods]` `ModGarage=0` az egészet kikapcsolja: ekkor minden hozzáadott autó és karosszéria
  újra ingyen jár az alapautóval (a bejegyzések a fájlokban maradnak).

## 6b. Főmenü-bejegyzések, verseny indítása, tárgyak fellökése (1.9)

```lua
rc.registerMenu{id = "tutorial", name = {en = "Tutorial", hu = "Oktató"}, onSelect = function()
  rc.startRace{track = "beach_1", car = "Buggy", laps = 3, mode = "my_mode"}
end}

function onObjectHit(car, name)            -- a car knocked a can, a ball, a bottle ...
  rc.log(rc.carName(car) .. " hit " .. name)
end
```

| Függvény | Leírás |
|---|---|
| `rc.registerMenu{id =, name =, screen =, onSelect =}` | gombot ad a főmenühöz, a Mods és a Credits közé, vagy (1.30) `screen = "championship"` esetén a bajnokság képernyőjéhez, ahol az összes modra együtt egy ilyen gombnak van hely. A régebbi exe-k figyelmen kívül hagyják a `screen` mezőt, és a főmenübe teszik a gombot. A `name` szöveg vagy nyelvi tábla; az `onSelect` a gomb megnyomásakor fut le. A főmenüben összesen két ilyen gombnak van hely (az összes modra együtt); a harmadik figyelmeztetéssel kimarad, a hívás `false` értéket ad. Ha van bejegyzés, a menü gombjai kicsit közelebb kerülnek egymáshoz |
| `rc.startRace{track =, car =, laps =, mode =, paint =}` | Gyors versenyt indít a menükből. `track`: a játék tíz pályájának egyike (`"beach_1"` .. `"country_4"`, a megjelenített név, vagy 1 .. 10); `car`: 1 .. 3, `"Overkill"` / `"Buggy"` / `"Warhammer"`, vagy egy hozzáadott autó, illetve karosszéria azonosítója (alapértelmezés: a játékos autója); `laps`: a körök száma; `mode`: egy `rc.registerMode` hívással regisztrált játékmód azonosítója (alapértelmezés: sima verseny). `true`, ha az indítás sorba került (egy másodpercen belül megtörténik), különben `false` és az ok (verseny fut, hálózati játék, nincs kiválasztott játékos) (1.14) `paint`: az autó / karosszéria festése, 1-től, ahogy a Gyors verseny skinválasztója számozza (alapból a játékos saját választása). |
| `rc.leaveRace()` | (1.14) elhagyja a versenyt, ahogy a szünetmenü *Kilépés* gombja (semmit nem ment), a következő frame elején; utána visszajön a menü (`onMenu`). Csak egyjátékos versenyben; `false`, ha nem ilyenben van |
| `rc.addSpin(car, x, y, z)` | ennyivel változtatja az autó szögsebességét (rad/s a világ tengelyei körül), például hogy a játékos a levegőben forgathassa az autót. Csak saját fizikájú autóra (a játékosokéra), hálózati versenyben nem; `true`, ha megtörtént |

### Modok menüoldalai és a bajnokság adatai (1.30)

Az [útvonalpélda](examples/zz_pagetest/scripts/main.lua) a játék saját menüelemeit használja. Billentyűzettel,
egérrel, görgővel és kontrollerrel is kezelhető. A HUD az oldal fölé rajzolható. A `Menu3d` kikapcsolva maradhat.

- Az `rc.registerPage{id =, title =, items = {...}, buttons = {...}, onPress =, onSelect =, onChange =, onBack =}`
  létrehozza vagy lecseréli a mod oldalát. Az azonosító 1–31 ASCII betűből, számjegyből, pontból, kötőjelből
  vagy aláhúzásból állhat. Egy oldalon legfeljebb nyolc elem és nyolc gomb lehet, mindegyik külön `id`-vel.
  A címek, feliratok és választási lehetőségek szövegek vagy nyelvi táblák lehetnek.
- Az elemek mezői az `id`, a `type`, a `text` és az opcionális `disabled`. A `text` feliratot mutat.
  A `choice` mezői a `values` (1–32 lehetőség) és a `value` (1-től számozva). A `slider` egész számokat használ
  a `min`, `max`, `step`, `value` mezőkben, legfeljebb 1000 lépéssel. A maradék helyet egy `list` töltheti ki.
  Legfeljebb hat oszlopa lehet, például `columns = {{text = "Pénz", width = 0.3, align = "right"}}`,
  és 100 sora, például `rows = {{cells = {"150"}, color = 0xff6060}}`. A szélességek arányokat adnak meg.
  Az igazítás `left`, `center` vagy `right`. Egy cella legfeljebb 63 karakteres egyszerű szöveg.
  A sor RGB-színe elhagyható. A szövegek hossza a címekben, az oszlopcímekben, a választási lehetőségekben, valamint
  a `choice` és a `slider` feliratában legfeljebb 63, az oldal gombjain 127, a `text` elemekben 255 karakter.
  A korlátok túllépése Lua-hibát okoz.
- Az `rc.registerMenu{id = "route", name = "Útvonal", screen = "championship", onSelect = function() rc.openPage("route") end}`
  gombot ad a bajnokság képernyőjéhez. Itt a modok összesen egy helyen osztoznak. A főmenü két helye ettől
  független. A `screen` elhagyásával a gomb a főmenübe kerül.
- Az `rc.openPage(id)` a menü vagy egy másik oldal fölé nyitja az oldalt (legfeljebb nyolc különböző oldal).
  Az `rc.closePage()` a mod legfelső oldalát zárja be. Az
  `rc.messageBox{text = "...", yes = "Igen", no = "Nem", onAnswer = function(yes) ... end}` logikai értéket ad át.
  A `no` nélkül egy gomb jelenik meg. A szöveg legfeljebb 255, a `yes` és a `no` legfeljebb 29 karakteres.
  A képernyőváltás a függvény visszatérése után történik. Egyszerre egy
  kérés lehet függőben. A hívások sikertelenség esetén `false` értéket adnak, például verseny vagy betöltés
  közben, nyitott üzenetablaknál vagy ismeretlen oldal esetén.
- Az `onPress(id)` gombnyomásra, a listán Enterre vagy dupla kattintásra fut. Az `onSelect(id, row)` a kijelölt
  sor 1-től induló sorszámát adja át, az `onChange(id, value)` a választás sorszámát vagy a csúszka értékét.
  Az OK, a Vissza és az Esc az `onBack()` függvényt hívja. Csak a `true` tartja nyitva az oldalt.
  A szkript újratöltése vagy kikapcsolása bezárja az oldalait és az üzenetablakait.
- Az `rc.updatePage(pageId, itemId, fields)` zárt oldalon is módosít egy elemet vagy gombot.
  A mezők lehetnek például `{text = "..."}`, `{value = 2}`, `{disabled = true}`, `{rows = rows, selected = 4}`.
  A frissítés lehetőség szerint megtartja a fókuszt és a görgetés helyét. Nem hívja az `onChange` vagy az
  `onSelect` függvényt. A `selected` nélkül a kijelölés sorszáma megmarad, ha pedig a sor megszűnt, az utolsó sorra kerül.
- Az `rc.career()` profil nélkül `nil`, egyébként a `name`, `cash` (pénz), `points` (pontok), `car` (1–3),
  `cars[1..3]` és `places[1..10]` mezők másolata. Az autókhoz az `owned` logikai érték és a `booster`, `engine`,
  `tires` szintje (0–3) tartozik. A legjobb bajnoki helyezésnél az 1 győzelem, a `nil` még nincs eredmény.
  Profilváltáskor vagy adatváltozáskor az `onCareer()` képkockánként egyszer fut. Itt kérj új másolatot.
  Az `onProfile` az új bajnokság megerősítését változatlan adatoknál is jelzi.

### Magát kikapcsoló mod (1.31)

Egy mod megnézheti a többi modot, és kikapcsolhatja magát, például ha csak egyedül működik:

```lua
local function reasonToStayOff()
  local mods, needsRestart = rc.mods()
  if needsRestart then
    return {en = "Restart the game first.", hu = "Előbb indítsd újra a játékot."}
  end
  for _, mod in ipairs(mods) do
    if mod.loaded and not mod.own then
      return {en = "My mod does not run together with\n" .. mod.title .. ".",
              hu = "A modom nem fut együtt ezzel:\n" .. mod.title .. "."}
    end
  end
end

function onLoad()
  local reason = rc.disableSelf and reasonToStayOff()
  if reason then
    rc.disableSelf(reason)
    return
  end
  -- itt indul a mod
end
```

| Függvény | Mit csinál |
|---|---|
| `rc.mods()` | a `mods, needsRestart` értékeket adja vissza. `mods` = az összes mod a Modok képernyő sorrendjében, a legfelső az első, a szkript nélküliek is, mindegyik `{name, title, loaded, own}` alakban. `name` = a mappa neve, vagy az archívumé `.zip` nélkül, ahogy az `rc.modName`-ben; `title` = a `mod.ini` `Name` értéke, ha nincs, a `name`; `loaded` = `false`, ha a mod ki van kapcsolva; `own` = `true` a hívó modnál. `needsRestart` = `true`, ha a csak induláskor olvasott fájlok (`*.gm`, `RCCars.sb`, `Interface.sb`, `RaceTextures.sb`, `Splines\`) megváltoztak a játék indítása óta |
| `rc.disableSelf(notice)` | kikapcsolja a hívó modot, ahogy a Modok képernyőn a kikapcsolás és az Alkalmaz, majd üzenetablakban megmutatja a `notice` szövegét (szöveg vagy nyelvi táblázat). `notice` nélkül nincs ablak |

- Az `rc.mods()` minden híváskor újra beolvassa a listát. Az `onLoad`-ban és a menükben használd, ne minden képkockában.
- Az `rc.disableSelf` után a futó függvény még végigfut. Ezután a mod szkriptjei bezárulnak: nem kapnak több
  eseményt, és semmit sem rajzolnak.
- A többi egy menüre vár: a mod bekerül az `RcCarsRe.ini` `ModsDisabled` listájába, a modok újratöltődnek, és megnyílik
  az üzenet. Verseny közben és hálózati játékban ez a kilépésig vár, és a mod többi fájlja (képek, hangok) addig
  használatban marad. A `ModOrder` és a többi mod nem változik.
- A Modok képernyőn az Alkalmaz után a mod kapcsolója kikapcsolt állásban van, és a „Modok alkalmazva” helyett az üzenet
  jelenik meg. Üzenet nélkül a „Modok alkalmazva” látszik.
- Az üzenet legfeljebb 255 karakter, a többi lemarad. Az ablak nem tördeli a hosszú sorokat: törd meg őket `\n`-nel.
  Három sor fér el.
- A játékos a Modok képernyőn újra bekapcsolhatja a modot. Ekkor az `onLoad` lefut, és újra dönt.
- Ha két mod egymást utasítja el, mindkettő kikapcsol, és az üzeneteik egymás után jelennek meg.

### Hozzáadott pályák (1.10)

```lua
rc.registerTrack{id = "tutorial", name = {en = "Tutorial", hu = "Oktatópálya"},
  description = {en = "Learn to drive.", hu = "Tanulj meg vezetni."},
  level = "tutorial",                    -- RCCarsDB/tutorial.sb of the mod
  picture = "tutorial_pic",              -- the selection picture on the Quick race page
  loading = "tutorial_load",             -- the loading screen's big picture
  shots = {"tutorial_s1", "tutorial_s2"},  -- up to four more small pictures of the loading screen
  ai = "tutorial_ai.ini"}                -- Scripts/tutorial_ai.ini of the mod: the opponents
```

Az `rc.registerTrack` a mod egy pályáját adja a Gyors verseny oldalához, a játék tíz pályája után (az 1.18-as API óta akárhány hozzáadott pálya; előtte legfeljebb 24, az 1.14-es API előtt 8). Minden, amit megnevez, a játék saját formátumában van, a mod mappáiban:

- `level`: a pálya adatbázisa, `RCCarsDB/<level>.sb`, úgy felépítve, mint a játék pályái (a `Checkpoints` mappa a `cp_1` .. `cp_8` jelölőkkel, a `Player` példány, és így tovább).
- `picture`: a pálya kiválasztásakor mutatott textúra (a mod `Textures` mappájában). `loading`: a betöltőképernyő nagy képe; `shots`: legfeljebb négy további kis kép a betöltőképernyőre. Ami kimarad, annak a helyén a `picture` áll; `picture` nélkül az első gyári pálya képei látszanak.
- `ai`: az ellenfelek leírása a mod `Scripts` mappájában, úgy megírva, mint a játék `Scripts/AIlayouts.ini` fájlja: az `AIPlayer<n>` szakaszok és egy `AIRace1` szakasz a `PlayerPath`, `AI<n>Path` (felvett menetek a `CarProfiles/` mappában), `AI<n>Car`, `AI<n>Ref`, `AI<n>Races` stb. kulcsokkal. `ai` nélkül a pályán nincs ellenfél, és a játékos a pálya `Player` példányánál indul.
- `name`, `description`: szöveg vagy nyelvi tábla.
- `map` (1.14): a verseny képernyőjének térképe, `{picture = "<textúra>", points = {{x, z, u, v}, {x, z, u, v}, {x, z, u, v}}}`: egy kép a mod `Textures` mappájában (512 x 512, mint a játék saját `trackmap_<n>` képei; a verseny ennek egy, az autó körüli ablakát mutatja) és a pálya három helye (x, z méterben) a képen elfoglalt helyükkel (u, v: 0 .. 1 a bal felső saroktól). A három pont affin leképezést ad, ezért nem eshetnek egy egyenesre. `map` nélkül a verseny nem mutat térképet.
- (1.14) A `picture`, `loading`, `shots` és `map.picture` textúraneve a mod `Textures` mappája alatti almappát is megnevezhet: a `"maps\cuba_pic"` (vagy `"maps/cuba_pic"`) a `Textures/maps/cuba_pic.png`.

Az `rc.startRace{track = "<id>"}` az azonosítójával indít el egy hozzáadott pályát. A hozzáadott pályák nincsenek benne a Bajnokságban és a többjátékos oldalakon, és nem készül róluk rekord vagy statisztika. A Szellemverseny felkínálja őket (2026-12-10 óta); a Multicar szellemek a `Saves\GhostRecords\Mods\<id>\` mappába kerülnek.

### A mod saját modelljei (1.11)

```lua
rc.registerModel("MyCan", "RCCarsDB\\my_props.sb")
```

Az `rc.registerModel(name, file)` megmondja a játéknak, hogy a `name` nevű modell a mod saját adatbázisfájljában van. Egy pálya ezután használhatja a példányai prototípusaként: ilyenek egy hozzáadott pálya tárgyai (dobozok, labdák stb., a játék `stone.sb` modelljeihez hasonlóan felépítve, szkripttel és hangcsatornával). A név nem lehet a játék saját modelljének neve; a fájl útvonala relatív, ahogy a modok a fájljaikat megadják.

## 6d. Időjárások (1.20)

A játéknak nincs saját időjárása: a Quick race oldal és a hálózati lobbi Időjárás sora az **Eredeti** értéket (a
pálya saját időjárása) és a modok által regisztrált időjárásokat mutatja; ilyen mod nélkül nincs Időjárás sor. Az alábbi példa
egyet regisztrál.

```lua
function onLoad()
  rc.registerWeather{
    id = "drizzle",
    name = { en = "Drizzle", hu = "Szitálás" },
    rain = { drops = 300, fall = 6, carSplashes = 20, volume = -9, sound = "weather_rain" },
    sky = { keep = 0.5, dark = 0.85 },
    fog = { color = 0x8a9096, blend = 0.4, density = 0.003 },
    veil = { color = 0x2a313a, alpha = 30, byRain = true },
    overcast = true,
    grip = 0.92,
  }
end
```

A `rc.registerWeather{...}` (az `onLoad`-ból hívd) egy értéket ad a sorhoz az előtte regisztráltak után (a modok
sorrendjében, azon belül a hívásokéban); egy ismert azonosító lecseréli azt az időjárást. A sor értékét adja vissza.
Legfeljebb 15 időjárás lehet. Minden rész elhagyható; egy időjárásnak csak a megnevezett hatásai vannak:

| Kulcs | Jelentés |
|---|---|
| `id` | betűk, számok, `_ . -` (legfeljebb 31), nem `"default"`; a `rc.weather()` ezt adja vissza, és a hálózati verseny ezzel keresi meg a host időjárását |
| `name` | egy szöveg vagy egy nyelvi tábla (`en`, `hu`, `ru`, `pl`) |
| `rain` | a PS2-es eső: `drops` (nézetenként legfeljebb ennyi él, 1 .. 1400; 700), `fall` (m/s, 7,5), `full` (true: mindig teljes erővel; false: 60 másodperces hullámban erősödik és eláll), `carSplashes` (fröccsenés másodpercenként minden közeli autón teljes erőnél, 50), `volume` (az eső hangjának dB-je, -5), `sound` (a hang: bármely bekapcsolt mod `sounds/<sound>.wav/.ogg/.mp3/.au` fájlja; ha nincs: egy generált) |
| `lightning` | `min`, `max` (másodperc két villám között, 5 .. 14), `thunder` = egy hangnév vagy legfeljebb 4 (egy véletlenszerűen; ha egyik sincs meg: generált dörgés). Hálózati versenyen a host villámai jutnak el a kliensekhez |
| `textureSuffix` | egy textúra helyett a `"<textúra><utótag>"` kerül elő, ahol egy modnak van ilyen (`"_rain"`: a PS2 pályák esős egei) |
| `sky` | a pálya ég- és felhőképei betöltéskor szürkébbek lesznek: `keep` (a megmaradó szín, 0 .. 1), `dark` (a fényesség) |
| `fog` | `color` (0xRRGGBB vagy `{r, g, b}`), `blend` (a pálya ködszíne ennyivel közelít hozzá, 0 .. 1), `density` (a pályáéhoz adódik) |
| `veil` | egy szín a kép fölött: `color`, `alpha` (0 .. 255), `byRain` (sötétebb, ahogy az eső erősödik) |
| `overcast` | true: nincs napkorong és napfény-csillogás, lágy, borult árnyékok |
| `grip` | a gumik tapadási szorzója (`[Weather] WeatherGrip=1` mellett) |
| `hideNpcs` | true: nincsenek emberek és állatok a pályán (`[Weather] WeatherNpcs=0` mellett); a közúti autók járnak. Vagy legfeljebb 8 osztály- vagy modellnév listája, pl. `{ "Man", "Woman", "Crab" }`: csak ezek maradnak el (API 1.28) |
| `lamps` | az autók fény-, hátsó és tetőlámpái, lámpaüvegei és világító textúrái égnek (a közúti autóké is): `moon` (true: az éjszaka holdja és csillagai a nap helyett), `light` = `{r, g, b}` a felületek megmaradó saját fénye (0 .. 1; az éjszaka 0,30 0,34 0,47, a vihar 0,80 0,82 0,88) |
| `snow` | hóesés és fehér takaró a pálya felfelé néző felületein (és a növényein): `flakes` (nézetenként, 0 .. 4000; 2400), `cover` (az elején, 0 .. 1), `coverMax` és `coverTime` (ennyi másodperc alatt nő coverMax-ig), `grip` (havon, WeatherGrip mellett), `spin` (m/s, ami alatt elinduláskor kipörög a kerék; szárazon 4), `tracks` (true: minden felület megtartja mind a négy kerék nyomát), `dust` (egy szín vagy true: a kerekek ilyen port vernek fel minden felületen) |
| `ice` | a pálya vize befagy: sík, halvány, nincs hullám és vízhang, és elbírja az autókat: `grip` (jégen, mindig; 0,25), `spin` (16) |

A verseny időjárása a Quick race oldalon választott (hálózati versenyen a hosté); a `rc.weather()` a sor értékét
és az azonosítót adja vissza. Hálózati versenyen minden játékosnak kell egy mod, amely regisztrálja a host
időjárásának azonosítóját; az a kliens, akinek nincs ilyen, az Eredeti időjárásban versenyez.

## 6e. 3D menü és hot reload (1.27)

(1.27) A régebbi exe-kben ezek a hívások nincsenek meg: használat előtt ellenőrizd: `rc.menu3d ~= nil`. A 3D menü
alapból ki van kapcsolva: a `RcCarsRe.ini [Modern] Menu3d` nem kerül be az ini-be, és nélküle mindig az eredeti menük
látszanak, bármit kér egy mod. Aki a jeleneteket szeretné, kézzel írja be a `[Modern]` alá: `Menu3d=1` (`Menu3d=0` vagy
nincs kulcs: ki).

Egy mod 3D jelenetet tehet a menük mögé. A 2D menük változatlanok (vezérlők, bevitel, hangok); csak a hátterük
változik, amíg a jelenet látszik. Egyszerre egy jelenet látszik: az utolsó `rc.menu3d` hívás nyer (a naplóba
figyelmeztetés kerül, ha egy másik modét váltja).

```lua
rc.menu3d{
  level = "Beach_1",              -- a level of the game's database by its model name, or a .sb file of the mod
  props = true,                   -- the level's static props too (default true)
  far = 800,                      -- the far plane in metres (default 1500)
  sky = {color = 0x5a82b4, texture = "m3d_sky"},  -- clear colour; a picture stretched behind the scene
  fog = {color = 0xb4c3d2, near = 60, far = 400},
  car = {pos = {x, y, z}, yaw = 0, spin = 30, scale = 1, screens = {"garage", "quickrace"}, hidePreview = true},
  models = {
    {id = "buggy", model = "Car2", paint = 1, path = {{x, y, z}, ...}, speed = 3},     -- drives a closed loop
    {model = "MyStatue", file = "scenes\\props.sb", pos = {x, y, z}, rot = {0, 90, 0}, scale = 1, anim = "idle"},
  },
  lights = {{pos = {x, y, z}, color = 0xffb060, intensity = 2, range = 3, dir = {x, y, z}, cone = 60}},
  cameras = {
    main = {pos = {x, y, z}, target = {x, y, z}, fov = 50},
    quickrace = {pos = ..., target = ..., fov = 40, via = {x, y, z}},
    garage = {...}, default = {...},
  },
  move = {time = 1.4, ease = "smooth"},     -- "smooth" | "linear" | "in" | "out"
  ui = {background = 0, frame = 0, beams = false},
  menu = {pages = {                         -- the main menu's own pages (optional)
    main = {items = {{text = {en = "Singleplayer", hu = "Egyjátékos"}, page = "single"},
                     {text = "Exit", action = "exit"}}},
    single = {title = "Singleplayer", items = {{text = "Quick race", action = "quickrace"},
                                               {text = "Tutorial", fn = function() startMyTutorial() end},
                                               {text = "Back", action = "back"}}},
  }},
}
```

| Mező | Jelentés |
|---|---|
| `level` | a háttér: a játék adatbázisának egy pályája modellnév szerint (`"Beach_1"`, `"Country_3"`, ...) vagy a mod egy pályafájlja (`.sb`-re végződő relatív út, az első induló modellje). A statikus környezete rajzolódik ki; a verseny vize, napfénytörése, emberei és állatai nem. Elhagyható |
| `props` | a pálya elhelyezett, statikus modellű tárgyai is (fák, kunyhók, sziklák); élőlények és autók nélkül |
| `sky` | `color` = 0xRRGGBB törlőszín; `texture` = kép neve: a mod `Textures\<név>.png / .dds / .csi` fájlja vagy a játék textúrája |
| `fog` | `color`, `near`, `far` méterben (lineáris köd) |
| `car` | a játékos autója forgótányéron: amit a képernyő előnézete mutat (a garázs és a Quick race választása, ahogy változik), máskor a választott autó. `yaw` fok, `spin` fok/s, `screens` = csak ezeken a képernyőkön (nil: mindegyiken), `hidePreview` = a képernyők saját előnézete nem rajzolódik |
| `models` | prototípusok név szerint (`Car1` .. `Car3` a játék autókinézetével, `paint` 0 .. 3; az adatbázis bármely MODL-je; `file`-lal a mod saját `.sb`-jének MODL-je). `pos`, `rot` = {pitch, yaw, roll} fok (vagy `yaw`), `scale`, `anim` = a modell egy szekvenciája név vagy szám (1 ..) szerint, `animSpeed`, `visible`, `path` = zárt pontsor, amit a modell körbejár (állva, menetirányba nézve) `speed` m/s-mal, `id` = a neve az `rc.menu3dModel`-hez. `screens` = csak ezeken a képernyőkön / oldalakon látszik (nil: mindegyiken). Legfeljebb 64 |
| `lights` | legfeljebb 16 pontfény (vagy spot `dir`-rel és `cone`-nal, a teljes szög fokban), mint az `rc.addLight`: szín x `intensity` (0 .. 16) a helyén, `range` méterig halványul |
| `cameras` | képernyőnként egy kamera az `onMenu` nevei szerint (`main`, `quickrace`, `garage`, `options`, `multiplayer`, `players`, `credits`, `ghost`, `championship`, `mods`, ...) és a `menu` oldalai szerint (a főmenüben az oldal neve; `exit`, amíg a kilépési kérdés látszik); `default` a többinek. `fov` = függőleges látószög fokban (alap 60); `via` = pont, amely felé a szem útja hajlik (másodfokú görbe). `clip = "<név>"`: Blenderből exportált kameraklip pos / target / fov helyett, ha a kameraklip-modul jelen van (addig a kamera saját pos / target / fov értéke érvényes, és figyelmeztetés kerül a naplóba). `clip = RCB.anim.cams["<név>"]`, az RcCarsRe-Blender kiegészítő klipformátumú táblája (`fps`, `keys = {{x, y, z, tx, ty, tz, fov, roll}, ...}`) a kulcsait kameraként játssza le, a kamera `mode = "loop"` (alap) / `"once"` / `"pingpong"` és `speed` mezőjével; a kamera úgy siklik a klipre, mint bármely kamerára (a klipek roll értéke és az autóhoz kötött klipek a menükben nem számítanak; összesen legfeljebb 8192 kulcs) |
| `move` | a kamera mozgása képernyőváltáskor: `time` mp (0 .. 10, alap 1.2), `ease` |
| `menu` | a főmenü saját oldalai: `pages = {<név> = {title =, items = {...}}}`, az első oldal a `main`. Egy oldal bejegyzései (legfeljebb 8) a főmenü nyolc gombjának helyére kerülnek, a játék saját gombjaiként (egér, billentyűk, kontroller ugyanúgy); a fejléc az oldal `title`-jét mutatja (nélküle a játék "Main menu" feliratát). Egy bejegyzés: `text` (szöveg vagy nyelvi tábla) és ezek egyike: `page = "<név>"` (az az oldal: a gombok kicsúsznak, a következő oldaléi becsúsznak, a kamera az oldal kamerájához megy), `fn = function` (a mod saját függvénye, pl. oktatás indítása), `action = "<név>"`: a játék saját gombjainak műveletei, így a mögöttük lévő képernyők az eredetiek: `quickrace`, `championship`, `ghost`, `players`, `multiplayer`, `options`, `mods`, `credits`, `exit` (a játék kilépési kérdése), `garage` (mint a Quick race Garage gombja), `modsettings` (a jelenet modjának beállításoldala, ha van `rc.options`-a), `host`, `join`, `twoplayers` (a Multiplayer képernyő, majd annak gombja), `options.video`, `options.advanced`, `options.sound`, `options.controls`, `options.input`, `options.cockpit`, `options.chat`, `options.visual` (az Options képernyő, majd annak füle), `back`. Egy bejegyzés szürke, ha a játék saját gombja az lenne (Quick race és garázs játékos nélkül, a hálózatiak `NET_Init=0`-val). A kis Exit gomb és az Esc egy oldalt visszalép (ott "Main menu" a felirata); az első oldalon a játék Exit gombja. `shots = true` megtartja a főmenü pályaképeit és autó-előnézetét (alap: rejtve) |
| `ui` | a menük háttérképei, amíg a jelenet látszik: `background` = a vezérlők alatti képek (alfa 0 .. 1, alap 0: nincs), `frame` = ugyanezek fölöttük (alap 1), `beams` = a mozgó fénynyalábok (alap false) |

További hívások (csak a jelenet saját modjának):

| Hívás | Jelentés |
|---|---|
| `rc.menu3d(false)` | a mod jelenete ki |
| `rc.menu3dCamera(képernyő | {pos, target, fov, via}, time)` | a kamera most odamegy (`time` nil: a jelenet ideje); a képernyőváltásig ott marad |
| `rc.menu3dModel(id | index, {pos, rot, yaw, scale, visible, anim, animSpeed, speed})` | egy elhelyezett modell módosítása |
| `rc.menu3dLight(index, {pos, color, intensity, range, dir, cone} | nil)` | fény beállítása (az utolsó utáni index újat ad) vagy törlése |
| `rc.menu3dInfo()` | `{active, showing, owner, screen, page, camera = {pos, target, fov, moving}, models, lights, race, lobby}` |

Események: `onMenu3dFrame(dt)` - minden képkockában, amíg jelenet látszik (minden modnak, amelyiknek van);
`onReload()` - lásd lent a hot reloadot.

A jelenet az `rc.menu3d` utáni első menü-képkockán töltődik be (egy pálya pár pillanat), verseny előtt
felszabadul, és a menük visszatértével újra betöltődik. Példák: `docs\modding\examples\menu3d_minimal` (két oldal) és az extension mod `scripts\lib\menu3d.lua` fájlja (oldalak: Singleplayer, Multiplayer, Tutorial, Mods, Settings, Exit; kikapcsolható a beállításoldalán, Mods > Extension settings, alapértéke a `config.ini` `[Menu3D] Menu3D`).

A `level` úgy töltődik be, ahogy egy verseny tölti (a verseny saját betöltési lépései és textúrái), és a verseny
nézetrajzolója rajzolja: mozog a vize (hullámok, hab, partcsíkok, patakok, vízesés-pára, a tenger hangja), megvan
a pálya köde, napfénye, részlet-rétegei és a fröccsenések. A jelenet `fog = {...}` beállítása felülírja a pálya
ködét; nélküle a pálya sajátja él. A pálya játékobjektumai (emberek, állatok, autók az úton) a menüben nem jönnek
létre.

### Háttérverseny (`race = {...}`)

`rc.menu3d{..., race = {track = 0, source = "demo", cars = 5, screens = {"main"}, shot = 6, blend = 1,
shots = {"chase", "tv", "heli", "front", "tv"}, clips = {...}, engines = false, volume = -12}}`: a megadott
képernyők / oldalak mögött (alapból `main`) autók versenyeznek a jelenet pályáján, és egy rendező-kamera követi őket.
Az autók az eredeti játékéi: `source = "demo"` - a demóverseny (`AIRace<track + 1>` `Demo1 .. 5`; felvéve a 0 Beach_1,
1 Country_3 és 8 Country_4 pályára, 228 s, utána újrakezdődik), `"ai"` - a pálya AI versenyzői (`AI1 .. 5` és a felvett
köreik). A felvételüket játsszák vissza: nincs fizika, versenylogika, HUD, eredmény, rekord vagy mentés, és semmi nem
számít lejátszott versenynek. A jelenet `level`-je ugyanannak a pályának kell legyen. Snittek: `chase` (az autó mögött,
az útján), `tv` (pályaszéli, az autó előtte lévő útján), `heli` (felülről), `front` (előtte, hátranéz), `side`, `clip`
(a `clips` következője: RcCarsRe-Blender kameraklip, a `car = true` klip az autót követi); mindegyik `shot`
másodpercig tart, többnyire a vezetőn, néha a másodikon és a harmadikon; közeli snittre `blend` mp alatt átsiklik,
távolira rövid elsötétítésben vág (a verseny és egy oldal között is). A többi oldal a saját kameráját tartja; a verseny
mögöttük rejtve megy tovább. `engines = true`: hallani az autók motorját (a játék `carAI_motor` hangja), `volume` dB-lel
halkabban; alapból ki, mint az eredeti demóversenyben. `rc.menu3dInfo().race` = `{cars, following, shot, shown}`.
Átmeneti: a kerekek nem forognak, ezeknek az autóknak nincs pora, nyoma, árnyéka.

### A játékosok autói a lobbiban (`lobby = {...}`)

`rc.menu3d{..., lobby = {pos = {x, y, z}, yaw = 0, carYaw = 0, spacing = 1, scale = 1, screens = {"lobby"},
labels = true, labelHeight = 0.35}}`: a hálózati lobbiban (`screens`, alapból `lobby`) a session minden játékosa egy
sorban áll: ennek a gépnek a játékosa a `pos` helyen, a többiek mellette (felváltva jobbra és balra, `spacing`
méterenként, a sor `yaw` fok irányában; `carYaw` az autók iránya). Minden autó az, amit az a játékos a lobbi Car setup
oldalán választott (autó, hozzáadott autó / karosszéria, fényezés vagy regisztrált skin; a lobbi által már küldött
adat, ahogy a verseny is használja): a játékos váltásakor azonnal változik, és belépő / kilépő játékos egy helyet
betölt / kiürít. Ha egy hozzáadott autó ezen a gépen nincs meg, a helyén az a játékbeli autó áll, amiként vezet.
Minden autó felett (`labelHeight` méterrel feljebb): a játékos neve (a hostnál `[HOST] ` előtaggal) a chat
színében, és közvetlenül alatta a kész állapota (zöld READY, piros NOT READY), élőben. 3D menü nélkül a
lobbi az eredeti. A kamera a jelenet `lobby` kamerája (`cameras = {lobby = {...}}`). `rc.menu3dInfo().lobby` =
`{cars, shown}`.

### Hot reload

`RcCarsRe.ini [Mods] HotReload`: `auto` (alap: csak `-dev`-vel), `1` mindig, `0` soha. Futás közben minden
betöltött mod figyelve van; minden újratöltés naplózva (`Hot reload: ...`, `Lua [<mod>]: ...`):

| Mi változott | Mi történik |
|---|---|
| egy mappa-mod szkriptjei (`*.lua`, `*.json`, pl. `carparts.json`, a szkriptek `*.ini` / `*.txt` fájljai) | a mod szkriptjei újratöltődnek. Ha van `onReload()` függvény, az állapot megmarad: a mod regisztrációi törlődnek (módok, autók, menüpontok, pályák, időjárások, hangok, HUD-képek, opciók, a menü-jelenet), a belépő szkriptek ugyanabban az állapotban újra lefutnak (a globálisok maradnak: `x = x or {}`), és `onLoad()` helyett `onReload()` hívódik - abból hívd a beállítást. `onReload` nélkül új állapot készül (`onLoad`) |
| egy textúra képe (`png`, `dds`, `csi`, ...) helyben változott | a textúra azonnal újraolvasódik és felkerül a hardverre (menüben és versenyen is); a szkriptek HUD-képei a következő használatkor |
| jelenetfájl (`.sb`) | a menü-jelenet újratöltődik; egy verseny pályafájlja a következő versenyindításkor olvasódik |
| minden más (hangok, zene, beállítások, adatok, betűk), új vagy törölt fájl, archívum (`.zip`) | a Mods képernyő élő újratöltése (mint az Apply): menüben azonnal; verseny alatt a menük megjelenéséig vár |

## 6f. A Blender bővítmény fényei és tárgyhelyzetei (1.26)

(1.26) A régebbi exe-kben sem az `rc.addLight`, sem az `rc.objectPose` nincs meg (használat előtt:
`if rc.addLight then`). Ha egy mod sem hívja őket, a játékban
semmi sem változik. Az RcCarsRe-Blender bővítmény megírja őket (`scripts\track_<pálya>.lua`, `scripts\anim_<pálya>.lua`).

| Hívás | Mit csinál |
|---|---|
| `rc.addLight{level =, pos = {x, y, z}, color = 0xRRGGBB, intensity =, range =, dir = {x, y, z}, cone =}` | egy pálya (a fájlneve `.sb` nélkül) fénye, amely mindig világít, amikor az a pálya fut: pontfény, vagy `dir`-rel `cone` fokos (teljes szög, 1 .. 179) spotfény. A `color` x `intensity` (0 .. 16, alapból 1) a hozzáadott fény a helyén, `range` méterre (0.1 .. 200, alapból 5) fogy el. Nappal a pálya saját fényére, éjjel (Night) az éjszakaira adódik; nem vibrál, nem vet árnyékot. A szkript betöltésekor hívd; ugyanarra a helyre újra hívva lecseréli. Az összes modnak együtt legfeljebb 64 fénye lehet. `true`, ha megtartotta |
| `rc.objectPose(név, mátrix)` | egy pályaobjektum (példány a neve alapján, mint az `rc.object`-nél) elhelyezése egy 16 számból álló 4 x 4-es mátrixszal, a játék sor-formájában (x tengely, y tengely, z tengely, hely, mindegyik után 0, 0, 0, 1). Animáláshoz minden képkockában hívd (a bővítmény lejátszója ezt teszi). Saját fizikájú tárgyat a fizika újra elmozdíthat. `true`, ha a futamban van ilyen objektum |

## 7. A homokozó korlátai

- Elérhető: a Lua alapfüggvényei, a `table`, `string`, `math`, `utf8`, `coroutine`, valamint az `os.clock`,
  `os.time`, `os.date`.
- Nem elérhető: `io`, az `os` többi része, `require`, `dofile`, `loadfile`, `debug`, `package`, `string.dump`.
- A `load` csak szöveges darabot fogad (szöveget; bináris darabot nem).
- A `collectgarbage` csak a `"count"` paramétert fogadja.
- Memória: modonként 64 MB.
- Idő: eseményhívásonként `LuaBudget` Lua utasítás. Az egy könyvtári híváson belüli hosszú munkát (például egy
  hatalmas `string.rep` vagy egy bonyolult minta) az utasításszámlálás nem méri; maradjanak egyszerűek a szkriptek.
- A szkriptek soha nem írnak játékfájlt, modfájlt vagy játékosmentést; csak a mod beállítás- és statisztikafájlja íródik.
  Az `rc.disableSelf` a modot az `RcCarsRe.ini` `ModsDisabled` listájához adja.

## 8. Hibakezelés

- Egy betöltési hiba, futási hiba vagy túllépett keret csak azt a hívást szakítja meg. A játék megy tovább.
- Minden hiba bekerül a `game_dbg.log` fájlba `Lua [mod] mi: fájl:sor: üzenet` alakban (veremkiírással).
- 5 hiba után a mod szkriptjei kikapcsolnak („mod scripts disabled after repeated errors”). Javítsd a szkriptet,
  majd nyomd meg az Alkalmaz gombot a Modok képernyőn (vagy fejlesztői módban mentsd a fájlt, lásd lent).
- Ha egy hívás a keret több mint 80 %-át használta, egyszer figyelmeztetés jön.

## 9. Fejlesztői mód (`RcCarsRe.exe -dev`)

- A hibák és figyelmeztetések a konzolablakban látszanak: a hibasorok pirosak, a figyelmeztetések sárgák (Lua és a
  játék egyaránt); a hibák a játékon belüli piros sávban is megjelennek.
- A `lua` konzolparancs felsorolja a szkriptes modokat; a `lua <kód>` az utoljára betöltött mod állapotában futtat,
  a `lua <mod> <kód>` az adott modéban, és kiírja az eredményeket (kifejezés is működik, például
  `lua rc.race().state`).
- Gyors újratöltés: a mappás modok `.lua` fájljait a játék másodpercenként ellenőrzi; ha egy megváltozik, az adott
  mod szkriptjei újratöltődnek (zip modoknál: Alkalmaz). Az újratöltés minden kamera-, időjárás- és
  fénysáv-felülírást is megszüntet.

## 10. Példák

A `docs/modding/examples/` négy teljes modot tartalmaz. Másolj egy mappát a `RcCarsRe.exe` melletti `mods\` mappába:

- `laptime_hud`: az 1. játékos versenyideje (ugyanaz, mint a HUD órája), aktuális, előző és legjobb köride egy
  dobozban, a játék időformátumában; opciók: legjobb kör, méret, sarok.
- `checkpoint_sound`: az 1. játékos minden ellenőrzőpontjánál lejátssza a mod saját `sounds\ding.wav` hangját, és
  felvillantja a sorszámát.
- `drift_air`: amikor az 1. játékos autója egy ugrás után landol, kiírja a levegőben töltött időt, röviden rezeg és
  felvillantja a fénysávot, valamint `rc.stats`-szal megőrzi pályánként a legjobb repülési időt és az ugrások számát.
- `photo_mode`: fotómód (P vagy a kontroller Back / Share / Create gombja): a verseny megáll, a HUD eltűnik, szabad kamera, F12 / A a fotó, az rc.stats számolja őket (API 1.2).
- `zombies`: játékmód (API 1.4): fogócska / fertőzés a gépi autók ellen, lásd "Játékmódok".
- `zz_optstest`: a Beállítások oldal próbája: 25 opció (csúszkák, kapcsolók, választók) egy képernyőnél
  hosszabb oldalon (görgetősáv, egérgörgő, PgUp / PgDn); minden változást naplóz (`onOptionChanged`), az
  értékeket `rc.setting`-gel olvassa. Kiindulópont egy mod saját beállításaihoz.
- `zz_pagetest`: a menüoldalak próbája (API 1.30): egy 100 soros lista, egy választó, egy csúszka, egy második oldal és
  egy kérdés; a főmenüből vagy a bajnokság képernyőjéről nyílik, és minden változást naplóz.
- `custom_track`: Blenderben készült saját pálya (sík terep, ellenőrzőpontok, rajt, gépi ellenfél, HDRI égbolt) és
  az útmutató a készítéséhez az RC Cars Track Editor addonnal; a README-je leírja, hogyan kell elkészíteni.

Egy minimális szkript:

```lua
function onLap(car, lap, t)
  local p = rc.player(1)
  if p and p.index == car then rc.log("lap " .. lap .. ": " .. rc.formatTime(t)) end
end

function onLand(car, air)
  local p = rc.player(1)
  if p and p.index == car and air > 0.5 then
    rc.rumble(0.6, 0.2)
    rc.stats.add("jumps")
  end
end

function onFrame(dt)
  if rc.race().state == "racing" then
    rc.hudText(400, 20, "Hello from Lua", 0xffffff40, 1, "center")
  end
end
```

## 11. Hibaelhárítás

| Probléma | Ellenőrizd |
|---|---|
| Semmi sem történik | `LuaScripts=1` és `Mods=1` a `RcCarsRe.ini` fájlban; a mod be van kapcsolva a Modok képernyőn; a fájl a mod gyökerében vagy a `scripts\` mappában van; a `game_dbg.log` tartalmazza: `Lua [mod]: ... loaded` |
| „mod scripts disabled after repeated errors” | olvasd el az első `Lua [mod]` hibasorokat a `game_dbg.log` fájlban, javítsd a szkriptet, nyomd meg az Alkalmaz gombot |
| „instruction budget exceeded” | az esemény egyszerre túl sokat dolgozott; oszd el több képkockára, vagy emeld a `LuaBudget` értékét |
| Nem látszik a HUD elem | a HUD hívások csak egy képkockáig élnek: az `onFrame`-ből hívd őket; nézd meg a szín alfa bájtját (`0xFF......` átlátszatlan) |
| „texture ... not found” / „sound ... not found” (sárga) | a fájl neve és mappája a modban; PNG, DDS vagy CSI kép; WAV, OGG, MP3 vagy AU hang |
| A szövegben `?` jelenik meg | UTF-8 kódolással írd a szkriptet; a játék betűtípusa csak a nyelve kódlapjának karaktereit ismeri |
| Az 1. kör ideje kisebb a HUD órájánál | mint a játékban, a köridők a rajt-cél vonaltól számítanak; a versenyidő az `rc.race().time` |
| Nem változik a kamera | csak versenyben, csak az 1. játékos nézetén, VR-ben nem |
| Nincs rezgés / fénysáv | csatlakoztatott kontroller kell; `Rumble`, `LightBar`, `AdaptiveTriggers` a `RcCarsRe.ini` fájlban; a rezgés és a ravaszok csak versenyzés közben hatnak |
| Hibák a -dev konzolon | a hibasorok pirosak, a figyelmeztetések sárgák; ugyanezek a sorok a `game_dbg.log` fájlban is ott vannak |
