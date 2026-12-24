# Předání Rockeru 2 · nahrávání a odposlech

## 1. Hotovo

Nad [PR č. 31](https://github.com/JendaNDT/Rocker-2/pull/31) navazuje oprava devíti chyb z kontroly aplikace. Přehled nového chování a zkoušek je ve [stavu](STAV.md#oprava-devíti-chyb-z-kontroly-aplikace), důvody v [rozhodnutích](ROZHODNUTI.md#oprava-devíti-chyb).

V sestavení 1.2.0 otevři vlevo **Vzhled** a vyber **Podle systému**, **Světlý** nebo **Tmavý**. Volba se ukládá pro celý počítačový účet a platí pro všechny skladby. Snímky stejného pokusu mají v balíku názvy začínající na 49 a 50. [Sestavení a snímky](https://github.com/JendaNDT/Rocker-2/actions/workflows/ci.yml?query=branch%3Avzhled-svetly-tmavy)

Při výběru pokusu Rocker potvrdí uložení až po zápisu na disk. Pokud selže zápis tempa, Metronom zůstane otevřený. Pokud se tempo uložilo a selhal až zápis voleb kliku, hláška to rozliší. Po odstranění příčiny stačí znovu stisknout stejné tlačítko. Sestavení 1.1.0 pro Mac vyžaduje macOS 26.0 nebo novější. [Opravy ukládání a ověření balíků](https://github.com/JendaNDT/Rocker-2/pull/25)

Samostatný Metronom zahraje při otevření z Nápadů i ze skladby s vypnutým klikem. Ve skladbě můžeš vodítko přepnout klávesou K také během záznamu. Automatická kontrola sleduje oba výstupy až po zvukové vzorky, čas jednotlivých úderů a čistý uložený záznam. V balíku sestavení najdeš srovnávací WAV s osmi údery při 112 BPM. [Návod k poslechu](../README.md#když-metronom-neslyšíš) · [Běhy a balíky opravy](https://github.com/JendaNDT/Rocker-2/actions/workflows/ci.yml?query=branch%3Akontrola-metronomu)

Ve skladbě přibyly akce pro poslech a opakování právě uloženého záběru, zachování místa při přepnutí režimu, vypnutí odposlechu během záznamu a volba náhradního vstupu u konkrétní stopy. Před změnou automatická zkouška zachytila všechny čtyři původní potíže. Výsledky běhů, snímky a balíky patří ke konkrétní revizi v PR. [PR č. 23](https://github.com/JendaNDT/Rocker-2/pull/23) · [Návod](../README.md#jak-si-poslechnout-poslední-pokus)

Redesign přidává boční lištu, stálý transport, ovládání stop, sbalitelný panel mixu, samostatný Metronom a nový Úvod, Ladičku i Zapojení. Automatická kontrola vykreslí obrazovky v 1280 × 720 i 1920 × 1080 při 150 %. [Plán](07_PLAN_REDESIGNU_1B.md) · [Sestavení redesignu](https://github.com/JendaNDT/Rocker-2/actions/workflows/ci.yml?query=branch%3Aredesign-1b)

Etapy E12 až E18 přidaly opravy knihovny nápadů, M4A na Macu, samostatné stopy, úpravy zvuku zpěvu a baskytary, vodicí rytmus, export pro telefon a nahrávání dokola. Závěrečný PR obsahuje výsledky a ověřená sestavení i snímky. [Závěrečné sestavení](https://github.com/JendaNDT/Rocker-2/pull/21)

## 2. Zbývá

Vyzkoušet skutečnou zvukovku, celou píseň, poslech exportu a znovuotevření skladby. Pokud máš Mac s Intelem, vyzkoušej na něm instalaci z nového balíku.

## 3. Ruční zkoušky

**Čeká na Jendu po vydání.** Nahraj stejný riff dvakrát, porovnej pokusy a přepni během poslechu na Stříhej. S přímým odposlechem na zvukovce zkus vypnout odposlech v Rockeru. Nakonec při krátkém záznamu odpoj zvukovku, ověř zachráněný úsek a přiřaď vstup zpět.

1. Stáhni sestavení 1.2.0 pro svůj počítač. Otevři Zapojení a vyber skutečnou zvukovku. Poslechni zkušební tón a zkus měřič kytary.
2. Změň složku skladeb a nahraj riff do Nápadů. Přehraj jej a založ z něj píseň. Otevři Metronom, vyzkoušej dva zvuky při různých hlasitostech a použij Rytmus ve skladbě.
3. V režimu Stříhej označ takty. Zkus je nahrát dokola pětkrát a vyber pokus pomocí Tab. Poznamenej, jak zní návrat na začátek smyčky.
4. Přidej bicí, podle potřeby baskytaru nebo zpěv. Zkus přehození předvoleb a dokonči celou píseň. V Míchej sbal pravý panel a porovnej šířku osy. Přehraj vývoz pro telefon a zkus vložit samostatné stopy do jiného studia.
5. Další den stejnou píseň otevři a zkontroluj návrat k posledním změnám. Uveď sestavu a případné rozdíly mezi Windows a Macem. [Základní návod](../README.md#co-vyzkoušet-po-vydání)
6. Nahraj na jednu stopu dvakrát stejné místo tlačítkem Nahrát. Má znít jen druhá nahrávka a ve Stříhej jdou přepnout obě. Pak nahraj kytaru přes skladbu s opakovaným refrénem a poslechni přechody mezi díly.
7. V Míchej zkus jezdec hlasitosti i s klávesou Shift. Přidej a smaž stopu a vrať ji přes Ctrl+Z.
8. Zvol v Rockeru **Podle systému**. Přepni vzhled ve Windows nebo macOS a sleduj změnu na otevřené skladbě. Pak vyber opačný vzhled přímo v Rockeru, zavři jej a znovu otevři. Zkontroluj také čitelnost tlačítka záznamu a přebuzení při běžném světle v místnosti.

## 4. Rozhodnutí

Obě schválené palety, jejich použití a výchozí volbu popisuje [rozhodnutí o vzhledu](ROZHODNUTI.md#světlý-a-tmavý-vzhled).

Po odpojení celého zařízení musí uživatel jeho vstup znovu přiřadit. JUCE zpřístupňuje název zvukovky a stejný název může patřit jinému přístroji. Samotné ticho na vstupu jeho přiřazení zachová. [Rozhodnutí o přiřazení a zkratkách](ROZHODNUTI.md#pokusy-a-prirazeni-vstupu)

Ruční zkoušky čekají na skutečnou sestavu. Smyčka přehrávání a nahrávání dokola mají vlastní ovládání. Nahrávání používá souvislý záznam a oddělené pokusy ve výběru. [Rozhodnutí E18](ROZHODNUTI.md#e18--nahrávání-dokola) · [Rozhodnutí k redesignu](ROZHODNUTI.md#redesign-1b)

## 5. Další relace

Po Jendově zkoušce zapiš výsledek ke konkrétnímu sestavení a přilož kroky reprodukce. Jenda může zvolit další rozsah podle nahrané písně.
