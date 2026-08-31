/*
 * esp32s3_midi_cw_adapter — trasduttore trasparente paddle -> USB MIDI.
 *
 * Chiusura contatto = Note On, apertura = Note Off. Esattamente come due
 * tasti di un pianoforte. Nessun keyer, nessun timing di elementi, nessuna
 * semantica Morse a bordo: il significato CW lo da' l'host.
 *
 * Pin identici a RemoteCWKeyer-esp32 (parameters.yaml: gpio_dit=3, gpio_dah=4),
 * cosi' lo stesso cablaggio serve entrambi i firmware.
 */

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "tinyusb.h"
#include "tinyusb_default_config.h"

static const char *TAG = "paddle_midi";

/* ------------------------------------------------------------------ *
 * Configurazione
 * ------------------------------------------------------------------ */

/* Contatti verso massa, pull-up interno: premuto = livello basso. */
#define PIN_DIT             GPIO_NUM_3
#define PIN_DAH             GPIO_NUM_4
#define PADDLE_ACTIVE_LOW   1

#define MIDI_CABLE          0
#define MIDI_CHANNEL        0       /* 0 = canale 1 */
#define NOTE_DIT            60      /* C4 */
#define NOTE_DAH            62      /* D4 */
#define NOTE_VELOCITY       127     /* un contatto non porta dinamica: valore fisso */

/* Debounce minimo. RemoteCWKeyer-esp32 usa 1500 us di blanking sul fronte di
 * pressione; qui servono entrambi i fronti, quindi la finestra e' per-paddle e
 * per-transizione. A 40 WPM un dit dura 30 ms, quindi 2 ms restano sotto il 10%
 * dell'elemento piu' breve. */
#define BLANKING_US         2000
#define POLL_PERIOD_MS      1       /* richiede CONFIG_FREERTOS_HZ=1000 */

#define MIDI_STATUS_NOTE_ON     0x90
#define MIDI_STATUS_NOTE_OFF    0x80

/* Diagnostica.
 *
 * Il log NON deve mai stare nel percorso di acquisizione. ESP_LOGI scrive
 * sulla console in modo bloccante: a 115200 baud una riga da ~60 caratteri
 * sono ~5 ms, cinque volte il periodo di polling, e su USB Serial/JTAG la
 * scrittura si blocca se l'host non sta drenando il buffer. Dentro il task
 * di polling questo non ritarda l'evento corrente (il MIDI e' gia' partito)
 * ma il campionamento successivo — cioe' falsa proprio la latenza che questo
 * firmware serve a misurare.
 *
 * Gli eventi vanno quindi in una coda non bloccante, drenata da un task a
 * bassa priorita'. Per una misura pulita, compilare con PADDLE_LOG_ENABLED 0
 * ed eliminare del tutto la console dal quadro. */
#define PADDLE_LOG_ENABLED      1
#define PADDLE_LOG_QUEUE_LEN    64

/* ------------------------------------------------------------------ *
 * Descrittori USB MIDI
 * ------------------------------------------------------------------ */

enum {
    ITF_NUM_MIDI = 0,
    ITF_NUM_MIDI_STREAMING,
    ITF_COUNT
};

enum {
    EP_EMPTY = 0,
    EPNUM_MIDI
};

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MIDI_DESC_LEN)

static const char *s_str_desc[5] = {
    (char[]){0x09, 0x04},        /* inglese (0x0409) */
    "IU3QEZ",                    /* produttore */
    "CW Paddle MIDI Adapter",    /* prodotto */
    "000001",                    /* numero di serie */
    "CW Paddle",                 /* nome dell'interfaccia MIDI */
};

static const uint8_t s_midi_cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, TUSB_DESC_TOTAL_LEN, 0, 100),
    TUD_MIDI_DESCRIPTOR(ITF_NUM_MIDI, 4, EPNUM_MIDI, (0x80 | EPNUM_MIDI), 64),
};

#if (TUD_OPT_HIGH_SPEED)
static const uint8_t s_midi_hs_cfg_desc[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, TUSB_DESC_TOTAL_LEN, 0, 100),
    TUD_MIDI_DESCRIPTOR(ITF_NUM_MIDI, 4, EPNUM_MIDI, (0x80 | EPNUM_MIDI), 512),
};
#endif

/* ------------------------------------------------------------------ *
 * Stato dei paddle
 * ------------------------------------------------------------------ */

typedef struct {
    gpio_num_t  pin;
    uint8_t     note;
    const char *name;
    bool        pressed;         /* ultimo stato accettato */
    int64_t     last_change_us;  /* per la finestra di blanking */
} paddle_t;

/* I due contatti sono indipendenti: "entrambi premuti" e' semplicemente
 * due note attive insieme, come su una pedaliera d'organo. Nessun
 * arbitraggio, nessuna priorita', nessun caso speciale. */
static paddle_t s_paddles[] = {
    { .pin = PIN_DIT, .note = NOTE_DIT, .name = "DIT" },
    { .pin = PIN_DAH, .note = NOTE_DAH, .name = "DAH" },
};

#define PADDLE_COUNT (sizeof(s_paddles) / sizeof(s_paddles[0]))

static bool paddle_raw_pressed(const paddle_t *p)
{
    int level = gpio_get_level(p->pin);
#if PADDLE_ACTIVE_LOW
    return level == 0;
#else
    return level != 0;
#endif
}

/* ------------------------------------------------------------------ *
 * Invio MIDI
 * ------------------------------------------------------------------ */

static void midi_send_note(uint8_t status, uint8_t note, uint8_t velocity)
{
    if (!tud_midi_mounted()) {
        return;
    }
    uint8_t packet[3] = {
        (uint8_t)(status | MIDI_CHANNEL),
        note,
        velocity,
    };
    tud_midi_stream_write(MIDI_CABLE, packet, sizeof(packet));
}

/* Al rilascio si invia sempre un Note Off esplicito (0x8n), mai la
 * scorciatoia "Note On con velocity 0": la specifica le dichiara
 * equivalenti, ma host e DAW reali le trattano in modo incoerente e il
 * sintomo sono note che restano incollate. */
static void paddle_emit(const paddle_t *p, bool pressed)
{
    if (pressed) {
        midi_send_note(MIDI_STATUS_NOTE_ON, p->note, NOTE_VELOCITY);
    } else {
        midi_send_note(MIDI_STATUS_NOTE_OFF, p->note, 0);
    }
}

/* ------------------------------------------------------------------ *
 * Diagnostica fuori dal percorso critico
 * ------------------------------------------------------------------ */

#if PADDLE_LOG_ENABLED

typedef struct {
    int64_t     t_us;
    const char *name;
    uint8_t     note;
    bool        pressed;
} paddle_event_t;

static QueueHandle_t     s_log_queue;
static volatile uint32_t s_log_dropped;

/* Non blocca mai. Se la coda e' piena l'evento di log si perde e il contatore
 * avanza, ma il percorso paddle -> MIDI resta intatto: si degrada la
 * diagnostica, non la funzione. */
static inline void log_event(const paddle_t *p, bool pressed, int64_t t_us)
{
    paddle_event_t ev = {
        .t_us    = t_us,
        .name    = p->name,
        .note    = p->note,
        .pressed = pressed,
    };
    if (s_log_queue == NULL) {
        return;   /* diagnostica non allocata: l'acquisizione prosegue comunque */
    }
    if (xQueueSend(s_log_queue, &ev, 0) != pdTRUE) {
        s_log_dropped++;
    }
}

static void log_task(void *arg)
{
    (void)arg;
    paddle_event_t ev;
    uint32_t reported_drops = 0;

    for (;;) {
        if (xQueueReceive(s_log_queue, &ev, pdMS_TO_TICKS(1000)) == pdTRUE) {
            ESP_LOGI(TAG, "%s %-8s note=%u  t=%lld us",
                     ev.name, ev.pressed ? "PRESS" : "RELEASE",
                     (unsigned)ev.note, (long long)ev.t_us);
        }

        uint32_t drops = s_log_dropped;
        if (drops != reported_drops) {
            ESP_LOGW(TAG, "log: %u eventi non stampati (acquisizione e MIDI non ne risentono)",
                     (unsigned)drops);
            reported_drops = drops;
        }
    }
}

#else  /* PADDLE_LOG_ENABLED */

static inline void log_event(const paddle_t *p, bool pressed, int64_t t_us)
{
    (void)p;
    (void)pressed;
    (void)t_us;
}

#endif /* PADDLE_LOG_ENABLED */

/* ------------------------------------------------------------------ *
 * Task di acquisizione
 * ------------------------------------------------------------------ */

static void paddle_task(void *arg)
{
    (void)arg;

    for (;;) {
        int64_t now_us = esp_timer_get_time();

        for (size_t i = 0; i < PADDLE_COUNT; i++) {
            paddle_t *p = &s_paddles[i];

            bool raw = paddle_raw_pressed(p);
            if (raw == p->pressed) {
                continue;
            }
            if ((now_us - p->last_change_us) < BLANKING_US) {
                continue;   /* dentro la finestra di blanking: rimbalzo */
            }

            p->pressed = raw;
            p->last_change_us = now_us;

            paddle_emit(p, raw);
            log_event(p, raw, now_us);
        }

        vTaskDelay(pdMS_TO_TICKS(POLL_PERIOD_MS));
    }
}

/* ------------------------------------------------------------------ *
 * Inizializzazione
 * ------------------------------------------------------------------ */

static void paddles_init(void)
{
    /* gpio_reset_pin() prima di gpio_config(): su questa famiglia i pin
     * possono arrivare con assegnazioni IOMUX residue. RemoteCWKeyer-esp32
     * ha trovato necessario un reset esplicito per lo stesso motivo. */
    for (size_t i = 0; i < PADDLE_COUNT; i++) {
        gpio_reset_pin(s_paddles[i].pin);
    }

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PIN_DIT) | (1ULL << PIN_DAH),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));

    /* Allinea lo stato iniziale al mondo reale, cosi' un paddle gia' chiuso
     * all'avvio non genera un evento fantasma al primo giro di polling. */
    int64_t now_us = esp_timer_get_time();
    for (size_t i = 0; i < PADDLE_COUNT; i++) {
        s_paddles[i].pressed = paddle_raw_pressed(&s_paddles[i]);
        s_paddles[i].last_change_us = now_us;
    }

    ESP_LOGI(TAG, "DIT=GPIO%d note=%d   DAH=GPIO%d note=%d   (pull-up, attivo basso)",
             PIN_DIT, NOTE_DIT, PIN_DAH, NOTE_DAH);
    ESP_LOGI(TAG, "Stato iniziale: DIT=%s DAH=%s",
             s_paddles[0].pressed ? "chiuso" : "aperto",
             s_paddles[1].pressed ? "chiuso" : "aperto");
}

static void usb_midi_init(void)
{
    tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG();

    tusb_cfg.descriptor.string = s_str_desc;
    tusb_cfg.descriptor.string_count = sizeof(s_str_desc) / sizeof(s_str_desc[0]);
    tusb_cfg.descriptor.full_speed_config = s_midi_cfg_desc;
#if (TUD_OPT_HIGH_SPEED)
    tusb_cfg.descriptor.high_speed_config = s_midi_hs_cfg_desc;
    tusb_cfg.descriptor.qualifier = NULL;
#endif

    ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));
    ESP_LOGI(TAG, "USB MIDI device installato");
}

void app_main(void)
{
    paddles_init();
    usb_midi_init();

#if PADDLE_LOG_ENABLED
    /* Coda e consumatore prima del produttore: il task di polling non deve
     * mai trovarsi una coda nulla. Priorita' 1 contro 10 del polling, cosi'
     * una console lenta o bloccata non puo' rubare tempo all'acquisizione. */
    s_log_queue = xQueueCreate(PADDLE_LOG_QUEUE_LEN, sizeof(paddle_event_t));
    if (s_log_queue == NULL) {
        ESP_LOGE(TAG, "coda di log non allocata: proseguo senza diagnostica");
    } else {
        xTaskCreate(log_task, "paddle_log", 4096, NULL, 1, NULL);
    }
#endif

    xTaskCreate(paddle_task, "paddle", 4096, NULL, 10, NULL);
}
