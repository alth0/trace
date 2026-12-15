#pragma once

/** FreeRTOS task that receives the MT-07 engine CAN message in listen-only mode. */
void engine_can_run(void *arg);
