/******************************************************************************
 * @file    main.c
 * @brief   3-Engine UART Link Test — EM04 DMC SLAVE (STM32U585ZIT6Q)
 *
 *  Selectable in Core/Inc/main.h (UART_TEST_ENGINE):
 *    0 = ENGINE_BAREMETAL_IT    (Simple RXNE ISR + polling TX)
 *    1 = ENGINE_BAREMETAL_GPDMA (GPDMA1 Ch0..3 Idle-Line RX DMA + TX DMA)
 *    2 = ENGINE_FREERTOS_GPDMA  (FreeRTOS CMSIS-RTOS v2 Tasks + GPDMA1)
 *
 *  Hardware Mapping:
 *    Slave ST-Link VCP : UART4  PC10 (TX -> TP205 VCP_RX), PC11 (RX <- TP206 VCP_TX)
 *    Master Link       : USART1 PB6  (TX -> TP304 UTX_CANH) -> Master D0 (PD9)
 *                               PG10 (RX <- TP305 URX_CANL) <- Master D1 (PD8)
 ******************************************************************************/
#include "main.h"
#include <stdio.h>
#include <string.h>

#if (UART_TEST_ENGINE == ENGINE_FREERTOS_GPDMA)
#include "cmsis_os2.h"
#endif

UART_HandleTypeDef huart1;
UART_HandleTypeDef huart4;
DMA_HandleTypeDef  hdma_usart1_tx;
DMA_HandleTypeDef  hdma_usart1_rx;
DMA_HandleTypeDef  hdma_uart4_tx;
DMA_HandleTypeDef  hdma_uart4_rx;

#define RX_RING_SIZE 512U
#define DMA_RX_CHUNK 128U

static volatile uint8_t  u1_ring[RX_RING_SIZE];
static volatile uint16_t u1_head = 0U, u1_tail = 0U;

static volatile uint8_t  u4_ring[RX_RING_SIZE];
static volatile uint16_t u4_head = 0U, u4_tail = 0U;

#if (UART_TEST_ENGINE != ENGINE_BAREMETAL_IT)
static uint8_t u1_rx_dma[DMA_RX_CHUNK];
static uint8_t u4_rx_dma[DMA_RX_CHUNK];
static uint8_t u1_tx_dma[256];
static uint8_t u4_tx_dma[256];
static volatile uint8_t g_u1_rearm = 0U;
static volatile uint8_t g_u4_rearm = 0U;
#endif

volatile uint32_t g_u1_err = 0U;
volatile uint32_t g_u4_err = 0U;

static uint32_t g_u1_tx_cnt   = 0U;
static uint32_t g_u1_rx_lines = 0U;

void SystemClock_Config(void);
static void SystemPower_Config(void);
static void MX_GPIO_Init(void);
static void MX_GPDMA1_Init(void);
static void MX_USART1_Init(void);
static void MX_UART4_Init(void);

void U1_ISR_PushByte(uint8_t b)
{
  uint16_t nxt = (uint16_t)((u1_head + 1U) % RX_RING_SIZE);
  if (nxt != u1_tail) { u1_ring[u1_head] = b; u1_head = nxt; }
}

void U4_ISR_PushByte(uint8_t b)
{
  uint16_t nxt = (uint16_t)((u4_head + 1U) % RX_RING_SIZE);
  if (nxt != u4_tail) { u4_ring[u4_head] = b; u4_head = nxt; }
}

static int pop_byte(volatile uint8_t *ring, volatile uint16_t *head, volatile uint16_t *tail, uint8_t *out)
{
  if (*tail == *head) return 0;
  *out = ring[*tail];
  *tail = (uint16_t)((*tail + 1U) % RX_RING_SIZE);
  return 1;
}

static void delay_ms(uint32_t ms)
{
#if (UART_TEST_ENGINE == ENGINE_FREERTOS_GPDMA)
  if (osKernelGetState() == osKernelRunning) { osDelay(ms); return; }
#endif
  HAL_Delay(ms);
}

static void send_vcp(const char *s)
{
  uint16_t len = (uint16_t)strlen(s);
  if (len == 0U) return;
#if (UART_TEST_ENGINE == ENGINE_BAREMETAL_IT)
  HAL_UART_Transmit(&huart4, (uint8_t *)s, len, 100);
#else
  if (len > sizeof(u4_tx_dma)) len = sizeof(u4_tx_dma);
  uint32_t t0 = HAL_GetTick();
  while (HAL_UART_GetState(&huart4) & HAL_UART_STATE_BUSY_TX)
  {
    if ((HAL_GetTick() - t0) > 25U) return;
  }
  memcpy(u4_tx_dma, s, len);
  (void)HAL_UART_Transmit_DMA(&huart4, u4_tx_dma, len);
#endif
}

static void send_master(const char *s)
{
  uint16_t len = (uint16_t)strlen(s);
  if (len == 0U) return;
#if (UART_TEST_ENGINE == ENGINE_BAREMETAL_IT)
  HAL_UART_Transmit(&huart1, (uint8_t *)s, len, 100);
#else
  if (len > sizeof(u1_tx_dma)) len = sizeof(u1_tx_dma);
  uint32_t t0 = HAL_GetTick();
  while (HAL_UART_GetState(&huart1) & HAL_UART_STATE_BUSY_TX)
  {
    if ((HAL_GetTick() - t0) > 25U) return;
  }
  memcpy(u1_tx_dma, s, len);
  (void)HAL_UART_Transmit_DMA(&huart1, u1_tx_dma, len);
#endif
}

static const char *engine_name(void)
{
#if (UART_TEST_ENGINE == ENGINE_BAREMETAL_IT)
  return "0: BAREMETAL_IT (RXNE ISR)";
#elif (UART_TEST_ENGINE == ENGINE_BAREMETAL_GPDMA)
  return "1: BAREMETAL_GPDMA (GPDMA1 Ch0..3 Idle-DMA)";
#else
  return "2: FREERTOS_GPDMA (CMSIS-RTOS v2 + GPDMA1 Idle-DMA)";
#endif
}

static void print_banner(void)
{
  char line[140];
  send_vcp("\r\n====================================================\r\n");
  snprintf(line, sizeof(line), " UART TEST SLAVE (EM04 DMC) | Engine %s\r\n", engine_name());
  send_vcp(line);
  delay_ms(5);
  send_vcp(" Slave VCP   : UART4  (PC10->TP205 VCP_RX, PC11->TP206 VCP_TX @ 115200)\r\n");
  delay_ms(5);
  send_vcp(" Master Link : USART1 (PB6->TP304 TX, PG10->TP305 RX @ 115200)\r\n");
  delay_ms(5);
  send_vcp(" Type any text + Enter to send to Master (or STATUS)\r\n");
  delay_ms(5);
  send_vcp("====================================================\r\n");
}

static void start_uart_rx(void)
{
#if (UART_TEST_ENGINE == ENGINE_BAREMETAL_IT)
  __HAL_UART_ENABLE_IT(&huart4, UART_IT_RXNE);
  __HAL_UART_ENABLE_IT(&huart4, UART_IT_ERR);
  __HAL_UART_ENABLE_IT(&huart1, UART_IT_RXNE);
  __HAL_UART_ENABLE_IT(&huart1, UART_IT_ERR);
#else
  if (HAL_UARTEx_ReceiveToIdle_DMA(&huart4, u4_rx_dma, DMA_RX_CHUNK) == HAL_OK)
  {
    if (huart4.hdmarx) __HAL_DMA_DISABLE_IT(huart4.hdmarx, DMA_IT_HT);
  }
  else { g_u4_rearm = 1U; }

  if (HAL_UARTEx_ReceiveToIdle_DMA(&huart1, u1_rx_dma, DMA_RX_CHUNK) == HAL_OK)
  {
    if (huart1.hdmarx) __HAL_DMA_DISABLE_IT(huart1.hdmarx, DMA_IT_HT);
  }
  else { g_u1_rearm = 1U; }
#endif
}

static void service_dma_rearm(void)
{
#if (UART_TEST_ENGINE != ENGINE_BAREMETAL_IT)
  if (g_u4_rearm)
  {
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart4, u4_rx_dma, DMA_RX_CHUNK) == HAL_OK)
    {
      if (huart4.hdmarx) __HAL_DMA_DISABLE_IT(huart4.hdmarx, DMA_IT_HT);
      g_u4_rearm = 0U;
    }
  }
  if (g_u1_rearm)
  {
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart1, u1_rx_dma, DMA_RX_CHUNK) == HAL_OK)
    {
      if (huart1.hdmarx) __HAL_DMA_DISABLE_IT(huart1.hdmarx, DMA_IT_HT);
      g_u1_rearm = 0U;
    }
  }
#endif
}

static void process_rx_streams(void)
{
  static char u1_line[128];
  static uint16_t u1_len = 0U;
  static char u4_line[128];
  static uint16_t u4_len = 0U;
  char msg[192];
  uint8_t ch;

  service_dma_rearm();

  /* 1. Drain Master -> Slave bytes (USART1 PG10 / TP305) */
  while (pop_byte(u1_ring, &u1_head, &u1_tail, &ch))
  {
    if (ch == '\r' || ch == '\n')
    {
      if (u1_len > 0U)
      {
        u1_line[u1_len] = '\0';
        g_u1_rx_lines++;

        snprintf(msg, sizeof(msg), "[SLAVE RX <- TP305/PG10] %s\r\n", u1_line);
        send_vcp(msg);
        delay_ms(2);

        snprintf(msg, sizeof(msg), "SLAVE_ACK: %s\r\n", u1_line);
        send_master(msg);
        g_u1_tx_cnt++;

        snprintf(msg, sizeof(msg), "[SLAVE TX -> TP304/PB6] SLAVE_ACK: %s\r\n", u1_line);
        send_vcp(msg);
        u1_len = 0U;
      }
    }
    else if (u1_len < (sizeof(u1_line) - 1U))
    {
      u1_line[u1_len++] = (char)ch;
    }
  }

  /* 2. Drain Slave VCP commands (UART4 PC11 / TP206) */
  while (pop_byte(u4_ring, &u4_head, &u4_tail, &ch))
  {
    if (ch == '\r' || ch == '\n')
    {
      if (u4_len > 0U)
      {
        u4_line[u4_len] = '\0';
        if (strcmp(u4_line, "STATUS") == 0 || strcmp(u4_line, "status") == 0 || strcmp(u4_line, "?") == 0)
        {
          snprintf(msg, sizeof(msg),
                   "[SLAVE STAT] engine=%s | u1Tx=%lu u1RxLines=%lu u1Err=%lu u4Err=%lu VDDIO2=ON\r\n",
                   engine_name(),
                   (unsigned long)g_u1_tx_cnt, (unsigned long)g_u1_rx_lines,
                   (unsigned long)g_u1_err, (unsigned long)g_u4_err);
          send_vcp(msg);
        }
        else
        {
          snprintf(msg, sizeof(msg), "%s\r\n", u4_line);
          send_master(msg);
          g_u1_tx_cnt++;
          snprintf(msg, sizeof(msg), "[VCP -> TP304/PB6 TX] %s\r\n", u4_line);
          send_vcp(msg);
        }
        u4_len = 0U;
      }
    }
    else if (u4_len < (sizeof(u4_line) - 1U))
    {
      u4_line[u4_len++] = (char)ch;
    }
  }
}

static void send_periodic_beat(uint32_t seq)
{
  char msg[192];

  snprintf(msg, sizeof(msg), "SLAVE_BEAT %lu\r\n", (unsigned long)seq);
  send_master(msg);
  g_u1_tx_cnt++;

  snprintf(msg, sizeof(msg),
           "[SLAVE VCP] alive=%lus | u1Tx=%lu u1RxLines=%lu u1Err=%lu\r\n",
           (unsigned long)seq, (unsigned long)g_u1_tx_cnt,
           (unsigned long)g_u1_rx_lines, (unsigned long)g_u1_err);
  send_vcp(msg);
}

#if (UART_TEST_ENGINE == ENGINE_FREERTOS_GPDMA)
static void RxTask(void *arg)
{
  (void)arg;
  print_banner();
  for (;;)
  {
    process_rx_streams();
    osDelay(5);
  }
}

static void BeatTask(void *arg)
{
  (void)arg;
  uint32_t seq = 1U;
  osDelay(50);
  for (;;)
  {
    send_periodic_beat(seq++);
    osDelay(1000);
  }
}
#endif

int main(void)
{
  HAL_Init();
  SystemPower_Config();
  SystemClock_Config();

  __HAL_RCC_PWR_CLK_ENABLE();
  HAL_PWREx_EnableVddA();
  HAL_PWREx_EnableVddIO2();

  MX_GPIO_Init();
  MX_GPDMA1_Init();
  MX_UART4_Init();
  MX_USART1_Init();
  start_uart_rx();

#if (UART_TEST_ENGINE == ENGINE_FREERTOS_GPDMA)
  osKernelInitialize();
  const osThreadAttr_t rxAttr   = { .name = "SlaveRxTask",   .stack_size = 2048, .priority = osPriorityNormal };
  const osThreadAttr_t beatAttr = { .name = "SlaveBeatTask", .stack_size = 2048, .priority = osPriorityBelowNormal };
  (void)osThreadNew(RxTask,   NULL, &rxAttr);
  (void)osThreadNew(BeatTask, NULL, &beatAttr);
  osKernelStart();
  while (1) {}
#else
  print_banner();
  uint32_t last_beat = HAL_GetTick();
  uint32_t seq = 1U;
  while (1)
  {
    process_rx_streams();
    if ((HAL_GetTick() - last_beat) >= 1000U)
    {
      last_beat = HAL_GetTick();
      send_periodic_beat(seq++);
    }
  }
#endif
}

#if (UART_TEST_ENGINE != ENGINE_BAREMETAL_IT)
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
  if (huart->Instance == USART1)
  {
    for (uint16_t i = 0U; i < Size; i++) U1_ISR_PushByte(u1_rx_dma[i]);
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart1, u1_rx_dma, DMA_RX_CHUNK) == HAL_OK)
    {
      if (huart1.hdmarx) __HAL_DMA_DISABLE_IT(huart1.hdmarx, DMA_IT_HT);
    }
    else { g_u1_rearm = 1U; }
  }
  else if (huart->Instance == UART4)
  {
    for (uint16_t i = 0U; i < Size; i++) U4_ISR_PushByte(u4_rx_dma[i]);
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart4, u4_rx_dma, DMA_RX_CHUNK) == HAL_OK)
    {
      if (huart4.hdmarx) __HAL_DMA_DISABLE_IT(huart4.hdmarx, DMA_IT_HT);
    }
    else { g_u4_rearm = 1U; }
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  __HAL_UART_CLEAR_OREFLAG(huart);
  __HAL_UART_CLEAR_FEFLAG(huart);
  __HAL_UART_CLEAR_NEFLAG(huart);
  if (huart->Instance == USART1)     { g_u1_err++; g_u1_rearm = 1U; }
  else if (huart->Instance == UART4) { g_u4_err++; g_u4_rearm = 1U; }
}
#endif

#if (UART_TEST_ENGINE != ENGINE_BAREMETAL_IT)
static void dma_init_ch(DMA_HandleTypeDef *hdma, DMA_Channel_TypeDef *inst,
                        uint32_t req, uint32_t dir)
{
  hdma->State                       = HAL_DMA_STATE_RESET;
  hdma->Instance                    = inst;
  hdma->Init.Request                = req;
  hdma->Init.BlkHWRequest           = DMA_BREQ_SINGLE_BURST;
  hdma->Init.Direction              = dir;
  hdma->Init.SrcInc                 = (dir == DMA_MEMORY_TO_PERIPH) ? DMA_SINC_INCREMENTED : DMA_SINC_FIXED;
  hdma->Init.DestInc                = (dir == DMA_MEMORY_TO_PERIPH) ? DMA_DINC_FIXED       : DMA_DINC_INCREMENTED;
  hdma->Init.SrcDataWidth           = DMA_SRC_DATAWIDTH_BYTE;
  hdma->Init.DestDataWidth          = DMA_DEST_DATAWIDTH_BYTE;
  hdma->Init.SrcBurstLength         = 1;
  hdma->Init.DestBurstLength        = 1;
  hdma->Init.TransferAllocatedPort  = DMA_SRC_ALLOCATED_PORT0 | DMA_DEST_ALLOCATED_PORT0;
  hdma->Init.TransferEventMode      = DMA_TCEM_BLOCK_TRANSFER;
  hdma->Init.Mode                   = DMA_NORMAL;
  hdma->Init.Priority               = DMA_LOW_PRIORITY_LOW_WEIGHT;
  if (HAL_DMA_Init(hdma) != HAL_OK) Error_Handler();
  if (HAL_DMA_ConfigChannelAttributes(hdma, DMA_CHANNEL_NPRIV) != HAL_OK) Error_Handler();
  __HAL_DMA_CLEAR_FLAG(hdma, DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE | DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP | DMA_FLAG_TO);
}
#endif

void HAL_UART_MspInit(UART_HandleTypeDef *huart)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  if (huart->Instance == USART1)
  {
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWREx_EnableVddIO2();

    PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USART1;
    PeriphClkInit.Usart1ClockSelection = RCC_USART1CLKSOURCE_PCLK2;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK) Error_Handler();

    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();

    GPIO_InitStruct.Pin       = MCC_UART_TX_Pin;
    GPIO_InitStruct.Mode      = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull      = GPIO_NOPULL;
    GPIO_InitStruct.Speed     = GPIO_SPEED_FREQ_LOW;
    GPIO_InitStruct.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(MCC_UART_TX_GPIO_Port, &GPIO_InitStruct);

    GPIO_InitStruct.Pin  = MCC_UART_RX_Pin;
    GPIO_InitStruct.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(MCC_UART_RX_GPIO_Port, &GPIO_InitStruct);

#if (UART_TEST_ENGINE != ENGINE_BAREMETAL_IT)
    dma_init_ch(&hdma_usart1_tx, GPDMA1_Channel0, GPDMA1_REQUEST_USART1_TX, DMA_MEMORY_TO_PERIPH);
    __HAL_LINKDMA(huart, hdmatx, hdma_usart1_tx);
    dma_init_ch(&hdma_usart1_rx, GPDMA1_Channel1, GPDMA1_REQUEST_USART1_RX, DMA_PERIPH_TO_MEMORY);
    __HAL_LINKDMA(huart, hdmarx, hdma_usart1_rx);
    HAL_NVIC_SetPriority(GPDMA1_Channel0_IRQn, 5, 0);
    HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel0_IRQn);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel0_IRQn);
    HAL_NVIC_SetPriority(GPDMA1_Channel1_IRQn, 5, 0);
    HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel1_IRQn);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel1_IRQn);
#endif
    HAL_NVIC_SetPriority(USART1_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
  }
  else if (huart->Instance == UART4)
  {
    PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_UART4;
    PeriphClkInit.Uart4ClockSelection  = RCC_UART4CLKSOURCE_PCLK1;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK) Error_Handler();

    __HAL_RCC_UART4_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    GPIO_InitStruct.Pin       = VCP_PC10_Pin | VCP_PC11_Pin;
    GPIO_InitStruct.Mode      = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull      = GPIO_PULLUP;
    GPIO_InitStruct.Speed     = GPIO_SPEED_FREQ_LOW;
    GPIO_InitStruct.Alternate = GPIO_AF8_UART4;
    HAL_GPIO_Init(VCP_UART_GPIO_Port, &GPIO_InitStruct);

#if (UART_TEST_ENGINE != ENGINE_BAREMETAL_IT)
    dma_init_ch(&hdma_uart4_tx, GPDMA1_Channel2, GPDMA1_REQUEST_UART4_TX, DMA_MEMORY_TO_PERIPH);
    __HAL_LINKDMA(huart, hdmatx, hdma_uart4_tx);
    dma_init_ch(&hdma_uart4_rx, GPDMA1_Channel3, GPDMA1_REQUEST_UART4_RX, DMA_PERIPH_TO_MEMORY);
    __HAL_LINKDMA(huart, hdmarx, hdma_uart4_rx);
    HAL_NVIC_SetPriority(GPDMA1_Channel2_IRQn, 5, 0);
    HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel2_IRQn);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel2_IRQn);
    HAL_NVIC_SetPriority(GPDMA1_Channel3_IRQn, 5, 0);
    HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel3_IRQn);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel3_IRQn);
#endif
    HAL_NVIC_SetPriority(UART4_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(UART4_IRQn);
  }
}

static void MX_GPDMA1_Init(void)
{
  __HAL_RCC_GPDMA1_CLK_ENABLE();
}

static void MX_USART1_Init(void)
{
  huart1.Instance                    = USART1;
  huart1.Init.BaudRate               = 115200;
  huart1.Init.WordLength             = UART_WORDLENGTH_8B;
  huart1.Init.StopBits               = UART_STOPBITS_1;
  huart1.Init.Parity                 = UART_PARITY_NONE;
  huart1.Init.Mode                   = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl              = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling           = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling         = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.Init.ClockPrescaler         = UART_PRESCALER_DIV1;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK) Error_Handler();
}

static void MX_UART4_Init(void)
{
  huart4.Instance            = UART4;
  huart4.Init.BaudRate       = 115200;
  huart4.Init.WordLength     = UART_WORDLENGTH_8B;
  huart4.Init.StopBits       = UART_STOPBITS_1;
  huart4.Init.Parity         = UART_PARITY_NONE;
  huart4.Init.Mode           = UART_MODE_TX_RX;
  huart4.Init.HwFlowCtl      = UART_HWCONTROL_NONE;
  huart4.Init.OverSampling   = UART_OVERSAMPLING_16;
  huart4.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart4.Init.ClockPrescaler = UART_PRESCALER_DIV1;
#if DMC_VCP_SWAP_TXRX
  huart4.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_SWAP_INIT;
  huart4.AdvancedInit.Swap           = UART_ADVFEATURE_SWAP_ENABLE;
#else
  huart4.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
#endif
  if (HAL_UART_Init(&huart4) != HAL_OK) Error_Handler();
}

static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  __HAL_RCC_GPIOE_CLK_ENABLE();

  HAL_GPIO_WritePin(CAN_STB_GPIO_Port,  CAN_STB_Pin,  GPIO_PIN_SET);
  HAL_GPIO_WritePin(CAN_SHDN_GPIO_Port, CAN_SHDN_Pin, GPIO_PIN_SET);
  GPIO_InitStruct.Pin   = CAN_STB_Pin | CAN_SHDN_Pin;
  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);
}

static void SystemPower_Config(void)
{
#if DMC_USE_SMPS_SUPPLY
  if (HAL_PWREx_ConfigSupply(PWR_SMPS_SUPPLY) != HAL_OK) Error_Handler();
#else
  if (HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY) != HAL_OK) Error_Handler();
#endif
}

void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK) Error_Handler();

  RCC_OscInitStruct.OscillatorType      = RCC_OSCILLATORTYPE_MSI;
  RCC_OscInitStruct.MSIState            = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = RCC_MSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.MSIClockRange       = RCC_MSIRANGE_4;
  RCC_OscInitStruct.PLL.PLLState        = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource       = RCC_PLLSOURCE_MSI;
  RCC_OscInitStruct.PLL.PLLMBOOST       = RCC_PLLMBOOST_DIV1;
  RCC_OscInitStruct.PLL.PLLM            = 1;
  RCC_OscInitStruct.PLL.PLLN            = 80;
  RCC_OscInitStruct.PLL.PLLP            = 2;
  RCC_OscInitStruct.PLL.PLLQ            = 2;
  RCC_OscInitStruct.PLL.PLLR            = 2;
  RCC_OscInitStruct.PLL.PLLRGE          = RCC_PLLVCIRANGE_0;
  RCC_OscInitStruct.PLL.PLLFRACN        = 0;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) Error_Handler();

  RCC_ClkInitStruct.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                                   | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2
                                   | RCC_CLOCKTYPE_PCLK3;
  RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK) Error_Handler();
}

void Error_Handler(void)
{
  __disable_irq();
  while (1) {}
}
