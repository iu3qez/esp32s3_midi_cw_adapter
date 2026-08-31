---
title: Su ESP32-S3 TinyUSB e USB Serial/JTAG si contendono la stessa porta
date: 2026-08-31
category: architecture-patterns
module: firmware
problem_type: architecture_pattern
component: infrastructure
severity: high
applies_when:
  - Il firmware enumera un device TinyUSB (MIDI, CDC, HID, composito) su ESP32-S3 o ESP32-S2
  - Si vuole leggere i log via USB dalla stessa porta che serve il device
  - Il progetto parte da un esempio ESP-IDF che lascia la console sui default
tags: [esp32s3, tinyusb, usb-serial-jtag, console, esp-idf, usb-otg]
related_components: [tooling, observability]
---

# Su ESP32-S3 TinyUSB e USB Serial/JTAG si contendono la stessa porta

## Contesto

L'ESP32-S3 ha due blocchi USB distinti: il peripheral **USB-OTG**, che è quello
pilotato da TinyUSB per esporre device class (MIDI, CDC, HID), e il controller
**USB Serial/JTAG**, che ESP-IDF usa di default per console e flashing.

Sono due periferiche separate ma **condividono gli stessi pin fisici**, e solo
una alla volta può possederli. Un firmware che enumera un device TinyUSB mentre
la console è ancora configurata su USB Serial/JTAG mette i due blocchi in
competizione per la stessa porta.

La configurazione di default di ESP-IDF non lo impedisce, e gli esempi
`peripherals/usb/device/*` non toccano la console, quindi il conflitto si
introduce senza fare nulla di sbagliato in modo visibile.

## Indicazioni

Quando il firmware installa TinyUSB, disabilitare esplicitamente la console su
USB Serial/JTAG e spostarla su UART:

```
CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=n
CONFIG_ESP_CONSOLE_UART_DEFAULT=y
CONFIG_ESP_CONSOLE_UART_BAUDRATE=115200
CONFIG_ESP_CONSOLE_SECONDARY_NONE=y
```

Accanto, due impostazioni che appartengono allo stesso scenario:

```
# Dopo il flash via USB niente auto-reset, altrimenti l'S3 puo' restare
# bloccato in download mode: serve il tasto RESET fisico.
CONFIG_ESPTOOLPY_AFTER_NORESET=y

# Log su CRLF, altrimenti i terminali mostrano l'effetto scalinata.
CONFIG_NEWLIB_STDOUT_LINE_ENDING_CRLF=y
```

## Perché conta

La conseguenza operativa è facile da sottovalutare e cambia il modo di lavorare:
**il log seriale non esce più dalla porta USB nativa**, perché quella è occupata
dal device. Per leggere i log servono due strade:

- un adattatore USB-TTL sui pin UART, oppure
- rinunciare al log e diagnosticare dal solo lato device.

Questo ha un effetto a cascata sulla progettazione della diagnostica: se la
console non è comodamente raggiungibile, conviene prevedere fin da subito
indicatori che non passino da lì — LED di stato, contatori esposti nel
protocollo, o una seconda interfaccia USB.

Chi vuole comunque una console su USB deve esporla **come interfaccia TinyUSB**
(un CDC accanto al device, in configurazione composita), non come USB
Serial/JTAG: è l'unico modo di avere entrambe le cose su una porta sola.

## Quando applicarlo

- Qualunque firmware ESP32-S3/S2 che chiami `tinyusb_driver_install()`.
- Vale anche per device non-MIDI: CDC, HID, MSC, compositi.
- Non si applica a chip senza USB-OTG (es. ESP32-C3, che ha solo USB Serial/JTAG):
  lì non c'è contesa perché non c'è il secondo blocco.

## Esempi

Verificato in `RemoteCWKeyer-esp32`, che gira sullo stesso hardware ed è passato
per questo problema. Il suo `sdkconfig.defaults` porta la riga e la motivazione:

```
# Disable USB Serial JTAG to prevent USB enumeration conflicts
CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=n
```

e il suo design doc sul multi-CDC USB (datato 2024-12-22, in quel repo — non in
questo) è ancora più esplicito: *"Disable USB Serial JTAG (conflicts with
TinyUSB)"*. La sua
soluzione di lungo periodo è stata proprio quella descritta sopra — console
come CDC TinyUSB in configurazione multi-CDC.

## Correlati

- `sdkconfig.defaults` di questo repo, dove le stesse righe sono commentate in
  linea con la motivazione.
- `README.md`, sezione *"USB Serial/JTAG va disabilitato"*.
