#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32u5xx_hal.h"

/* ========================================================================== */
/* SELECT TEST ENGINE (0, 1, or 2) AND REBUILD:                               */
/*   0 = ENGINE_BAREMETAL_IT     : Simple RXNE interrupt + polling TX        */
/*   1 = ENGINE_BAREMETAL_GPDMA  : GPDMA1 Ch0..Ch3 Idle-Line RX + TX DMA      */
/*   2 = ENGINE_FREERTOS_GPDMA   : FreeRTOS CMSIS-RTOS v2 + GPDMA1 Idle-DMA   */
/* ========================================================================== */
#define ENGINE_BAREMETAL_IT      0
#define ENGINE_BAREMETAL_GPDMA   1
#define ENGINE_FREERTOS_GPDMA    2

#ifndef UART_TEST_ENGINE
#define UART_TEST_ENGINE         ENGINE_FREERTOS_GPDMA
#endif

/* Set 1 to run SMPS (when L201 is populated); 0 = safe LDO default */
#ifndef DMC_USE_SMPS_SUPPLY
#define DMC_USE_SMPS_SUPPLY      0
#endif

/* Set 1 to swap PC10/PC11 via UART CR2 SWAP if external USB-TTL TX/RX crossed */
#ifndef DMC_VCP_SWAP_TXRX
#define DMC_VCP_SWAP_TXRX        0
#endif

/* Master link: USART1 (PB6 TX -> TP304, PG10 RX <- TP305) */
#define MCC_UART_TX_GPIO_Port    GPIOB
#define MCC_UART_TX_Pin          GPIO_PIN_6
#define MCC_UART_RX_GPIO_Port    GPIOG
#define MCC_UART_RX_Pin          GPIO_PIN_10

/* VCP ST-Link / GUI monitor: UART4 (PC10 -> TP205 VCP_RX, PC11 -> TP206 VCP_TX) */
#define VCP_UART_GPIO_Port       GPIOC
#define VCP_PC10_Pin             GPIO_PIN_10
#define VCP_PC11_Pin             GPIO_PIN_11

/* Keep TCAN334 CAN transceiver in standby/shutdown (HIGH) */
#define CAN_STB_GPIO_Port        GPIOE
#define CAN_STB_Pin              GPIO_PIN_1
#define CAN_SHDN_GPIO_Port       GPIOE
#define CAN_SHDN_Pin             GPIO_PIN_3

void Error_Handler(void);

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
