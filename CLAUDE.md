# CLAUDE.md

Trasduttore trasparente **paddle → USB MIDI** su ESP32-S3 (ESP-IDF v6).
Chiusura contatto = Note On, apertura = Note Off. Leggi `README.md` per scope,
pinout e mappatura MIDI.

## Documentazione: vive nel repo, non in /tmp

Gli artefatti di continuità stanno **dentro il repo e vengono committati**, non
nello store temporaneo di default. Il lavoro si sposta fra macchine diverse (qui
si scrive, sul Mac si compila), quindi tutto ciò che serve alla sessione
successiva deve viaggiare con `git pull`. Un handoff in `/tmp` sarebbe invisibile
dall'altra parte.

| Directory | Contenuto |
|---|---|
| `docs/handoffs/` | Handoff di sessione (`ce-handoff`). **Sempre qui**, mai solo in `/tmp`. |
| `docs/solutions/` | Learning durevoli (`ce-compound`): problemi risolti e verificati. |
| `docs/ideation/` | Materiale di ideazione. Archivio, spesso più ampio dello scope corrente. |

Quando crei un handoff, scrivilo in `docs/handoffs/` e committalo. Quando ne
cerchi uno, guarda lì per primo: è la fonte di continuità autorevole.

Prima di iniziare, leggi l'handoff più recente in `docs/handoffs/` e i learning
in `docs/solutions/` — contengono vincoli e strade già scartate.

## Vincoli di scope

Il firmware **non** contiene logica di keyer: niente timing di elementi, modi
iambici, memoria dit-dah, decodifica Morse, né sidetone. Il significato CW lo dà
l'host. Sono decisioni esplicite dell'utente, non omissioni.

## Regole che mordono

- **Il log non sta mai nel percorso di acquisizione.** `ESP_LOGI` è bloccante
  (~5 ms per riga a 115200) e ritarda il campionamento successivo, falsando la
  latenza da misurare. Gli eventi vanno in coda non bloccante, drenati da un task
  a bassa priorità. Stessa regola per il rendering dei LED.
- **Console mai su USB Serial/JTAG** quando TinyUSB enumera un device: stessi pin
  fisici, si contendono la porta. Vedi
  `docs/solutions/architecture-patterns/esp32s3-tinyusb-esclude-usb-serial-jtag.md`.
  Conseguenza: il log non esce dalla USB nativa.
- **`sdkconfig.defaults` viene letto solo se `sdkconfig` non esiste.** Dopo averlo
  modificato serve `idf.py fullclean`, altrimenti la modifica viene ignorata.
- **IDF v6 non tira le dipendenze transitivamente** dall'umbrella `driver`: ogni
  `#include "driver/X.h"` vuole il suo `REQUIRES` esplicito.

## Hardware condiviso

Pin e configurazioni vengono da
[`iu3qez/RemoteCWKeyer-esp32`](https://github.com/iu3qez/RemoteCWKeyer-esp32),
che gira sullo stesso hardware: DIT=GPIO3, DAH=GPIO4, LED WS2812 su GPIO38 (7
pixel). Lo stesso cablaggio serve entrambi i firmware — non divergere senza
motivo.
