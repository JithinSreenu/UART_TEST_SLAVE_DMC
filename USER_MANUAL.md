# User Manual — `UART_TEST_SLAVE_DMC` (`EM04 DMC PCB`)

> Complete bench bring-up & troubleshooting manual for testing **Slave VCP (`UART4`)**, **Master Link (`USART1` `PB6/PG10`)**, **`GPDMA1`**, and **FreeRTOS** on the EM04 Damper Motor Card (`STM32U585ZIT6Q`).  
> Companion Master Repo: **https://github.com/JithinSreenu/UART_TEST_MASTER_BU585**

---

## 1. Before You Power & Flash

1. **Supply `SYS_LIVE` (`3.0 – 4.2 V`):** On `SlaveCard.pdf` Page 2 (*POWER TREE*), `U101 (+3.3V)` and `U103 (+3.3VA)` draw input power from **`SYS_LIVE`**, NOT from UART pins. Ensure `SYS_LIVE` is powered (verify `+3.30 V` on `TP207` vs `TP208 GND`).
2. **Verify `R303` and `R306` on PCBA (`SlaveCard.pdf` Page 5):**
   - `R303` = **`0 Ω`** (bridges `PB6 UART_TX` → `TP304 UTX_CANH`)
   - `R306` = **`0 Ω`** (bridges `PG10 UART_RX` ← `TP305 URX_CANL`)
   - `R301` & `R305` = **`NC`** (not soldered, isolating CAN)
3. **Wire the Slave ST-Link VCP (`TP201..TP209`):**
   - Connect `NRST`, `SWDIO`, `SWCLK`, `SWO`, `GND` (`TP201..TP204`, `TP208`).
   - Connect ST-Link **`VCP_RX`** → **`TP205`** (`PC10 UART4_TX`) and ST-Link **`VCP_TX`** → **`TP206`** (`PC11 UART4_RX`).
4. **Wire Master ↔ Slave (`TP304 / TP305 / TP303`):**
   - `DMC TP304` (`PB6 TX`) ──▶ `B-U585 Arduino D0` (`PD9 RX`)
   - `DMC TP305` (`PG10 RX`) ◀── `B-U585 Arduino D1` (`PD8 TX`)
   - `DMC TP303` (`GND`) ═══ `B-U585 GND`

---

## 2. Step-by-Step 3-Engine Progression Test

Test one layer at a time by flashing matching binaries from [`Prebuilt/`](Prebuilt) (or editing `#define UART_TEST_ENGINE` in [`Core/Inc/main.h`](Core/Inc/main.h) and building in STM32CubeIDE):

| Step | Engine Setting | Purpose | Success Criteria |
|---|---|---|---|
| **Step 1** | `0` (`ENGINE_BAREMETAL_IT`) | Proves clock, `SYS_LIVE`, `VDDIO2`, `R303`/`R306`, wires, and `TP205`/`TP206` | Slave VCP prints `alive=1s...`; both monitors show `PING` + `SLAVE_BEAT` + `SLAVE_ACK` |
| **Step 2** | `1` (`ENGINE_BAREMETAL_GPDMA`) | Proves `GPDMA1 Ch0..Ch3` Idle-Line RX + TX DMA (same DMA engine as production DMC) | Same clean `PING` / `SLAVE_ACK` traffic with `u1Err=0` |
| **Step 3** | `2` (`ENGINE_FREERTOS_GPDMA`) | Proves FreeRTOS CMSIS-RTOS v2 tasks + `TIM6` HAL timebase + `GPDMA1` together | Smooth 1 Hz pings + immediate `SLAVE_ACK` under RTOS scheduling |

### Building in STM32CubeIDE
1. `File → Open Projects from File System...` → select `UART_TEST_SLAVE_DMC`.
2. Edit [`Core/Inc/main.h`](Core/Inc/main.h):
   - `#define UART_TEST_ENGINE` → `0`, `1`, or `2`
   - `#define DMC_VCP_SWAP_TXRX` → `0` (or `1` if you wired an external USB-TTL adapter cross-over to `TP205`/`TP206`)
   - `#define DMC_USE_SMPS_SUPPLY` → `0` (LDO safe default; `1` to test SMPS with `L201`)
3. Build (`Ctrl+B`) and Run/Flash (`F11`).

---

## 3. Reading the Slave ST-Link Serial Monitor (`115200 8N1`)

Open the Slave ST-Link COM port in a terminal (`115200 baud, 8N1`):

- **Every 1 second:** Slave transmits `SLAVE_BEAT <n>` out `TP304/PB6` and prints:
  `[SLAVE VCP] alive=1s | u1Tx=... u1RxLines=... u1Err=0`
- **Whenever Master `PING <n>` arrives on `TP305/PG10`:** Slave prints:
  `[SLAVE RX <- TP305/PG10] PING <n>`
  `[SLAVE TX -> TP304/PB6] SLAVE_ACK: PING <n>`
- **Interactive commands:** Type `STATUS` + Enter to print engine/error counters (`VDDIO2=ON`), or type any message + Enter to send directly to Master!

---

## 4. Troubleshooting Checklist

| Symptom | Likely Cause | Fix |
|---|---|---|
| **Slave VCP window completely blank (`[SLAVE VCP] alive=...` never prints)** | (a) `SYS_LIVE` unpowered (`+3.3V` absent on `TP207`), OR (b) ST-Link VCP wires swapped on `TP205`/`TP206`, OR (c) MCU stuck in `Error_Handler()` | Measure `TP207` = `3.3 V`; verify ST-Link `VCP_RX -> TP205` & `VCP_TX -> TP206` (or set `DMC_VCP_SWAP_TXRX 1`); verify `R220/R219 = 0 Ω` |
| **Slave VCP prints `alive=1s`, `u1RxLines=0`, Master sees `SLAVE_BEAT` only** | Slave TX (`TP304`) works; **Master TX (`D1`) → Slave RX (`TP305/PG10`)** broken | Check jumper `D1 (PD8) -> TP305`; confirm `R306 = 0 Ω` soldered; verify `HAL_PWREx_EnableVddIO2()` is active |
| **Slave VCP prints `[SLAVE RX] PING 1`, but Master `rxLines=0`** | Master TX → Slave RX works; **Slave TX (`TP304/PB6`) → Master RX (`D0/PD9`)** broken | Check jumper `TP304 -> D0 (PD9)`; confirm `R303 = 0 Ω` soldered; remove anything in `B-U585 CN2` |
| **Engine `0` works, Engine `1` (`GPDMA`) fails** | DMA channel attribute/IRQ issue | Check `u1Err` in `STATUS`; verify `DMA_CHANNEL_NPRIV` and `GPDMA1_Channel0..3_IRQn` |
| **Garbage characters on VCP or `u1Err > 0`** | Missing common `GND` or wrong baud | Connect `GND` (`TP208`/`TP303` ↔ `B-U585 GND` ↔ ST-Link `GND`); confirm `115200 8N1` |
