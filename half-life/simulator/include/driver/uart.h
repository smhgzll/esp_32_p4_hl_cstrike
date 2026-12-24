#pragma once
#include "freertos/FreeRTOS.h"
enum { UART_NUM_0 };
esp_err_t uart_driver_install(int port, int rx, int tx, int queue_size, void *queue, int flags);
int uart_read_bytes(int port, void *data, uint32_t size, TickType_t ticks);
int uart_write_bytes(int port, const void *data, size_t size);
