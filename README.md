# esp32s3_midi_cw_adapter

Trasduttore trasparente **paddle → USB** su ESP32-S3. Il dispositivo si enumera
come **composito**: interfaccia USB MIDI e interfaccia HID keyboard, alimentate
dagli stessi due contatti.

Chiusura del contatto = `Note On`, apertura = `Note Off`. Esattamente come due tasti
di un pianoforte. Sul lato HID la stessa chiusura è un tasto premuto: DIT →
**Ctrl sinistro**, DAH → **Ctrl destro**, come fanno l'adattatore VBand e il Vail
adapter in modalità tastiera.

Le due interfacce non si conoscono fra loro: l'host usa quella che capisce. Una
pagina CW che ascolta la tastiera funziona senza alcun supporto MIDI, e viceversa.

## Cosa NON fa (per scelta)

Nessun keyer, nessun timing di elementi, nessun modo iambico A/B, nessuna memoria
dit-dah, nessuna decodifica Morse, nessun sidetone. Il firmware non sa cosa sia un
dit. Tutto il significato CW lo dà l'host.

> Il sidetone locale è stato escluso deliberatamente: con un keyer sull'host,
> un tono che segue lo stato del contatto direbbe all'operatore qualcosa di
> diverso da ciò che va in aria (tono continuo mentre si trasmette una serie di
> dit). Se un giorno arriverà un keyer, il sidetone dovrà essere pilotato dalla
> sua uscita, non dal contatto.

Scopo di questa versione: **validare la catena** paddle → MIDI → host, per
decidere se vale la pena investirci.

## Hardware

Board di sviluppo: Waveshare ESP32-S3-AUDIO-Board (ESP32-S3R8, 16 MB flash).
Va usata la porta USB **nativa**, non il bridge UART.

| Segnale | GPIO | Note |
|---|---|---|
| Paddle DIT | `GPIO3` | pull-up interno, contatto verso massa |
| Paddle DAH | `GPIO4` | pull-up interno, contatto verso massa |
| Anello LED RGB | `GPIO38` | 7 × WS2812B, via RMT |

Stessi pin di [`RemoteCWKeyer-esp32`](https://github.com/iu3qez/RemoteCWKeyer-esp32)
(`parameters.yaml`: `gpio_dit: 3`, `gpio_dah: 4`), così lo stesso cablaggio serve
entrambi i firmware. In quel repo `gpio_tx` è `GPIO5` e qui resta libero.

## Mappatura MIDI

| Evento | Messaggio | Canale | Nota | Velocity |
|---|---|---|---|---|
| DIT premuto | `Note On` (`0x90`) | 1 | 60 (C4) | 127 |
| DIT rilasciato | `Note Off` (`0x80`) | 1 | 60 | 0 |
| DAH premuto | `Note On` (`0x90`) | 1 | 62 (D4) | 127 |
| DAH rilasciato | `Note Off` (`0x80`) | 1 | 62 | 0 |

Due scelte deliberate:

- **Sempre `Note Off` esplicito**, mai la scorciatoia `Note On` con velocity 0.
  La specifica MIDI le dichiara equivalenti, ma host e DAW reali le trattano in
  modo incoerente e il sintomo sono note che restano incollate.
- **Nessun caso speciale per lo squeeze.** I due contatti sono indipendenti:
  entrambi chiusi significa semplicemente due note attive insieme, come su una
  pedaliera d'organo. Non c'è alcun arbitraggio da scrivere.

## Mappatura HID

| Evento | Tasto | Bit nel report |
|---|---|---|
| DIT premuto / rilasciato | `ControlLeft` | `KEYBOARD_MODIFIER_LEFTCTRL` (0x01) |
| DAH premuto / rilasciato | `ControlRight` | `KEYBOARD_MODIFIER_RIGHTCTRL` (0x10) |

Ctrl è un **modificatore**, quindi vive nel primo byte del report keyboard e
l'array dei 6 keycode resta vuoto. Lo squeeze sono due bit nello stesso byte:
come per le note MIDI, non c'è alcun arbitraggio da scrivere.

L'interfaccia è dichiarata boot keyboard (`HID_ITF_PROTOCOL_KEYBOARD`) senza
report ID, così il report coincide byte per byte col boot protocol. `bInterval`
è **1 ms**, il minimo a full speed: una tastiera normale usa 10 ms, qui la
latenza è la grandezza sotto misura.

### Il report HID è stato, il MIDI è evento

È l'unica differenza che conta fra le due interfacce, e decide tutta la gestione
degli errori.

Il MIDI invia **transizioni**: perso un `Note Off`, l'host resta sbagliato per
sempre — è la nota incollata. Il report HID invia ogni volta il byte dei
modificatori **per intero**, cioè uno stato assoluto: un report perso viene
riparato dal successivo e un tasto non può restare premuto.

Da qui la scelta di non forzare nulla. `tud_hid_n_report()` rivendica
l'endpoint e restituisce `false` invece di bloccare se il report precedente è
ancora in volo; `hid_sync()` in quel caso incrementa un contatore e **ritenta al
giro di polling successivo**, 1 ms dopo. Nessuna coda, nessun timer, nessun
secondo task: il periodo di polling *è* il periodo di ritentativo.

Per lo stesso motivo il contatore di report rimandati **non accende il LED
rosso**, a differenza delle scritture MIDI parziali: non è un guasto, è un
ritardo di un millisecondo su uno stato che converge comunque. Finisce nel log,
e se cresce a manipolazione veloce indica che il collo di bottiglia è
l'endpoint a 1 ms.

Quando l'host sparisce o si sospende, `hid_sync()` azzera lo specchio di ciò che
l'host ha accettato. Senza quell'azzeramento, un paddle già chiuso al momento
del ritorno resterebbe invisibile, scartato come «già inviato».

### Conseguenze operative del Ctrl

- **macOS apre l'Assistente Impostazione Tastiera** quando vede una tastiera HID
  nuova e chiede di identificare il layout. Succede con qualsiasi adattatore di
  questo tipo, VBand compreso, e non dipende dal boot protocol: è la usage page
  keyboard a scatenarlo. Si chiude e basta.
- **Ctrl tenuto premuto agisce sulla finestra che ha il fuoco.** Ctrl da solo è
  innocuo, ma in combinazione con la rotella diventa zoom, e con un tasto
  diventa una scorciatoia. È il prezzo dell'approccio VBand: durante la
  manipolazione il fuoco deve stare sulla pagina CW.
- **Il PID cambia.** Il product ID di default è composto dalle classi abilitate
  (`esp_tinyusb/usb_descriptors.c:20`), quindi aggiungere l'HID lo porta da
  `0x4008` a `0x400C`. Un host che aveva in cache il dispositivo solo-MIDI lo
  vede come un dispositivo diverso.

`HID_ENABLED 0` in `main/main.c` toglie l'interfaccia dai descrittori e riporta
il dispositivo al solo MIDI. Serve a separare un problema di enumerazione del
composito dal resto della catena.

## Acquisizione e debounce

Polling a 1 ms con finestra di blanking di 2000 µs per paddle e per transizione.

Il polling è preferito all'interrupt perché qui servono **entrambi** i fronti
(ogni rilascio è un `Note Off`), e la gestione ISR a doppio fronte richiederebbe
la stessa danza di flag, timer e watchdog che `RemoteCWKeyer-esp32` documenta —
`esp_timer_start_once()` non è ISR-safe. Con USB-MIDI che aggiunge comunque ~3 ms,
1 ms di polling non è percepibile.

A 40 WPM un dit dura 30 ms (`1200/WPM`), quindi 2 ms di blanking restano sotto il
10% dell'elemento più breve.

> `POLL_PERIOD_MS 1` richiede `CONFIG_FREERTOS_HZ=1000` (impostato in
> `sdkconfig.defaults`). Col tick di default a 100 Hz, `vTaskDelay(pdMS_TO_TICKS(1))`
> diventerebbe 10 ms.

## LED di stato

L'anello a 7 LED usa lo stesso layout di `RemoteCWKeyer-esp32`, così l'abitudine
visiva si trasferisce fra i due firmware:

```
[0][1][2]   [3]   [4][5][6]
 \_DIT_/   stato   \_DAH_/
```

| Elemento | Stato | Colore |
|---|---|---|
| Segmento DIT | a riposo / premuto | ciano molto tenue / ciano pieno |
| Segmento DAH | a riposo / premuto | magenta molto tenue / magenta pieno |
| LED centrale | host assente (USB non montata) | arancio |
| LED centrale | host presente | verde tenue |
| LED centrale | scritture MIDI parziali | **rosso** |

Unica differenza rispetto al keyer: lì il LED centrale segnala lo squeeze, qui lo
stato del link USB — in un firmware di validazione *"l'host mi vede?"* è la
domanda più urgente. Lo squeeze resta comunque leggibile, perché si accendono
entrambi i segmenti.

Il rosso ha un significato preciso: `tud_midi_stream_write()` scrive in un FIFO
che **non blocca**, quindi se l'host non drena l'endpoint la scrittura è corta e i
byte in eccesso si perdono in silenzio. Il contatore di scritture parziali accende
il LED centrale, ed è ciò che distingue *"non l'ho mai inviato"* da *"l'ho inviato
e non è arrivato"* — utile soprattutto ora che la console non è più disponibile
sulla porta USB nativa.

Come il log, il rendering vive in un task separato (50 Hz, priorità 2) e mai nel
percorso di acquisizione. `LED_ENABLED 0` lo compila via.

## Il log non sta nel percorso critico

`ESP_LOGI` scrive sulla console in modo **bloccante**: a 115200 baud una riga da
~60 caratteri sono circa 5 ms, cinque volte il periodo di polling, e su USB
Serial/JTAG la scrittura si blocca se l'host non sta drenando il buffer. Un log
dentro il task di polling non ritarderebbe l'evento corrente — il MIDI è già
partito — ma il **campionamento successivo**, falsando proprio la latenza che
questo firmware serve a misurare.

Perciò il task di acquisizione non stampa nulla. Accoda gli eventi con
`xQueueSend(..., 0)`, che non blocca mai, e un task separato a priorità 1 (contro
10 del polling) li stampa. Se la coda si riempie gli eventi di log si perdono e
un contatore lo segnala: si degrada la diagnostica, mai la funzione.

Per una misura pulita, compilare con `PADDLE_LOG_ENABLED 0` in `main/main.c`:
la console esce del tutto dal quadro.

## Build

```sh
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash -a monitor
```

Il `-a` non è decorativo. Da ESP-IDF v6.1 `idf.py flash` fa **fast reflash**:
se in `build/` esistono i `*_flashed.bin` di un flash precedente riscrive solo
le regioni cambiate, poi verifica. Durante il bring-up conviene il flash
completo (`-a`, ovvero `--all`), soprattutto su chip nuovo o appena cancellato.

Compilato con **ESP-IDF v6.1.0** (Python 3.15.2, xtensa-esp-elf 15.2.0).
Binario 0x3a690 byte, 77% della partizione app libero.

Le dipendenze in `main/idf_component.yml` sono **fissate alla versione esatta**
(`esp_tinyusb ==2.2.1`, `led_strip ==3.0.3`), non a `"*"`. Il motivo è tenere
separate due variabili: `esp_tinyusb` viene dal component registry ed è
versionato indipendentemente da ESP-IDF, quindi con `"*"` un aggiornamento di
IDF e un salto di versione del componente arriverebbero insieme, e un fallimento
di build non sarebbe attribuibile a nessuno dei due. Nel mirror locale esistono
già `esp_tinyusb` 2.4.0 e 3.0.1: senza pin la build ci sarebbe finita sopra.

Attenzione: `espressif/tinyusb` è una dipendenza **transitiva** di
`esp_tinyusb` (`>=0.17.0~2`) e non è fissata qui. Risolve a `0.21.0~6`. La
risoluzione completa sta in `dependencies.lock`, che però è in `.gitignore` e
quindi non viaggia col repo.

### Le classi TinyUSB si abilitano con un contatore

Sia il MIDI sia l'HID, in `esp_tinyusb`, si abilitano con un **contatore il cui
default è 0** — non con un flag `_ENABLED` come il CDC:

```
CONFIG_TINYUSB_MIDI_COUNT=1
CONFIG_TINYUSB_HID_COUNT=1
```

A zero, `CFG_TUD_HID` resta 0, `tusb.h` non include `class/hid/hid_device.h`
(`tusb.h:83`) e `TUD_HID_DESCRIPTOR` / `TUD_HID_REPORT_DESC_KEYBOARD` risultano
semplicemente non dichiarate: un errore che non dice nulla sulla causa vera. È
la stessa forma dell'`AUDIO_SUBCLASS_CONTROL undeclared` già pagato col MIDI.
`main/main.c` lo intercetta con un `#error` che nomina la riga da aggiungere.

**`sdkconfig.defaults` viene letto solo se `sdkconfig` non esiste.** Dopo averlo
modificato serve `idf.py fullclean`, altrimenti la riga nuova viene ignorata.

## USB Serial/JTAG va disabilitato

Sull'ESP32-S3 il peripheral **USB-OTG** (usato da TinyUSB per il MIDI) e il
controller **USB Serial/JTAG** condividono gli stessi pin fisici: solo uno può
possederli. Lasciare la console su USB Serial/JTAG produce un conflitto di
enumerazione con il device MIDI — lezione già pagata in
[`RemoteCWKeyer-esp32`](https://github.com/iu3qez/RemoteCWKeyer-esp32)
(*"Disable USB Serial JTAG (conflicts with TinyUSB)"*).

`sdkconfig.defaults` quindi imposta `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=n` e
manda la console su UART0. **Conseguenza operativa: il log non esce dalla porta
USB nativa**, che è occupata dal MIDI.

Sempre da lì arriva `CONFIG_ESPTOOLPY_AFTER_NORESET=y`: dopo il flash via USB
serve premere il tasto **RESET** fisico, altrimenti l'S3 resta in download mode.

## Validazione della catena

1. Collega la porta USB nativa e premi RESET. Il dispositivo deve enumerarsi come
   *CW Paddle MIDI Adapter*, con **due funzioni**: MIDI e tastiera.
   - Linux: `amidi -l` oppure `aconnect -l` per il MIDI, `lsusb -v` per vedere
     entrambe le interfacce (`bInterfaceClass 3 Human Interface Device`)
   - macOS: Audio MIDI Setup → Studio MIDI per il MIDI; *Informazioni di sistema
     → USB* per vedere il composito
2. Apri un monitor MIDI e premi i paddle:
   - Linux: `aseqdump -p "CW Paddle MIDI Adapter"`
   - multipiattaforma: [MIDI Monitor](https://www.snoize.com/midimonitor/), o una
     pagina Web MIDI
3. Verifica il lato HID, che è indipendente dal MIDI:
   - una pagina qualsiasi che mostri gli eventi tastiera (`keydown` / `keyup`
     con `event.code`): premendo i paddle devono comparire `ControlLeft` e
     `ControlRight`, con il rilascio che segue l'apertura del contatto;
   - Linux: `sudo evtest` sul device tastiera, oppure `wev` su Wayland;
   - la prova che conta davvero è una pagina CW reale in modalità VBand.
4. Per il log seriale servono due strade, perché la USB nativa è occupata:
   - **con adattatore TTL** su UART0 → `idf.py monitor` mostra ogni transizione
     con timestamp in µs, da confrontare con ciò che l'host riceve davvero;
   - **senza adattatore** → compila con `PADDLE_LOG_ENABLED 0` e valida dal solo
     lato host. È comunque la build giusta per misurare la latenza.

Cosa guardare per decidere se la catena regge: eventi persi, doppi eventi da
rimbalzo, note incollate, e la latenza percepita a manipolazione veloce.

Avendo ora due interfacce, conviene confrontarle fra loro: sono alimentate dallo
stesso campionamento a 1 ms, quindi una differenza di comportamento fra MIDI e
HID sullo stesso host isola il problema nel trasporto, non nell'acquisizione.
Se il log segnala report HID rimandati mentre il MIDI è pulito, il limite è
l'endpoint interrupt a 1 ms; se invece compaiono scritture MIDI parziali (LED
centrale **rosso**) mentre l'HID regge, è l'host che non drena l'endpoint MIDI.

## Licenza

Da definire — non c'è ancora un file `LICENSE` nel repo. Nota che
`RemoteCWKeyer-esp32` è GPL: se un giorno del codice passerà da lì a qui, la
scelta va fatta di conseguenza.
