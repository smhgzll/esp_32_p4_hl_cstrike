#pragma once
#include "freertos/FreeRTOS.h"
typedef struct sim_sem *SemaphoreHandle_t;
SemaphoreHandle_t sim_sem_create(int count, int max, bool recursive);
#define xSemaphoreCreateBinary() sim_sem_create(0, 1, false)
#define xSemaphoreCreateMutex() sim_sem_create(1, 1, false)
#define xSemaphoreCreateRecursiveMutex() sim_sem_create(1, 1, true)
BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t sem);
#define xSemaphoreTakeRecursive xSemaphoreTake
#define xSemaphoreGiveRecursive xSemaphoreGive
void vSemaphoreDelete(SemaphoreHandle_t sem);
