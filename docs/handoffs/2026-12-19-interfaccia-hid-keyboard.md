---
artifact_contract: "ce-handoff/v1"
created_at: "2026-12-19T00:30:00Z"
title: "Aggiunta interfaccia HID keyboard accanto al MIDI (Ctrl sinistro / Ctrl destro)"
summary: "Il dispositivo ora si enumera come composito MIDI + HID keyboard. Build completa riuscita su ESP-IDF 6.1.0, aggiornato in questa sessione dopo che il venv di 6.0.2 si era rotto. Mai provato su hardware."
keywords: ["esp32s3", "esp-idf", "idf-6.1", "tinyusb", "usb-hid", "keyboard", "vband", "vail", "composite", "paddle", "cw"]
cwd: "/Users/sf/Developer/esp32s3_midi_cw_adapter/.claude/worktrees/bold-hamilton-5bfa7a"
resume_focus: "Flashare con idf.py flash -a, premere RESET, validare le due interfacce su host"
repository: "github.com/iu3qez/esp32s3_midi_cw_adapter"
branch: "claude/bold-hamilton-5bfa7a"
head: "44f0e13"
---

# Interfaccia HID keyboard accanto al MIDI

## Richiesta

Parole dell'utente:

> «presentare anche una interfaccia HID che si presenti come tastiera e traduca
> i due contatti del paddle in Ctrl sinistro e Ctrl destro, con press e release
> che seguono il contatto. È quello che fanno l'adattatore VBand e il Vail
> adapter in modalità tastiera.»

Quindi: **in aggiunta** al MIDI, non al suo posto. Due interfacce alimentate
dagli stessi due contatti, che non si conoscono fra loro.

Lo scope resta quello di prima: nessun keyer, nessun timing di elementi, nessuna
semantica Morse, nessun sidetone. L'HID non cambia nulla di questo — manda tasti
grezzi esattamente come il MIDI manda note grezze.

## Cosa è stato fatto

| File | Modifica |
|---|---|
| `main/main.c` | Interfaccia HID keyboard, descrittori composito, `hid_sync()`, 3 callback obbligatorie, 2 `_Static_assert` |
| `sdkconfig.defaults` | `CONFIG_TINYUSB_HID_COUNT=1` con la motivazione |
| `README.md` | Sezione «Mappatura HID», contatori TinyUSB, validazione del lato HID |
| `CLAUDE.md` | Regola sui contatori e regola «stato assoluto vs evento» |

Mappatura: DIT → `KEYBOARD_MODIFIER_LEFTCTRL` (0x01), DAH →
`KEYBOARD_MODIFIER_RIGHTCTRL` (0x10). Ctrl è un modificatore, quindi vive nel
primo byte del report e l'array dei 6 keycode resta vuoto.

## La decisione che conta: stato assoluto contro evento

È l'unica cosa non ovvia di questa modifica, e va capita prima di toccare
`hid_sync()`.

Il MIDI invia **transizioni**. Perso un `Note Off`, l'host resta sbagliato per
sempre: è la nota incollata, il modo di guasto che il firmware già sorveglia col
contatore di scritture parziali e col LED rosso.

Il report HID invia ogni volta il byte dei modificatori **per intero**, cioè uno
stato assoluto. Un report perso viene riparato dal successivo, e un tasto non
può restare premuto. Da qui tre conseguenze, tutte deliberate:

1. **Nessuna coda, nessun timer, nessun secondo task.** `hid_sync()` è chiamato
   a ogni giro di `paddle_task`, fuori dal ciclo sulle transizioni. Se
   `tud_hid_n_report()` rifiuta (endpoint ancora occupato: rivendica l'endpoint
   e restituisce `false` invece di bloccare, `hid_device.c:113-131`), si ritenta
   1 ms dopo. **Il periodo di polling è il periodo di ritentativo.**
2. **I report rimandati non accendono il LED rosso.** Non sono un guasto: è un
   millisecondo di ritardo su uno stato che converge. Finiscono nel log. Le
   scritture MIDI parziali invece restano un guasto e restano sul LED.
3. **Lo specchio va azzerato quando l'host sparisce.** `s_hid_modifier_sent`
   ricorda cosa l'host ha accettato; se l'host si stacca o si sospende ha
   dimenticato i tasti, quindi senza azzeramento un paddle già chiuso al ritorno
   resterebbe invisibile perché «già inviato». Il controllo è `!tud_ready()`.

**Non uniformare le due gestioni.** Sembrano incoerenti e non lo sono.

## Il tranello del contatore, di nuovo

Identico a quello già pagato col MIDI (`AUDIO_SUBCLASS_CONTROL undeclared`),
stessa forma: in `esp_tinyusb` le classi si abilitano con un **contatore il cui
default è 0** (`Kconfig:204`), non con un flag `_ENABLED` come il CDC. A zero
`CFG_TUD_HID` resta 0, `tusb.h` non include `class/hid/hid_device.h`
(`tusb.h:83`) e `TUD_HID_DESCRIPTOR` / `TUD_HID_REPORT_DESC_KEYBOARD` risultano
non dichiarate.

Stavolta l'errore lo nomina il sorgente, non il compilatore: `main/main.c` ha

```c
#if !CFG_TUD_HID
#error "HID_ENABLED is 1 but CFG_TUD_HID is 0. Add CONFIG_TINYUSB_HID_COUNT=1 to sdkconfig.defaults, then run idf.py fullclean."
#endif
```

ed è stato verificato che scatta per primo, davanti alla cascata di errori
criptici.

## Verifiche fatte, e il loro limite preciso

Questa sezione descrive la verifica fatta **prima** che la build completa fosse
possibile, quando `idf.py` non girava ancora (vedi «La build c'è, su ESP-IDF
6.1»). Resta qui perché è il metodo da riusare la prossima volta che l'ambiente
è rotto ma serve sapere se il codice sta in piedi: una compilazione vera di
`main/main.c`, non un ragionamento.

- compilatore vero: `xtensa-esp32s3-elf-gcc` 15.2.0 da
  `~/.espressif/tools/xtensa-esp-elf/esp-15.2.0_20251204`;
- flag e include presi **integralmente** da `build/compile_commands.json` della
  build MIDI riuscita l'8 settembre, con due sole sostituzioni: il sorgente
  punta al worktree, e `-I build/config` punta a una copia di `sdkconfig.h` con
  `CONFIG_TINYUSB_HID_COUNT` portato da 0 a 1;
- header veri di `espressif/tinyusb` 0.21.0~1 e `espressif/esp_tinyusb` 2.2.1.

Risultati:

| Variante | Esito |
|---|---|
| `HID_ENABLED 1`, `CFG_TUD_HID 1` | Compila pulito. Descrittore 126 byte = 9 + 92 + 25. `s_hid_report_desc` 65 byte. Le 3 callback presenti come simboli `T`. |
| `HID_ENABLED 0`, `CFG_TUD_HID 0` | Compila pulito. Descrittore 101 byte = 9 + 92. Nessun simbolo HID. |
| `HID_ENABLED 1`, `CFG_TUD_HID 0` | Fallisce con il `#error` esplicito, per primo. |

I due `_Static_assert` su `sizeof(s_midi_cfg_desc) == TUSB_DESC_TOTAL_LEN`
rendono permanente il controllo sul `wTotalLength` scritto a mano: se un giorno
qualcuno aggiunge un'interfaccia e dimentica la lunghezza, lo dice il
compilatore invece del fallimento di enumerazione, che non punta da nessuna
parte.

**Cosa questa verifica NON copre:** il link dell'intero progetto, la generazione
dei descrittori a runtime, l'enumerazione, e naturalmente qualsiasi cosa
sull'hardware. Il rischio residuo più concreto è il numero di endpoint IN: ora
ne servono due (EP1 IN per il MIDI, EP2 IN per l'HID). Dovrebbero bastare
ampiamente sull'S3, ma non è stato verificato contro i `soc_caps`.

Come prima, **niente in questo repo è mai stato eseguito su hardware.**

## La build c'è, su ESP-IDF 6.1

`idf.py build` **è stato eseguito e passa**, ma non su 6.0.2: su **6.1.0**,
installato in questa sessione. Catena di eventi, perché conta per capire lo
stato dell'ambiente.

Il venv Python di 6.0.2 era rotto da prima di questa sessione:

```
~/.espressif/tools/python/v6.0.2/venv/bin/python
  -> python3.14 -> /opt/homebrew/opt/python@3.14/bin/python3.14   <-- rimosso
```

Homebrew ha ora solo 3.13 e 3.15. Venv del 25 agosto, ultima build riuscita
l'8 settembre, quindi l'aggiornamento di Homebrew è successivo. (In quella
directory c'è anche un symlink `𝜋thon`: non è un'anomalia, è un easter egg
della formula Homebrew di Python.)

Davanti alla scelta fra riparare 6.0.2 e salire, l'utente ha deciso:

> «I'll take the risk, go with the update to 6.1.»

Installato con
`eim install -i v6.1 -t esp32,esp32s3,esp32c6,esp32p4 -p ~/.espressif -n true --do-not-track true`
(stessi quattro target dell'installazione esistente, per non restringere
l'ambiente). **6.0.2 è rimasto installato**, quindi il fallback esiste:
`eim list` mostra entrambi, `eim select` commuta.

Il nuovo venv gira su **Python 3.15.2**. Nota: sia 6.0.2 sia 6.1 dichiarano
`OLDEST_PYTHON_SUPPORTED = (3, 10)` senza limite superiore, quindi 3.15 andava
bene a entrambi — il venv non si era rotto per una questione di versione
supportata, ma solo perché il prefisso Homebrew era sparito.

### Cosa 6.1 cambia per questo firmware: niente

Verificato, non supposto:

- **nessuna voce USB, TinyUSB o HID** nelle release notes di 6.1 né di 6.1.1;
  la guida di migrazione 6.0 → 6.1 ha due sole pagine, Peripherals (solo LCD e
  UART) e Tools;
- **nessuno degli 11 identificatori** toccati dai breaking change di 6.1 compare
  in `main.c`. Le API GPIO usate sono `gpio_reset_pin`, `gpio_config`,
  `gpio_get_level`: nessuna rinominata;
- la rimozione delle dipendenze FreeRTOS dagli header dei driver non ci tocca
  perché `main.c:22-24` include già `FreeRTOS.h`, `task.h` e `queue.h`
  esplicitamente, prima di `driver/gpio.h` alla 26. A rompersi è il codice che
  si appoggiava all'include transitivo.

L'unico cambiamento che morde davvero è operativo: **`idf.py flash` ora fa fast
reflash di default**. Con `CONFIG_ESPTOOLPY_AFTER_NORESET` e il RESET fisico
obbligatorio, durante il bring-up usare `idf.py flash -a`.

### Risultato della build

| Cosa | Valore |
|---|---|
| ESP-IDF | 6.1.0 |
| Python | 3.15.2 |
| Binario | `0x3a690` byte, 77% della partizione app libero |
| `sdkconfig` | `CONFIG_TINYUSB_HID_COUNT=1`, `CONFIG_TINYUSB_MIDI_COUNT=1`, console fuori da USB Serial/JTAG, `FREERTOS_HZ=1000` |
| `s_midi_cfg_desc` | `0x7e` = 126 byte, identico alla compilazione isolata |
| `s_hid_report_desc` | `0x41` = 65 byte, idem |
| ELF | `hidd_init`, `hidd_xfer_cb`, `tud_hid_descriptor_report_cb` linkati |

I due `_Static_assert` sul `wTotalLength` sono passati nella build vera, non
solo nella compilazione isolata: il descrittore dichiara la lunghezza che ha.

Unico warning: `component_validation.cmake:106`, `esp_wifi` che usa una include
dir privata di `wpa_supplicant`. È interno a ESP-IDF 6.1 e questo firmware non
usa il Wi-Fi. Niente da fare.

### Le dipendenze sono fissate, ma non del tutto

`main/idf_component.yml` ora fissa `esp_tinyusb ==2.2.1` e `led_strip ==3.0.3`.
Serviva a separare due variabili: `esp_tinyusb` è versionato indipendentemente
da ESP-IDF, e nel mirror locale esistono già 2.4.0 e **3.0.1** — con `"*"` la
build sarebbe salita di major nello stesso momento in cui saliva l'IDF, e un
fallimento non sarebbe stato attribuibile.

**Resta scoperto** `espressif/tinyusb`, dipendenza transitiva di `esp_tinyusb`
(`>=0.17.0~2`): risolve a `0.21.0~6`, mentre la compilazione isolata era contro
`0.21.0~1`. I descrittori vengono identici, quindi in pratica non cambia nulla,
ma non è fissato. E `dependencies.lock`, che registra la risoluzione completa,
è in `.gitignore`: **la combinazione esatta con cui è stato prodotto questo
binario non è ricostruibile dal repo.** Per un firmware di validazione è una
lacuna da valutare.

## Primo passo di là

La build c'è già, in `build/`. Il primo passo è l'hardware:

```sh
source ~/.espressif/tools/activate_idf_v6.1.sh
idf.py -p /dev/cu.usbmodem* flash -a
# poi premere RESET sulla board: obbligatorio, ESPTOOLPY_AFTER_NORESET
```

Il `-a` serve: da 6.1 `idf.py flash` fa fast reflash di default.

Poi verifica che compaiano **due** funzioni, non una.

Se qualcosa va storto e serve escludere 6.1 come causa, il fallback è a un
comando: `eim select v6.0.2`. Ma attenzione, il venv di 6.0.2 è ancora rotto
(symlink a un python@3.14 rimosso): andrebbe prima riparato con
`brew install python@3.14` oppure con `eim fix -p ~/.espressif/v6.0.2/esp-idf`.

Sul lato HID la prova che conta è una pagina che mostri `keydown`/`keyup` con
`event.code`: devono apparire `ControlLeft` e `ControlRight`, col rilascio che
segue l'apertura del contatto. Poi una pagina CW vera in modalità VBand.

Avendo due interfacce sullo stesso campionamento a 1 ms, **confrontarle è
diagnostica gratis**: una differenza di comportamento fra MIDI e HID sullo
stesso host isola il problema nel trasporto e non nell'acquisizione.

## Cose da sapere che non si vedono dal codice

- **Il PID cambia**, da `0x4008` a `0x400C`: è composto dalle classi abilitate
  (`esp_tinyusb/usb_descriptors.c:20`). Un host che aveva in cache il
  dispositivo solo-MIDI lo vede come un dispositivo diverso. Se il MIDI
  «sparisce» dopo il flash, guardare lì prima di sospettare il codice.
- **macOS apre l'Assistente Impostazione Tastiera** davanti a una tastiera HID
  nuova. Succede con qualsiasi adattatore di questo tipo, VBand compreso; lo
  scatena la usage page keyboard, non il boot protocol. Si chiude e basta.
- **Ctrl tenuto premuto agisce sulla finestra col fuoco** (con la rotella
  diventa zoom). È il prezzo dell'approccio VBand, non un difetto da correggere.
- `bDeviceClass` resta `0x00` (per-interface) perché il CDC è disabilitato
  (`usb_descriptors.c:31-40`): corretto per un composito MIDI + HID, nessuna
  modifica al device descriptor necessaria.
- Nel worktree sono stati copiati `managed_components/` e `dependencies.lock`
  dal checkout principale, per compilare contro le versioni che avevano già
  funzionato. Sono in `.gitignore`, quindi non sono nel commit.

## Lingua dei commenti

`main/main.c` ora è **misto**: i commenti preesistenti sono in italiano, quelli
nuovi in inglese, per la preferenza globale dell'utente («code comments» in
inglese). Le stringhe di log restano in italiano per coerenza con quelle
accanto. Va deciso se uniformare tutto il file, in un passaggio a parte.

## Strade già scartate, da non ripercorrere

Valgono tutte quelle dell'handoff precedente, più:

- **Mandare i keycode al posto dei modificatori.** Ctrl *è* un modificatore: sta
  nel primo byte del report, non nell'array dei keycode. Metterlo fra i keycode
  darebbe un report formalmente valido che nessun host interpreta come Ctrl.
- **Un report ID.** Con un solo report il byte di prefisso non serve, e la sua
  assenza è anche ciò che rende il report identico al boot protocol.
- **Una coda o un task dedicato per l'invio HID.** Inutile: lo stato è assoluto
  e `paddle_task` gira già a 1 ms, quindi il ritentativo è gratis. Una coda
  aggiungerebbe solo un posto dove accumulare stato vecchio.
- **Accendere il LED rosso sui report rimandati.** Rende indistinguibile un
  ritardo di 1 ms che si auto-ripara da una nota MIDI incollata, che non si
  ripara mai.
