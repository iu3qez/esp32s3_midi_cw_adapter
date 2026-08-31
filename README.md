# esp32s3_midi_cw_adapter

Trasduttore trasparente **paddle → USB MIDI** su ESP32-S3.

Chiusura del contatto = `Note On`, apertura = `Note Off`. Esattamente come due tasti
di un pianoforte.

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
idf.py -p /dev/ttyACM0 flash monitor
```

Testato con ESP-IDF v6. La dipendenza `espressif/esp_tinyusb` è dichiarata come
`"*"` in `main/idf_component.yml`: conviene fissare la versione esatta dopo la
prima build riuscita.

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
   *CW Paddle MIDI Adapter*.
   - Linux: `amidi -l` oppure `aconnect -l`
   - macOS: Audio MIDI Setup → Studio MIDI
2. Apri un monitor MIDI e premi i paddle:
   - Linux: `aseqdump -p "CW Paddle MIDI Adapter"`
   - multipiattaforma: [MIDI Monitor](https://www.snoize.com/midimonitor/), o una
     pagina Web MIDI
3. Per il log seriale servono due strade, perché la USB nativa è occupata:
   - **con adattatore TTL** su UART0 → `idf.py monitor` mostra ogni transizione
     con timestamp in µs, da confrontare con ciò che l'host riceve davvero;
   - **senza adattatore** → compila con `PADDLE_LOG_ENABLED 0` e valida dal solo
     lato MIDI. È comunque la build giusta per misurare la latenza.

Cosa guardare per decidere se la catena regge: eventi persi, doppi eventi da
rimbalzo, note incollate, e la latenza percepita a manipolazione veloce.

## Licenza

Da definire — non c'è ancora un file `LICENSE` nel repo. Nota che
`RemoteCWKeyer-esp32` è GPL: se un giorno del codice passerà da lì a qui, la
scelta va fatta di conseguenza.
