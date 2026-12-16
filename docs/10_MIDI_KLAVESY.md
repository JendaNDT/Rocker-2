# MIDI klávesy

## První nahrávka

1. Připoj USB klávesy nebo MIDI rozhraní. Zvuk poslouchej ze zvukovky zvolené v Rockeru. MIDI přenáší pokyny ke hraní, samotný zvuk vytváří nástroj.
2. Otevři skladbu a klikni na **Přidat stopu → Klávesy (MIDI)**. Vpravo v **Hraj** vyber MIDI vstup, kanál a zvuk. **Automaticky** používá stejný port jako MIDI bicí. Máš-li modul a klávesy připojené zvlášť, vyber pro klávesy jejich vlastní vstup.
3. Zahraj akord. U názvu vstupu se zobrazí poslední tón. Zkontroluj **Odposlech**. Pokud klávesy současně hrají vlastním zvukem, stáhni jej nebo na nich vypni Local Control.
4. Nová stopa se sama připraví, pokud už není připravená jiná. Před stisknutím **R** zkontroluj, které stopy mají označení **Připraveno**. Všechny připravené klávesové stopy přijímají stejné zařízení. Pro různé party můžeš na jednotlivých stopách vybrat odlišné MIDI kanály.
5. Záznam zastav mezerníkem. **F5** přehraje pokus a **F6** nahraje další. K opravě úseku nebo nahrávání ve smyčce použij **Stříhej**. Hlasitost, panoramu, sólo a ztlumení najdeš v **Míchej**.

Rocker zachytí stisk, sílu i uvolnění kláves, pedál sustain (CC64), modulaci (CC1), Pitch Bend a další kanálové zprávy. Vestavěné nástroje mají 64 hlasů, rozsah ohýbání tónu ±2 půltóny a reagují také na hlasitost a výraz (CC7 a CC11). Zaseknutý tón zastavíš přes **Umlčet tóny**. Při ztrátě MIDI zařízení se běžící záznam zastaví.

## Změna zvuku

Vyber **Klavír**, **Elektrické piano**, **Varhany**, **Syntezátor**, **Smyčce**, **Basa** nebo **Pad**. Jde o syntetizované barvy bez externích knihoven. Zvuk můžeš změnit i po nahrání. Původní noty se zachovají.

Přes **Načíst VST3i** vyber nainstalovaný důvěryhodný nástroj ve formátu VST3. Podporovaný modul přijímá MIDI a nabízí mono nebo stereo výstup. Vyber dostupný parametr, změň hodnotu a stiskni **Použít nastavení VST3i**. Rocker nabízí obecné ovládání parametrů. Vlastní grafické okno výrobce neotevírá. Stav nástroje může mít až 2 MiB. Kompatibilita i zpoždění závisejí na modulu.

Po novém spuštění aplikace vyber stejný modul znovu přes **Vybrat VST3i**, tím povolíš jeho načtení a obnovíš uložený stav. Rocker z obsahu cizí skladby sám nespouští neznámé moduly. Balík skladby neobsahuje jejich instalátory ani zvukové knihovny. Pro přenos na počítač bez modulu předem vyexportuj i zvuk stopy.

## Piano Roll

Dvojklik na klip otevře noty. Můžeš také umístit ukazatel do klipu a kliknout vpravo na **Piano Roll**. Na volném místě založíš stejným tlačítkem nový klip až na čtyři takty. Funguje to i bez připojených kláves.

- Kliknutím do mřížky vložíš notu, tažením ji přemístíš a za pravý okraj změníš délku. S **Alt** posouváš bez přichycení. Sílu vybrané noty upravíš dole. Pravým tlačítkem nebo klávesou Delete ji smažeš.
- **Zarovnat noty** posune začátky not celého klipu na vybranou mřížku. Tlačítka **− půltón** a **+ půltón** transponují celý klip. **Nižší oktáva** a **Vyšší oktáva** mění viditelnou část klaviatury.
- **Poslechnout** přehrává zobrazenou stránku ve smyčce. **Zpět** vrací jednotlivé úpravy. **Uložit klip** zapíše novou verzi do skladby. Předchozí MIDI soubor zůstává zachovaný. U propojených dílů se úprava promítne do všech opakování. Pro samostatnou úpravu nejprve díl odděl.

## Soubory a export

**Importovat MIDI** vloží noty souboru .mid nebo .midi na ukazatel do volné části stopy. Při importu se jednotlivé party sloučí do jednoho klipu se zachováním MIDI kanálů a časů podle tempa souboru. Projekt si ponechá vlastní tempo. Zvuk volíš pro celou stopu.

**Klip do MIDI** uloží klip pod ukazatelem. **Stopa do MIDI** uloží uspořádání celé stopy včetně počátečního ticha a aktivních pokusů. Ukládej mimo složku skladby. MIDI soubory obsahují noty a ovládací zprávy. Pro poslech bez Rockeru použij v **Míchej** běžný export WAV nebo MP3, pokud je v systému dostupný kodér.

## Kontrola na skutečné sestavě

- Zahraj současně několik kláves různou silou, drž pedál i po uvolnění kláves a pak ho pusť. Zkontroluj dozvuk, modulaci a Pitch Bend v odposlechu i v uloženém pokusu.
- Zkus nahrávání přes dva samostatné MIDI vstupy, znovupřipojení zařízení, tři průchody smyčkou a výběr prostředního pokusu.
- Vyzkoušej nástroj VST3i, změň parametr, ulož skladbu a po novém spuštění potvrď modul. Poslech porovnej s exportovaným WAV. Pro kontrolu odezvy vyzkoušej velikosti vyrovnávací paměti 128 a 256 vzorků.
