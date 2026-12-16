#include "main.h"

void HAL_MspInit(void)
{
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_RCC_SYSCFG_CLK_ENABLE();

  /* Critical on STM32U585: Port G (PG10 USART1_RX) requires VDDIO2! */
  HAL_PWREx_EnableVddA();
  HAL_PWREx_EnableVddIO2();

  HAL_NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_4);
}
