#pragma once
#include "esp_err.h"

esp_err_t console_start(void);   // esp_console REPL on UART0 (devkit UART port), prompt "wt>"
