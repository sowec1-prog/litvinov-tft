# Litvínov, Sparta & Slavia TFT

Samostatný projekt pro barevný dotykový panel ILI9341 `320 × 240` na šířku a ESP32-S3 DevKitC-1 N16R8.

- `firmware/` — klient ESP32-S3, který vykresluje hokej Litvínova a fotbal Sparty nebo Slavie.
- `firmware/data/logos/` — 14 znaků ELH a 16 znaků Chance Ligy; sady jsou striktně oddělené podle sportu.
- `assets/` — zdrojové assety a náhledy.

Provozní data poskytuje veřejný server [`litvinov-server`](https://github.com/sowec1-prog/litvinov-server), nasazený na `https://litvinov-server.onrender.com`.
## Architektura

TFT je nezávislé na PC. Data čte pouze po HTTPS z veřejného serveru:

```text
https://litvinov-server.onrender.com/api/v1/sport/hockey
https://litvinov-server.onrender.com/api/v1/sport/football?team=SPA
https://litvinov-server.onrender.com/api/v1/sport/football?team=SKS
```

- Hokej: normalizovaná data pro Litvínov, včetně aktuálního pořadí a gólových událostí.
- Fotbal: veřejný server má dva profily: `SPA` (AC Sparta Praha) a `SKS` (SK Slavia Praha); každý vrací vlastní oficiální rozpis a pořadí z Chance Ligy.
- Veřejný server vrací cache okamžitě a data obnovuje na pozadí, aby ESP nečekalo na externí zdroje.

## Varianty firmware

Jeden společný zdroj má dva PlatformIO buildy. Hokej, Wi-Fi portál, OTA a zapojení jsou v obou shodné; mění se pouze fotbalový profil a API dotaz.

```bash
cd firmware
uvx --from platformio platformio run -e sparta
uvx --from platformio platformio run -e slavia
```

Pro nový druhý displej se nejdřív nahraje přes USB varianta `slavia`; potom lze používat OTA v domácí LAN.

## Vzdálené HTTPS OTA

Firmware po prvním připojení Wi-Fi a potom jednou za 24 hodin načte manifest z `litvinov-server`. Je-li pro jeho kanál novější verze, stáhne ji pouze přes HTTPS, porovná SHA-256 součet a teprve potom ji zapíše do OTA partition a restartuje se.

- Sparta používá kanál `sparta`; Slavia kanál `slavia`.
- Firmware je publikován jako verzovaný soubor v `releases/`; serverový manifest určuje konkrétní verzi, adresu a SHA-256.
- Router neotevírá žádný příchozí port. TFT pouze samo navazuje odchozí HTTPS spojení, takže může být v jiné domácnosti či zemi.
- První instalace této funkce zůstává přes USB nebo lokální ArduinoOTA. Poté lze nové verze nasazovat vzdáleně.

## Sparta: spořič hodin s dělníkem

Pouze profil `sparta` po pěti minutách bez dotyku nahradí běžnou obrazovku spořičem `HH:MM` se sedmisegmentovými číslicemi a dělníkem v logické velikosti `20 × 20 px`. Dělník chodí po spodní hraně, vyndá nepotřebný segment z číslice a odnese jej do bedýnky; nový segment si z bedýnky vezme, donese k číslici a namontuje. Mění pouze segmenty, které se při změně minuty opravdu změnily; ostatní zůstávají rozsvícené a mezi segmenty zůstává tmavá mezera. Ve verzi 1.3.29 má spořič také oblohu podle místního času a jemnou historickou cestu z kočičích hlav; neobsahuje počasí ani jiné nesouvisející scény.

Změna se týká pouze vykreslení tohoto spořiče. Dosavadní timeout, řízení jasu a Wi‑Fi, návrat dotykem i přednost živého/předzápasového režimu zůstávají zachované; profil `slavia` a hokejový režim se nemění.

### Sparta 1.3.34: slunce a měsíc nad číslicemi

Ve spořiči se slunce i měsíc pohybují pouze v pásu nad číslicemi `HH:MM`. Slunce jde zleva doprava od východu k západu; měsíční dráha zůstává symbolická, nikoli astronomická. Ostatní obrazovky a varianta Slavia se nemění. Vykreslení prošlo host testy; fyzický displej je potřeba ověřit po instalaci binárky.

Pro zjištění příčiny chyby HTTPS OTA je dostupný i diagnostický bootstrap `sparta-diagnostic-bootstrap` ve verzi `1.3.34`. Používá stejné hodiny a diagnostický kód jako `1.3.35`, ale z USB se nejprve nahraje jako verze `1.3.34`; běžící manifest zůstává na `1.3.35`, takže zařízení po startu zkusí OTA právě na tuto verzi a vypíše konkrétní fázi případného selhání. Bootstrap je diagnostický krok, nikoli potvrzená oprava příčiny. Sestavení: `uvx --from platformio platformio run -e sparta-diagnostic-bootstrap`.

### Sparta 1.3.35: diagnostika HTTPS OTA

Verze 1.3.35 zachovává spořič hodin z 1.3.34 beze změny. Při chybě vzdálené HTTPS OTA vypíše samostatný krok selhání: HTTP, délku odpovědi, zahájení zápisu, čtení streamu, zápis flash, počet bajtů, výpočet SHA-256 nebo finalizaci oddílu. Při nesouladu SHA-256 vypíše očekávaný i skutečný hash; při chybě flash před přerušením zaznamená kód a text chyby `Update`. Úspěšná instalace se stále potvrzuje až řádkem `sha256=verified` a restartem. Změna pouze zpřesňuje diagnostiku, neřeší předem neznámou příčinu.

### Sparta 1.3.28: omezení blikání

Spořič skládá výsledný obraz po pásech v RAM a na displej posílá pouze změněné oblasti bez předchozího mazání obrazovky. Vzhled a logika animace jsou zachované. Oba profily prošly sestavením; host test porovnal 7 412 snímků se starým rendererem bez rozdílu výsledných pixelů a bez mezilehlého zhasínání. Test a jeho omezení jsou v `tests/worker_clock_render/README.md`; fyzické vykreslování této verze dosud není ověřeno.

Veřejná binárka 1.3.28 neobsahuje soukromé Wi‑Fi ani OTA údaje. Používá síť uloženou v NVS; příchozí LAN ArduinoOTA zůstává vypnuté a HTTPS OTA aktivní.

### Sparta 1.3.29: obloha a historická cesta

Slunce se pohybuje zleva doprava mezi vypočteným východem a západem slunce pro dané datum a polohu. Měsíc se symbolicky pohybuje od západu k následujícímu východu; nejde o astronomický výpočet fáze ani skutečné dráhy Měsíce. Za soumraku se mění barva oblohy, v noci jsou vidět stálé hvězdy. Jemná dlažba zůstává pod dělníkem a hodinami.

- Poloha je pevně nastavena na přibližný střed Žatce (okres Louny), souřadnice `50.3274423, 13.545952`; místní čas používá `Europe/Prague` a zůstává synchronizovaný přes NTP.
- Server už neodhaduje polohu podle veřejné IP ani ji neposílá geolokační službě. Endpoint vrací statickou polohu Žatce a POSIX pravidlo pro časové pásmo.
- TFT ukládá do NVS poslední platné souřadnice a POSIX pravidlo; při výpadku serveru použije uložené údaje. Před prvním úspěšným načtením zůstane původní černé pozadí.
- Binárka 1.3.29 neobsahuje soukromé Wi‑Fi ani OTA údaje. Vyžaduje, aby Wi‑Fi už byla uložená v NVS; HTTPS OTA zůstává pull-only. Fyzický displej a skutečná poloha zařízení musí být ověřeny po aktualizaci.

## Wi-Fi a OTA

1. Pro lokální vývoj zkopíruj `firmware/include/config.h.example` jako `firmware/include/config.h`.
2. Pro budoucí buildy bez vložených Wi‑Fi údajů použij `firmware/include/config.h.release.example`; vyžaduje, aby síť již byla uložená v NVS. Aktualizace OTA NVS nemaže.
3. Sparta 1.3.27 byla na výslovný pokyn sestavena se současným SSID a heslem z místního ignorovaného `config.h`, aby zachovala automatické připojení. Protože je repozitář veřejný, lze tyto údaje z binárky získat; po aktualizaci je změň.
4. Sparta 1.3.27 používá placeholder `OTA_PASSWORD`, takže příchozí LAN ArduinoOTA nespouští; vzdálené HTTPS OTA zůstává aktivní. První OTA-capable firmware se nahrává přes USB.
5. Pokud se TFT dvě minuty nepřipojí k Wi-Fi, otevře vlastní hotspot `Litvinov-TFT-Setup`. Na displeji ukáže adresu `192.168.4.1`, kde lze uložit novou 2,4GHz Wi-Fi.

Nikdy nevystavuj OTA port do internetu a nikdy nepřipojuj 5V signál přímo na GPIO ESP32-S3.

## Ověřený hardware

- ESP32-S3 DevKitC-1 N16R8: 16 MB flash, 8 MB OPI PSRAM.
- ILI9341 + XPT2046: SPI `SCK=12`, `MOSI=11`, `MISO=13`; TFT `CS=10`, `DC=9`, `RST=14`, `BL=21`; dotyk `CS=8`, `IRQ=18`.
- TFT, dotyk, Wi-Fi konfigurační portál a OTA byly fyzicky ověřeny.

## Ověření

```bash
cd firmware
uvx --from platformio platformio run
```

Firmware používá samostatné barevné bitmapy týmů pro hokej a fotbal, loga soutěží MOL Cup / Chance Liga, český čas `Europe/Prague` a neblokující hokejovou gólovou animaci.

## RGB signalizace gólu

Vestavěná adresovatelná RGB LED `WS2812B` na `GPIO48` blikne čtyřikrát:

- **zeleně**, když dá gól Litvínov nebo klub zvolený firmwarem (`SPARTA` / `SLAVIA`),
- **červeně**, když gól dostane.

Hokej používá ověřenou gólovou událost z API. Fotbalová varianta reaguje na změnu skóre z veřejného API při živém zápase.
