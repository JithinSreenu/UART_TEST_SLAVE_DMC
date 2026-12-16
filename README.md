# UART Link Test — Slave (`EM04 DMC STM32U585ZIT6Q`)

> **Paired Master Repo:** [`UART_TEST_MASTER_BU585`](https://github.com/JithinSreenu/UART_TEST_MASTER_BU585)  
> **Hardware Target:** EM04 Custom PCB — Damper Motor Card (**`STM32U585ZIT6Q`**, 160 MHz)  
> **Quick Guide:** [`USER_MANUAL.md`](USER_MANUAL.md) · **Prebuilt Binaries (All 3 Engines):** [`Prebuilt/`](Prebuilt)

Standalone diagnostic firmware for verifying **Slave ST-Link VCP (`UART4`)** + **Master Inter-Board UART (`USART1` on `PB6`/`PG10`)** + **`GPDMA1`** + **FreeRTOS CMSIS-RTOS v2** on the EM04 DMC board — with zero motor/ADC/sensor distractions.

---

## Companion Ecosystem Links

| Component | Repository |
|---|---|
| **UART Test — Slave `EM04 DMC` (This Repo)** | https://github.com/JithinSreenu/UART_TEST_SLAVE_DMC |
| **UART Test — Master `B-U585I-IOT02A`** | https://github.com/JithinSreenu/UART_TEST_MASTER_BU585 |
| **`EM04` Production Slave Firmware (`DMC`)** | https://github.com/JithinSreenu/Slave_Motor_Controller_V_0_1 |
| **`B-U585I-IOT02A` Bench Master Firmware** | https://github.com/JithinSreenu/SMT_LMB_BU585_FM_WARE_V_2_0 |
| **`EM04` Production Master Firmware (`MCC`)** | https://github.com/JithinSreenu/Master_Controller_V_0_1 |
| **Prosthetic Telemetry Studio `v1.4.6`** | https://github.com/JithinSreenu/Prosthetic_Telemetry_Studio_V1_4_6 |

---

## Three Switchable Test Engines (`Core/Inc/main.h`)

Edit `#define UART_TEST_ENGINE` in [`Core/Inc/main.h`](Core/Inc/main.h) (or flash directly from [`Prebuilt/`](Prebuilt)):

| `UART_TEST_ENGINE` | Mode | Architecture | Prebuilt Binary |
|---|---|---|---|
| **`0`** | `ENGINE_BAREMETAL_IT` | Minimal RXNE interrupt + polling TX (`TIM6` 1 ms tick) | `Prebuilt/UART_TEST_SLAVE_DMC_0_BareMetal_IT.*` |
| **`1`** | `ENGINE_BAREMETAL_GPDMA` | **`GPDMA1` Ch0..Ch3** (`HAL_UARTEx_ReceiveToIdle_DMA` + `HAL_UART_Transmit_DMA`) | `Prebuilt/UART_TEST_SLAVE_DMC_1_BareMetal_GPDMA.*` |
| **`2`** *(default)* | `ENGINE_FREERTOS_GPDMA` | **FreeRTOS CMSIS-RTOS v2** (`SlaveRxTask` + `SlaveBeatTask`) + **`GPDMA1` Idle-DMA** | `Prebuilt/UART_TEST_SLAVE_DMC_2_FreeRTOS_GPDMA.*` |

Additional hardware switches in [`Core/Inc/main.h`](Core/Inc/main.h):
- `DMC_USE_SMPS_SUPPLY` (`0` = safe `PWR_LDO_SUPPLY` default; `1` = `PWR_SMPS_SUPPLY` when `L201` populated)
- `DMC_VCP_SWAP_TXRX` (`0` = default `PC10 TX -> TP205 VCP_RX`, `PC11 RX <- TP206 VCP_TX`; `1` = hardware `UART CR2 SWAP` if USB-TTL TX/RX was crossed)

---

## Hardware Pinout & Wiring (`SlaveCard.pdf`, `115200 baud, 8N1`)

### 1. Slave ST-Link Debug + VCP Header (`TP201..TP209` — Page 1)
| DMC Pad | Net | Connected To Slave ST-Link / USB-UART |
|---|---|---|
| **`TP201..TP204`** | `NRST`, `SWDIO`, `SWCLK`, `SWO` | External ST-Link SWD header |
| **`TP205`** | `VCP_RX` (**`PC10`** = `UART4_TX`, `R220 = 0 Ω`) | ST-Link **`VCP_RX`** (or USB-TTL `RX`) |
| **`TP206`** | `VCP_TX` (**`PC11`** = `UART4_RX`, `R219 = 0 Ω`) | ST-Link **`VCP_TX`** (or USB-TTL `TX`) |
| **`TP208` / `TP209`** | `GND` | ST-Link `GND` |

### 2. Master ↔ Slave Link (`TP301..TP306` — Page 5 `MCC INTERFACE`)
| EM04 DMC Pad | Signal (`115200 8N1`) | Connected To **`B-U585I-IOT02A` (`CN13`)** | Connected To **`EM04 MCC`** |
|---|---|---|---|
| **`TP304`** (`UTX_CANH`) | **`PB6` `USART1_TX`** (`R303 = 0 Ω`) | Arduino **`D0`** (`PD9` `USART3_RX`) | **`PD6`** (`USART2_RX`) |
| **`TP305`** (`URX_CANL`) | **`PG10` `USART1_RX`** (`R306 = 0 Ω`, `VDDIO2`) | Arduino **`D1`** (`PD8` `USART3_TX`) | **`PD5`** (`USART2_TX`) |
| **`TP303`** (`GND`) | Logic Ground | Arduino **`GND`** | **`GND`** |
| **`TP301`** (`SYS_LIVE`) | Power Input (`3.0–4.2 V`) | External Supply (feeds `U101 +3.3V`) | System Power |

> **Critical STM32U5 Requirements Already Handled in Firmware:**  
> 1. **`HAL_PWREx_EnableVddIO2()`** is enabled at boot because `PG10` (`USART1_RX`) sits on Port G (`VDDIO2`).  
> 2. **`HAL_InitTick()`** runs on `TIM6` (`stm32u5xx_hal_timebase_tim.c`) so `HAL_Delay()` and `HAL_GetTick()` work identically in bare-metal and FreeRTOS builds without `SysTick` vector conflicts.  
> 3. **`CAN_STB` (`PE1`) & `CAN_SHDN` (`PE3`)** are driven HIGH so `TCAN334` stays disabled while `USART1` is active.

---

## GPDMA1 Channel Map (Modes `1` & `2`)

| Channel | Request | Direction | Purpose |
|---|---|---|---|
| `GPDMA1_Channel0` | `GPDMA1_REQUEST_USART1_TX` | Memory → Periph | Master link TX DMA (`PB6` → `TP304`) |
| `GPDMA1_Channel1` | `GPDMA1_REQUEST_USART1_RX` | Periph → Memory | Master link Idle-Line RX DMA (`PG10` ← `TP305`) |
| `GPDMA1_Channel2` | `GPDMA1_REQUEST_UART4_TX` | Memory → Periph | Slave ST-Link VCP TX DMA (`PC10` → `TP205`) |
| `GPDMA1_Channel3` | `GPDMA1_REQUEST_UART4_RX` | Periph → Memory | Slave ST-Link VCP Idle-Line RX DMA (`PC11` ← `TP206`) |

---

## Expected Slave ST-Link Serial Monitor Output

```text
====================================================
 UART TEST SLAVE (EM04 DMC) | Engine 2: FREERTOS_GPDMA (CMSIS-RTOS v2 + GPDMA1 Idle-DMA)
 Slave VCP   : UART4  (PC10->TP205 VCP_RX, PC11->TP206 VCP_TX @ 115200)
 Master Link : USART1 (PB6->TP304 TX, PG10->TP305 RX @ 115200)
 Type any text + Enter to send to Master (or STATUS)
====================================================
[SLAVE VCP] alive=1s | u1Tx=1 u1RxLines=0 u1Err=0
[SLAVE RX <- TP305/PG10] PING 1
[SLAVE TX -> TP304/PB6] SLAVE_ACK: PING 1
```

See **[`USER_MANUAL.md`](USER_MANUAL.md)** for full bring-up, VCP polarity troubleshooting, and fault diagnosis.
