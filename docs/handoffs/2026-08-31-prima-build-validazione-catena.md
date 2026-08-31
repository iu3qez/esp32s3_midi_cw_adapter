---
artifact_contract: "ce-handoff/v1"
created_at: "2026-08-31T19:10:01Z"
title: "Prima build del trasduttore paddle -> USB MIDI su macchina con ESP-IDF"
summary: "Firmware scritto per intero ma mai compilato; l'errore AUDIO_SUBCLASS_CONTROL e' stato diagnosticato e la correzione applicata alla cieca, resta da verificare con una build vera."
keywords: ["esp32s3", "esp-idf", "tinyusb", "usb-midi", "build", "paddle", "cw", "validazione"]
cwd: "/home/sf/src/esp32s3_midi_cw_adapter"
resume_focus: "Compilare, flashare e validare la catena paddle -> MIDI -> host su Mac con ESP-IDF v6"
repository: "github.com/iu3qez/esp32s3_midi_cw_adapter"
repo_root_sha: "f0ea732ebe708d34c7f50b321936651939b09120"
branch: "main"
head: "cbd75c0c9f2354d525810b2c69d3728334fdc2db"
---

# Prima build del trasduttore paddle → USB MIDI

## Obiettivo

Validare che la catena **paddle → USB MIDI → host** regga, per decidere se vale
la pena investire nel progetto. Non è un prodotto: è uno spike di verifica.

L'utente ha ristretto lo scope esplicitamente, con queste parole:

> «un keyer iambico non è lo scopo, almeno iniziale. é solamente inviare gli
> eventi di pressione, come fosse la pressione di un tasto di un pianoforte»

e più avanti, chiudendo anche il sidetone:

> «Non possiamo emettere sidetone perchè non abbiamo un keyer»
> «dobbiamo validare la catena per verificare se vale la pena investire»

Quindi: chiusura contatto = Note On, apertura = Note Off. Nient'altro a bordo —
nessun keyer, nessun timing di elementi, nessuna semantica Morse, nessun sidetone.

## Stato: cosa esiste e a che maturità

| Pezzo | Stato |
|---|---|
| `main/main.c` (483 righe) | Scritto per intero, **mai compilato** |
| `sdkconfig.defaults` | Scritto, con la correzione MIDI **non verificata** |
| `main/CMakeLists.txt` | Scritto, con `REQUIRES` **non verificati** |
| `main/idf_component.yml` | `esp_tinyusb` ancora a `"*"`, da pinnare dopo la prima build |
| Cablaggio hardware | **Mai provato** — nessun paddle collegato in questa sessione |
| LED WS2812 | Codice scritto, **mai visto accendersi** |

**Niente in questo repo è mai stato eseguito su hardware.** Ogni affermazione sul
comportamento è ragionata, non osservata.

## Il blocco: la build, e cosa ne so

L'utente ha provato a compilare e ha riportato:

```
error: 'AUDIO_SUBCLASS_CONTROL' undeclared here
```

L'utente ipotizzava «manca sicuramente una riga in cmake». **L'ipotesi era
vicina ma il file sbagliato**: la riga mancante è di Kconfig, non di CMake.

Diagnosi (mia, non verificata da una build):
USB-MIDI è formalmente una sottoclasse di USB Audio, quindi `TUD_MIDI_DESCRIPTOR`
dipende dalle costanti in `class/audio/audio.h` di TinyUSB. Quelle costanti
esistono solo se la classe MIDI è compilata. In `esp_tinyusb` il MIDI si abilita
con un **contatore** il cui default è 0 — non con un flag `_ENABLED` come CDC.

Correzione applicata in `sdkconfig.defaults`:

```
CONFIG_TINYUSB_MIDI_COUNT=1
```

Due riscontri indipendenti a supporto:

- l'`sdkconfig.defaults` dell'esempio ufficiale ESP-IDF `peripherals/usb/device/tusb_midi`
  contiene **esattamente e solo** quella riga;
- `RemoteCWKeyer-esp32`, che usa CDC e non MIDI, ha nella config risolta
  `CONFIG_TINYUSB_MIDI_COUNT=0` accanto a `CONFIG_TINYUSB_CDC_ENABLED=y` —
  conferma che i due meccanismi sono diversi.

**Tranello operativo:** `sdkconfig.defaults` viene letto **solo quando `sdkconfig`
non esiste**. Avendo già girato una build, il file `sdkconfig` esiste e la riga
nuova verrebbe ignorata. Serve `idf.py fullclean`, o cancellare `sdkconfig`.

Seconda correzione applicata alla cieca, indipendente dalla prima e anch'essa non
verificata: `esp_driver_rmt` aggiunto ai `REQUIRES` in `main/CMakeLists.txt`,
perché `RMT_CLK_SRC_DEFAULT` (usato dal codice LED) arriva da lì e in IDF v6
l'umbrella `driver` non tira più le dipendenze transitivamente.

## Primo passo di là

```sh
idf.py fullclean
idf.py set-target esp32s3
idf.py build
```

Se compila, entrambe le correzioni erano giuste. Se no, l'errore vero è
l'informazione che manca a tutto questo handoff.

Sospetti residui, in ordine di probabilità:

1. `espressif/esp_tinyusb` è a `"*"`: il codice usa `TINYUSB_DEFAULT_CONFIG()` e
   `tinyusb_default_config.h`, presenti solo nelle revisioni recenti. Se risolve
   a una versione vecchia, fallisce lì. Pinnare dopo la prima build riuscita.
2. `led_strip_new_rmt_device()` potrebbe volere `#include "led_strip_rmt.h"`
   esplicito se `led_strip.h` non lo tira dentro nella 3.0.3.
3. `LED_STRIP_COLOR_COMPONENT_FMT_GRB` esiste nella v3; nelle 2.x il campo era
   `led_pixel_format` e il nome della macro diverso. Il pin `^3` dovrebbe bastare.

## Riferimenti autorevoli

- `README.md` — scope, mappatura MIDI, pinout, procedura di validazione. È il
  documento da leggere per primo.
- `docs/solutions/architecture-patterns/esp32s3-tinyusb-esclude-usb-serial-jtag.md`
  — perché la console non può stare su USB Serial/JTAG quando TinyUSB enumera un
  device, e cosa ne consegue per i log.
- `main/main.c` — la struttura conta più delle righe: `paddle_task` (priorità 10)
  è l'unico percorso critico; `led_task` (2) e `log_task` (1) sono deliberatamente
  fuori da esso.
- `sdkconfig.defaults` — ogni riga ha il commento con la sua motivazione, incluse
  quelle riprese da `RemoteCWKeyer-esp32`.
- `docs/ideation/2026-08-31-paddle-midi-transducer-ideation.html` — materiale
  d'archivio, prodotto **prima** del restringimento di scope. Buona parte è
  prematura: leggerlo solo se serve materiale per il dopo-validazione.

Repo esterno di riferimento, stesso hardware, funzionante:
[`iu3qez/RemoteCWKeyer-esp32`](https://github.com/iu3qez/RemoteCWKeyer-esp32).
Da lì vengono i pin (DIT=GPIO3, DAH=GPIO4 in `parameters.yaml`; LED GPIO38, 7
pixel), `CONFIG_FREERTOS_HZ=1000`, `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=n` e
`CONFIG_ESPTOOLPY_AFTER_NORESET=y`.

## Decisioni prese, e di chi sono

**Dell'utente:**

- Scope ridotto al solo trasduttore trasparente; niente keyer, niente sidetone.
- ESP-IDF v6, «per via del maggiore controllo».
- Debounce minimo, pochi millisecondi.
- Riusare i pin di `RemoteCWKeyer-esp32` per condividere il cablaggio.
- Legare il colore dei LED allo stato.
- Attenzione esplicita al log seriale come fonte di latenza («ci siamo già
  scottati più volte»).

**Mie, da confermare se contano:**

- **Polling a 1 ms invece di ISR.** Il keyer arma l'interrupt solo sul fronte di
  pressione perché la FSM iambica campiona lo stato; qui servono entrambi i
  fronti (ogni rilascio è un Note Off), e la gestione ISR a doppio fronte
  richiederebbe di raddoppiare la macchinosità di flag/timer/watchdog che il
  keyer documenta (`esp_timer_start_once()` non è ISR-safe). Con USB-MIDI a ~3 ms,
  1 ms di polling non è percepibile.
- **Blanking 2000 µs**, contro i 1500 del keyer. A 40 WPM un dit dura 30 ms
  (`1200/WPM`), quindi 2 ms restano sotto il 10% dell'elemento più breve.
- **Note 60 (DIT) e 62 (DAH), canale 1, velocity fissa 127.** Arbitrarie; nessun
  vincolo esterno le impone.
- **Note Off sempre esplicito** (`0x8n`), mai Note On con velocity 0.
- **Nessun ramo per lo squeeze:** due contatti indipendenti, due note
  sovrapposte, come una pedaliera d'organo.
- **CPU a 240 MHz.** Non serve al carico — il keyer fa audio, WiFi e web server a
  160 — serve solo a togliere il clock dalle variabili durante la misura.
- **LED centrale sul link USB invece che sullo squeeze** (il keyer usa il centro
  per lo squeeze). Lo squeeze resta leggibile dai due segmenti accesi.

## Strade già scartate, da non ripercorrere

- **Sidetone locale.** Era un requisito dell'utente, poi ritirato da lui stesso.
  Nota per il futuro: un tono che segue il *contatto* sarebbe ingannevole con un
  keyer sull'host — l'operatore sentirebbe un tono continuo mentre in aria vanno
  dit separati. Se tornerà, dovrà essere pilotato dall'uscita del keyer.
- **Policy di risoluzione per lo squeeze in stile SOCD** (fighting-game
  controller). Esaminata e scartata con motivo: SOCD esiste perché due direzioni
  opposte devono collassare su un solo asse di output; qui dit e dah sono note
  distinte e il conflitto non esiste.
- **Velocity usata per trasportare l'età dell'evento.** Idea emersa
  dall'ideazione e confutata: ogni host reale interpreta la velocity come
  dinamica, il risultato sarebbe volume caotico.
- **`ESP_LOGI` dentro `paddle_task`.** C'era, è stato tolto. Scrive in modo
  bloccante (~5 ms per riga a 115200) e ritardava il campionamento successivo,
  falsando proprio la latenza da misurare. Non rimetterlo lì.
- **Console su USB Serial/JTAG.** Va in conflitto con TinyUSB sugli stessi pin.
  Vedi il doc in `docs/solutions/`.

## Verifiche fatte, e loro limiti

Nessuna compilazione, nessun flash, nessun hardware. Quello che *è* stato
verificato è documentale:

- pin e default letti dal sorgente di `RemoteCWKeyer-esp32`, non dedotti;
- API di `led_strip` controllata sull'header reale della v3.0.3
  (`color_component_format`, non `led_pixel_format`);
- API MIDI di TinyUSB presa dall'esempio ufficiale ESP-IDF su `master`;
- una verifica meccanica che dentro `paddle_task` non ci siano né `ESP_LOG` né
  chiamate ai LED.

Va corretta una cosa che ho affermato prima e che era sbagliata: avevo scritto,
citando la pagina wiki Waveshare, che i GPIO dell'header sono «già usati
dall'interfaccia display». L'utente ha fatto notare che un display non c'è. Quella
riga viene con ogni probabilità da una pagina condivisa con un'altra board, e io
l'avevo propagata nel grounding come fatto verificato. **Non è un vincolo reale**;
i pin autorevoli sono quelli del keyer.

## Continuazioni plausibili

Un solo percorso sequenziale, non alternative:

1. `idf.py fullclean && idf.py set-target esp32s3 && idf.py build` — leggere
   l'errore vero se ancora fallisce.
2. Pinnare `espressif/esp_tinyusb` alla versione che ha effettivamente risolto.
3. Flashare, premere RESET (obbligatorio: `ESPTOOLPY_AFTER_NORESET`), verificare
   l'enumerazione come *CW Paddle MIDI Adapter*.
4. Collegare i paddle su GPIO3/GPIO4 verso massa e guardare i LED prima ancora
   del MIDI: sono la diagnostica più immediata ora che la console non è sulla USB.
5. Monitor MIDI lato host (`aseqdump`, MIDI Monitor, o una pagina Web MIDI):
   cercare eventi persi, doppi da rimbalzo, note incollate.
6. Solo dopo: decidere se la catena merita l'investimento.

Se durante la validazione il LED centrale va **rosso**, significa scritture MIDI
parziali — il FIFO di TinyUSB non blocca e scarta in silenzio quando l'host non
drena l'endpoint. È il modo di guasto che distingue «non inviato» da «inviato e
non ricevuto».

## Skill installate che possono servire

- `ce-compound` per fissare i learning una volta *verificati* sul campo: al
  momento ne è stato scritto uno solo, proprio perché gli altri non lo sono.
- `ce-debug` se la build o il comportamento a runtime richiedono un ciclo di
  diagnosi vero.
