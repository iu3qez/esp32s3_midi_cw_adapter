# IDF v6 non tira piu' le dipendenze transitivamente dall'umbrella "driver":
# ogni #include "driver/X.h" vuole il suo componente esplicito.
#   driver/gpio.h   -> esp_driver_gpio
#   esp_timer.h     -> esp_timer
#   RMT_CLK_SRC_DEFAULT (via led_strip) -> esp_driver_rmt
idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_gpio esp_driver_rmt esp_timer)
