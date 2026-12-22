// Gauge preview (sim/): FreeRTOS stand-in. Tasks are cooperative fibers on a simulated clock (sim.cpp): one
// task runs at a time and only gives way where it would block (vTaskDelay, twai_receive, ulTaskNotifyTake), so
// mutexes and critical sections never contend.
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef void (*TaskFunction_t)(void *);
typedef struct SimTask *TaskHandle_t;
typedef void *SemaphoreHandle_t;
typedef int portMUX_TYPE;

#define pdTRUE  1
#define pdFALSE 0
#define pdPASS  1
#define configTICK_RATE_HZ 1000
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portMAX_DELAY 0xFFFFFFFFu
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m)  ((void)(m))

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg,
                                   UBaseType_t prio, TaskHandle_t *handle, BaseType_t core);
void vTaskDelay(TickType_t ticks);
void vTaskDelete(TaskHandle_t task);
void xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);

SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t m);
