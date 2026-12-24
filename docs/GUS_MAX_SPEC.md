# Gravis Ultrasound MAX (GF1 + CS4231A) 硬體規格與 HX-DOS-X 整合藍圖

> **狀態**：設計定案前規格基準（Milestone 2 實作依據；尚未撰寫驅動程式碼）  
> **目標實機**：Pentium III 500MHz (Katmai, MMX + **SSE1 Only，嚴禁 SSE2**)、384MB RAM、Gravis Ultrasound MAX (GF1 + CS4231A + 1MB DRAM)  
> **自動化 CI 環境**：QEMU 11.2.0 (`-device gus,iobase=0x240,irq=7,dma=3,freq=44100`)

---

## 1. 文件目的與權威資料來源（Zero-Guesswork Matrix）

本文件為 **HX-DOS-X Milestone 2** 的零猜測硬體與軟體整合規格，涵蓋：

- `SB16.DLL` 升級為統一音訊 HAL（Real GUS MAX / QEMU GF1 / SB16 Fallback）
- GF1 硬體波表 General MIDI（`.PAT` / `GF1PATCH110`）
- `DSOUND.DLL` Pentium III Katmai **SSE1** 64 聲道混音器

所有暫存器位址、位元遮罩、時序延遲與結構體欄位皆已直接核對以下權威原始碼（存放於外部參考目錄 `C:\Coding\DOScode\refs\gus\`，**不會**混入 `HX-DOS-X` 儲存庫以維持與上游 `HX-DOS-CMake` 容易合併）：

| 來源類別 | 本地路徑 | 核對檔案與用途 |
| :--- | :--- | :--- |
| **Gravis Official SDK v2.22** | `C:\Coding\DOScode\refs\gus\Annotated-GUSDK\` | `incs/codec.h`（CS4231 暫存器與位元定義）<br>`incs/gf1hware.h`（GF1 埠位與暫存器常數）<br>`incs/patch.h`（`GF1PATCH110` `.PAT` 格式結構）<br>`reference/2-Hardware.md`（I/O map、latch、`MAXCNTRLPORT`、volume ramp）<br>`src/init.c`（`UltraProbe` / `UltraPing` / `UltraSetInterface`）<br>`src/vocfreq.c`（14..32 voice 頻率表與 `FC` 公式）<br>`src/size.c`（`UltraSizeDram` 非破壞性偵測）<br>`utility/config.c`, `utility/config16.c`（`ULTRASND` / `ULTRA16` 解析） |
| **Linux ALSA Upstream** | `C:\Coding\DOScode\refs\gus\linux-alsa\` | `gusmax.c`（GUS MAX 雙晶片初始化、`AUX1` 路由、共用 IRQ/DMA）<br>`gus_main.c`（板卡版本偵測、latch 設定、`BOARDVERSION`）<br>`gus_io.c`（`snd_gf1_delay`、16-bit 位址轉換、`__snd_gf1_ctrl_stop`）<br>`gus_reset.c`（GF1 reset 與安全關機序列）<br>`gus_dma.c`, `gus_dram.c`, `gus_irq.c`, `gus_volume.c`（DRAM DMA/PIO、IRQ 分派、對數音量）<br>`gus.h`, `wss.h`, `wss_lib.c`（CS4231A `MODE 2` 偵測、MCE、`freq_bits`、`snd_wss_original_image`、fast format switch） |
| **QEMU 11.2.0 Source** | `C:\Coding\DOScode\refs\gus\qemu-gus\` | `gus.c`（QEMU portio 映射、預設 `iobase=0x240, irq=7, dma=3, freq=44100`）<br>`gusemu.h`, `gusemu_hal.c`, `gusemu_mixer.c`（**`0x4C` write-only 陷阱**、Pan/Reset 行為） |
| **Gravis Win95 Driver v1.1 (`gf195v11`)** | `C:\Coding\DOScode\refs\gus\gf195v11\` | `ULTRASND.DRV`（16-bit NE，透過 Ghidra 12.1.4 headless 反編譯：共 371 函式、66 個 I/O 埠函式）<br>`ULTRASND.INF`（`[MAX.LC1..LC5]` 資源與 `3XC-3XF` 配置驗證） |
| **HX-DOS-X 現有程式碼** | `C:\Coding\DOScode\HX-DOS-X\` | `Include/SB16.INC`, `Src/SB16/SB16.DEF`（14 個匯出 API）<br>`SrcEmu/WINMM/MIDIOUT.ASM`（第 446 行上游 bug）<br>`SrcEmu/WINMM/WAVEOUT.ASM`, `SrcEmu/DSOUND/*` |

> [!NOTE]
> 已完成與官方 Gravis Win95 v1.1 驅動（`ULTRASND.DRV`）的交叉核對；因 `rea@6.8.0` 外層暫不支援舊式 `NE`/`LE` 封裝，本次直接呼叫其底層 Ghidra 12.1.4 headless 引擎完成分析，關鍵修正與未文件化硬體細節已併入 §4.1、§5、§6.4 與 §8。

---

## 2. 雙晶片架構與資源切分策略

系統啟動時依序偵測硬體，亦支援環境變數覆寫：`HX_AUDIO=auto|gusmax|gus|sb16|none`。

### 2.1 三種執行模式對照

| 項目 | 模式 A：Real GUS MAX (`gusmax`) | 模式 B：QEMU `-device gus` / GUS Classic (`gus`) | 模式 C：SB16 Fallback (`sb16`) |
| :--- | :--- | :--- | :--- |
| **偵測條件** | GF1 DRAM probe 成功 **且** `BOARDVERSION` (`7X6`) 為 `0x0A..0x0B` **且** CS4231A probe 成功 | GF1 DRAM probe 成功，無 CS4231A（`7X6` 為 `0xFF` 或 `0x05..0x09`） | 無 GF1 或 `HX_AUDIO=sb16`，使用 `BLASTER` |
| **PCM 引擎** (`WINMM waveOut` + `DSOUND`) | **CS4231A Codec** (`3XC..3XF`)，ISA DMA 播放 | **GF1 Voices 0–1**（Stereo L/R，Pan 0 / 15）+ 32KB DRAM ring buffer（Bank 0） | 既有 HX-DOS SB16 路徑 |
| **MIDI 引擎** (`WINMM midiOut`/`midiStream`) | **GF1 完整 14–32 voices + 1MB DRAM**（100% 專供 `.PAT` 硬體波表） | **GF1 Voices 2–13**（12 voices @ 44.1kHz）+ ~992KB DRAM（無 `.PAT` 時啟用內建波形 fallback） | 既有 SB16/MPU-401 路徑 |
| **類比混音路徑** | GF1 類比輸出接至 CS4231A **`AUX1`** (`I02`/`I03`)，與 DAC 混音後輸出 | GF1 內部混音直接輸出 | SB16 Mixer |
| **環境變數** | `ULTRASND` + `ULTRA16` (`type == 1`) | `ULTRASND`（預設 `240,3,3,7,7` 對應 QEMU） | `BLASTER` |

### 2.2 環境變數與資源映射（`utility/config.c`, `utility/config16.c`）

- **`ULTRASND=<base>,<dram_dma>,<adc_dma>,<gf1_irq>,<midi_irq>`**
  - 例：`SET ULTRASND=220,1,3,11,5`（Dual-DMA）或 `SET ULTRASND=220,5,7,11,5`（16-bit Dual-DMA）或 `SET ULTRASND=220,1,1,11,5`（Single-DMA）。
  - 預設值（未設定時）：`base=0x220, dram_dma=1, adc_dma=1, gf1_irq=11, midi_irq=5`。
- **`ULTRA16=<codec_base>,<play_dma>,<irq>,<type>,<cdrom_base>`**
  - 當 `type == 1`（**UltraMax**）：Codec 與 GF1 共用板載資源：
    - `codec_rec_dma = dram_dma`（ALSA `dma1`）
    - `codec_play_dma = adc_dma`（ALSA `dma2`）
    - `codec_irq = gf1_irq`
  - **Dual-DMA（`dram_dma != adc_dma`）**：CS4231A 播放獨佔 `adc_dma (dma2)`，GF1 DRAM DMA 獨佔 `dram_dma (dma1)`，可**零衝突並行**進行 PCM 播放與 `.PAT` DMA 上傳。
  - **Single-DMA（`dram_dma == adc_dma`）**：CS4231A 播放獨佔該共用 DMA 通道並設定 `IFACE_CTRL.SINGLE_DMA (0x04)`；此時 GF1 `.PAT` 上傳**一律改用 PIO POKE**（`0x43`/`0x44`/`3X7`），嚴禁觸發 GF1 DMA 以避免匯流排競爭。
  - **共用 IRQ**：GUS MAX 的 CS4231A IRQ 與 GF1 IRQ 接在同一個 `gf1_irq` 上。該 IRQ 的單一 ISR **必須同時輪詢**：
    1. `inb(codec_base + 2) & 0x01`（`CODEC_INT`）
    2. `inb(base + 0x006)`（`GF1_IRQ_STAT`）

### 2.3 資料流與混音架構

```mermaid
flowchart LR
    WINMM["WINMM.DLL\n(waveOut / midiOut)"] --> SB16["SB16.DLL\nUnified Audio HAL\n(14 exports)"]
    DSOUND["DSOUND.DLL\nKatmai SSE1\n64-ch Mixer"] --> SB16
    SB16 -->|"PCM Stream\n(ISA DMA)"| CS4231["CS4231A Codec\n3XC..3XF (DAC)"]
    SB16 -->|"MIDI Events\n(.PAT / 1MB DRAM)"| GF1["GF1 ASIC\n3X0..3X7\n(14-32 Voices)"]
    GF1 -->|"Analog Synth\n(AUX1: I02/I03!)"| CS4231
    CS4231 -->|"Master Out\n(I06/I07)"| SPK["Speaker / Line Out"]
```

---

## 3. 完整 I/O 埠位對照表（Real GUS MAX vs QEMU 11.2.0）

以 `base = 2X0`（實機常見 `0x220`；QEMU 預設 `0x240`）為基準：

| 相對偏移 | 傳統標記 | 方向 | 暫存器名稱 | 功能與重要位元 | QEMU 11.2.0 (`gus.c`) |
| :--- | :--- | :---: | :--- | :--- | :--- |
| `base+0x000` | `2X0` | W | `MIXCNTRLREG` / `GF1_MIX_CTRL` | bit0=LineIn(0啟用), bit1=DAC Out(0啟用), bit2=MicIn(1啟用), bit3=GF1 IRQ/Latch 啟用, bit5=MIDI loopback, bit6=0選DMA latch / 1選IRQ latch | **W only** (`gus_portio_list1`) |
| `base+0x006` | `2X6` | R | `GF1_IRQ_STAT` | `0x01` MIDI TX, `0x02` MIDI RX, `0x04` Timer1, `0x08` Timer2, `0x20` Wavetable, `0x40` Volume Ramp, `0x80` DMA TC | R/W 已映射 |
| `base+0x008` | `2X8` | R/W | `GF1_TIMER_CTRL` | AdLib 相容計時器控制 | 已映射 |
| `base+0x009` | `2X9` | W | `GF1_TIMER_DATA` | AdLib 相容計時器資料（`0x04` 指令） | 已映射 |
| `base+0x00B` | `2XB` | W | `IRQDMACNTRLREG` | 依 `2X0` bit6 與 `2XF` 選擇 IRQ / DMA latch | 已映射 |
| `base+0x00F` | `2XF` | R/W | `REGCNTRLS` (Rev 3.4+) | `0`=IRQ/DMA latch, `5`=清除上電 IRQ, `6`=Jumper reg；讀取 `7X6` 前寫入 `0x20`（ALSA `gus_main.c`） | 落在 `0x006..0x00F` |
| `base+0x100` | `3X0` | R/W | `GF1_MIDI_CTRL` (W) / Status (R) | 6850 UART 相容 MIDI 控制/狀態 | 已映射（另經 `portio_list2` 映射 `(port+0x100)&0xF00` +0..1） |
| `base+0x101` | `3X1` | R/W | `GF1_MIDI_DATA` | 6850 UART MIDI 傳送/接收資料 | 已映射 |
| `base+0x102` | `3X2` | R/W | `GF1_PAGE` | 選擇 GF1 Voice（`0..31`） | 已映射 |
| `base+0x103` | `3X3` | R/W | `GF1_REG_SELECT` | 選擇 Global (`0x41..0x4C`) 或 Voice (`0x00..0x0F` / `0x80..0x8F`) 暫存器 | 已映射 |
| `base+0x104` | `3X4` | R/W | `GF1_DATA_LOW` | 資料低位元組 / 16-bit word I/O | 已映射 |
| `base+0x105` | `3X5` | R/W | `GF1_DATA_HI` | 8-bit 資料 / 16-bit 高位元組 | 已映射 |
| `base+0x106` | `3X6` | W | `MAXCNTRLPORT` / ICS-2101 Data | **GUS MAX (Rev `0x0A..0x0B`) 為 UltraMax 控制埠**；Rev 3.7 (`0x05..0x09`) 為 ICS-2101 Mixer Data | 落在 `0x100..0x107`（無效果） |
| `base+0x107` | `3X7` | R/W | `GF1_DRAM` | DRAM PIO 資料埠；亦用於 `gf1_delay()` | 已映射 |
| `base+0x10C..0x10F` | `3XC..3XF` | R/W | **CS4231A Codec** | `+0` `CODEC_ADDR`, `+1` `CODEC_DATA`, `+2` `CODEC_STATUS`, `+3` `CODEC_PIO` | **未映射（讀回 `0xFF`）** |
| `base+0x506` | `7X6` | R/W | `BOARDVERSION` (R) / ICS-2101 Ctrl (W) | 讀取板卡版本 ID；Rev 3.7 寫入控制 ICS-2101 | **未映射（讀回 `0xFF`）** |

---

## 4. 硬體偵測、初始化與關鍵實作陷阱

### 4.1 GF1 匯流排延遲規則（`gf1_delay`）

實機 ISA 匯流排上，兩次 GF1 暫存器寫入間必須呼叫 `gf1_delay()`（對照 `gus_io.c:12-20`；而官方 Win95 `ULTRASND.DRV` `1000:6488` 更採用 **10× `inb(base + 0x103)`**）：

```c
/* 10 次 inb(base + 0x103) ≈ ≥ 2.5 µs（Pentium III / 440BX PCI-to-ISA 建議取 8–10 次，IRQ-safe 不得使用 SSE） */
HX_NO_SSE static void gf1_delay(uint16_t base) {
    for (int i = 0; i < 10; i++) {
        (void)inb(base + 0x103);
    }
}
```

### 4.2 GF1 存在性偵測（QEMU 安全寫法）

> [!WARNING]
> **QEMU `-device gus` 重大陷阱（`gusemu_hal.c:145`）**  
> QEMU 的 `gus_read()` **未實作** GF1 暫存器 `0x4C` (`SNDRV_GF1_GB_RESET`) 的讀取（註解為 `/* case 0x4c: write only */`，讀回 `0xFFFF`）。  
> **嚴禁**像 ALSA `gusmax.c:67-79` 那樣靠讀回 `0x4C` 判斷 GF1 是否存在！

正確且實機與 QEMU 皆通過的步驟（對照 `Annotated-GUSDK/src/init.c` `UltraProbe` + `UltraPing`）：

1. Reset GF1：`GF1_REG_SELECT = 0x4C`, `GF1_DATA_HI = 0x00` → 2× `gf1_delay()`（建議延遲 ≥ 160 µs）。
2. 釋放 Reset：`GF1_REG_SELECT = 0x4C`, `GF1_DATA_HI = 0x01` → 2× `gf1_delay()`（建議延遲 ≥ 160 µs）。
3. **非破壞性 DRAM POKE/PEEK 驗證**：
   - 透過暫存器 `0x43`（低 16-bit）/`0x44`（高 4-bit）+ 埠 `3X7` 備份位址 `0x00000`、`0x00001` 的原始位元組。
   - 寫入 `0x00000 = 0xAA`、`0x00001 = 0x55`。
   - 讀回確認 `val0 == 0xAA && val1 == 0x55`。
   - 還原 `0x00000`、`0x00001` 原始內容。

### 4.3 DRAM 容量偵測（`UltraSizeDram`）

依 `Annotated-GUSDK/src/size.c`：備份 `0x00000`，寫入 `0xAA` 確認存在後清為 `0x00`；以 `i = 1..1023`（每 1KB，實作上可先測 256KB 邊界加速）檢查 `0x00000` 是否發生 mirror（非 `0` 表示環繞），並非破壞性讀寫 `i << 10` 確認 `0xAA` 可回讀後還原；最後還原 `0x00000`。

### 4.4 板卡版本與 GUS MAX 偵測（`gus_main.c:365-395`, `2-Hardware.md:2.19`）

1. 先寫入 `outb(base + 0x00F, 0x20)`（`REGCNTRLS`）。
2. 讀取 `rev = inb(base + 0x506)`（`7X6` `BOARDVERSION`）：

| `rev` (`7X6`) | 板卡型號 | 說明 |
| :--- | :--- | :--- |
| `0xFF` | Pre-3.7 Classic 或 QEMU | 無 ICS-2101、無 CS4231A |
| `0x05` | Rev 3.7 (ICS-2101) | L/R 聲道對調問題 |
| `0x06..0x09` | Rev 3.7+ (ICS-2101) | 具備 ICS-2101 mixer，無 CS4231A |
| **`0x0A..0x0B`** (10..11) | **GUS MAX** | **具備 CS4231A，無 ICS-2101 mixer** |
| `0x30` | GUS ACE | 無 Codec |
| `0x50` | GUS Extreme | ESS1688 相容 |

> [!CAUTION]
> **嚴禁**在確認 `rev == 0x0A || rev == 0x0B` 之前寫入 `base + 0x106` (`3X6`)！在 Rev 3.7 Classic 上，`3X6` 是 ICS-2101 Mixer Data 埠。

### 4.5 `MAXCNTRLPORT` (`base+0x106`) 啟用 CS4231A（`gusmax.c:112-120`, `2-Hardware.md:2.21`）

```c
uint8_t max_ctrl = ((codec_base >> 4) & 0x0F)
                 | ((dma1 > 3) ? 0x10 : 0)   /* bit 4: Capture DMA 16-bit */
                 | ((dma2 > 3) ? 0x20 : 0)   /* bit 5: Playback DMA 16-bit */
                 | 0x40;                     /* bit 6: Codec Enable */
outb(base + 0x106, max_ctrl);
```

- 位元 `[3:0]` 定義 Codec 基址 `3XC..3XF` 的 `X`（慣例與 GF1 相同，`codec_base = base + 0x10C`）。
- 位元 `4` 與 `5` 的硬體意義：CS4231 本身只支援 8-bit ISA DMA；GUS MAX 在板載加入 DMA 寬度轉換緩衝器，啟用 bit 4/5 後才可使用 16-bit ISA DMA 通道 5/6/7。
- 未設 bit `6 (0x40)` 前，CS4231A 不會出現在 I/O 位址空間。

### 4.6 IRQ / DMA Latch 編程序列（`init.c` / `gus_main.c:280-355`）

**IRQ Latch 對照表**：`IRQ 2→1, 5→2, 3→3, 7→4, 11→5, 12→6, 15→7`（`0`=關閉）  
**DMA Latch 對照表**：`DMA 1→1, 3→2, 5→3, 6→4, 7→5`（`0`=關閉）

- **共用 IRQ/DMA 的 `0x40` Combine 規則**（防止 ISA 匯流排衝突）：
  - 若 `gf1_irq == midi_irq`（非 0）：bit `[2:0] = latch(gf1_irq)`、bit `[5:3] = 0`、**bit `6 = 1 (0x40)`**。
  - 若 `dram_dma == adc_dma`（非 0）：bit `[2:0] = latch(dram_dma)`、bit `[5:3] = 0`、**bit `6 = 1 (0x40)`**。
- **編程順序**（必須關中斷執行）：
  1. 清除 Digital ASIC 上電 IRQ：`outb(2XF, 0x05)` → `outb(2X0, mix_img)` → `outb(2XB, 0x00)` → `outb(2XF, 0x00)`。
  2. Pass 1 DMA Latch：`outb(2X0, mix_img)`（bit6=0）→ `outb(2XB, dma_ctrl | 0x80)`。
  3. Pass 1 IRQ Latch：`outb(2X0, mix_img | 0x40)`（bit6=1）→ `outb(2XB, irq_ctrl)`。
  4. Pass 2 DMA Latch：`outb(2X0, mix_img)` → `outb(2XB, dma_ctrl)`。
  5. Pass 2 IRQ Latch：`outb(2X0, mix_img | 0x40)` → `outb(2XB, irq_ctrl)`。
  6. 鎖定 Latch 寫入：`outb(3X2, 0x00)`。
  7. 寫入最終 `MIXCNTRLREG`：
     - 啟用 GF1 DAC 輸出：清 bit `1 (0x02)`（active-low）
     - 啟用 GF1 IRQ / Latch：設 bit `3 (0x08)`
     - GUS MAX `codec_flag == 1`（ALSA `gusmax.c`）：清 bit `0 (0x01)`（啟用 LINE IN）、設 bit `2 (0x04)`（啟用 MIC IN）
  8. 再次 `outb(3X2, 0x00)`。

---

## 5. CS4231A Codec 完整規格（PCM / SB16 替代與 DSOUND 核心）

### 5.1 直接埠與 `REGSEL` 位元（`codec.h`）

| 偏移 | 名稱 | 位元定義 |
| :--- | :--- | :--- |
| `+0` | `CODEC_ADDR` (`REGSEL`) | `[4:0]` 間接暫存器索引 (`0..31`)；`0x20` `CODEC_TRD`；`0x40` `CODEC_MCE`；`0x80` `CODEC_INIT`（只讀 busy） |
| `+1` | `CODEC_DATA` (`REG`) | 讀寫目前索引的間接暫存器 |
| `+2` | `CODEC_STATUS` | `0x01` `CODEC_INT`, `0x02` `PRDY`, `0x04` `PLR`, `0x08` `PUL`, `0x10` `SOUR`, `0x20` `CRDY`, `0x40` `CLR`, `0x80` `CUL` |
| `+3` | `CODEC_PIO` | PIO 模式下讀寫 PCM 樣本 |

### 5.2 間接暫存器對照表與 ALSA 預設映像（`I00..I31`）

| 索引 | 名稱 (`codec.h`) | ALSA 預設 (`snd_wss_original_image`) | 關鍵功能 |
| :--- | :--- | :---: | :--- |
| `I00`/`I01` | `LEFT_INPUT` / `RIGHT_INPUT` | `0x00` / `0x00` | 錄音來源 `[7:6]`、Mic Gain `0x20`、增益 `[3:0]` |
| **`I02`/`I03`** | **`GF1_LEFT_INPUT` / `GF1_RIGHT_INPUT`** (`AUX1`) | **`0x9F` / `0x9F`** | **⚠️ GUS MAX 上直接連接 GF1 合成器類比輸出！** bit7=`MUTE_INPUT`，`[4:0]` 衰減（`0x08` ≈ 0dB） |
| `I04`/`I05` | `CD_LEFT_INPUT` / `CD_RIGHT_INPUT` (`AUX2`) | `0x9F` / `0x9F` | CD-ROM 類比輸入；bit7=Mute，`[4:0]` 衰減 |
| **`I06`/`I07`** | **`LEFT_OUTPUT` / `RIGHT_OUTPUT`** | **`0xBF` / `0xBF`** | **DAC PCM 輸出**；bit7=`MUTE_OUTPUT`，`[5:0]` 衰減（`0x00`=0dB .. `0x3F`=-94.5dB） |
| **`I08`** | **`PLAYBK_FORMAT`** | `0x20` | `[7:5]` 格式、`[4]` Stereo、`[3:1]` 分頻、`[0]` XTAL（詳見 §5.5） |
| **`I09`** | **`IFACE_CTRL`** | `0x08` (`AUTOCALIB`) | `0x01` `PLAYBACK_ENABLE`, `0x02` `CAPTURE_ENABLE`, `0x04` `SINGLE_DMA`, `0x08` `AUTOCALIB`, `0x40` `PLAYBACK_PIO`, `0x80` `CAPTURE_PIO` |
| `I10` | `PIN_CTRL` | `0x00` | `0x02` `IRQ_ENABLE`, `0x40` `XCTL1`, `0x80` `XCTL0` |
| `I11` | `TEST_INIT` | `0x00` | `0x20` `CALIB_IN_PROGRESS`；`0x08`/`0x02` 過載旗標 |
| `I12` | `MISC_INFO` | `0x40` (`MODE2`) | bit6=`CODEC_MODE2`；低 4-bit 讀回 **`0x0A`** 代表 CS4231 系列 |
| `I13` | `LOOPBACK` | `0xFC` | 數位監聽混音（bit0=Enable） |
| **`I14`/`I15`** | **`PLY_UPR_CNT` / `PLY_LWR_CNT`** | `0x00` / `0x00` | 每次播放 IRQ 的 sample frame 數減 1（高/低位元組） |
| `I16` | `ALT_FEATURE_1` | `0x80` | `0x01` `DACZ`, `0x10` `PMCE`（fast playback format）, `0x20` `CMCE`, `0x40` `TIMER_ENABLE`, `0x80` `OLB` (0dB 2.8Vpp)；**`ULTRASND.DRV` (`1000:6f7a`) 設為 `0x81`（`OLB|DACZ`，underrun 歸零避免雜音）** |
| `I17` | `ALT_FEATURE_2` | `0x01` | 延伸特性控制 |
| `I18`/`I19` | `LEFT_LINE_IN` / `RIGHT_LINE_IN` | `0x9F` / `0x9F` | Line-In 控制（MODE 2） |
| `I20`/`I21` | `TIMER_LOW` / `TIMER_HIGH` | `0x00` / `0x00` | Codec 硬體計時器 |
| **`I24`** | **`IRQ_STATUS`** | `0x00` | `0x10` `PLAYBACK_IRQ`, `0x20` `CAPTURE_IRQ`, `0x40` `TIMER_IRQ`（寫 `~status` 清除） |
| `I25` | `VERSION` | RO | `val & 0xE7`：`0xA0` = **`CS4231A`**、`0x80` = `CS4231`（或 AD1845） |
| `I26` | `MONO_IO_CTRL` | `0xCF` | 單聲道 I/O（預設靜音） |
| `I28` | `REC_FORMAT` | `0x20` | 錄音格式 |
| `I30`/`I31` | `REC_UPR_CNT` / `REC_LWR_CNT` | `0x00` / `0x00` | 錄音 DMA 週期計數減 1 |

### 5.3 偵測、MODE 2 初始化與 MCE 安全序列（`wss_lib.c`）

1. 等待 `CODEC_INIT (0x80)` 清除（最長 1s）。
2. AD1848/CS4231 探測：`I12 = 0x00`，寫讀 `I01 = 0x45` 與 `I00 = 0xAA`。
3. 切換 **MODE 2**：寫入 `I12 = 0x40 (CODEC_MODE2)`，驗證 `in(I12) & 0x0F == 0x0A` 且 `I00..I15` 與 `I16..I31` 非鏡像。
4. 讀 `I25 & 0xE7`：`0xA0` = `CS4231A`、`0x80` = `CS4231`。
5. **MCE 切換規則**：
   - `mce_up()`：先對 `REGSEL` 連續 dummy read 5 次（ALSA 註解明確指出為 CS4231A/GUS MAX 必需）→ 等待 `CODEC_INIT == 0` → 寫入 `CODEC_MCE | (reg & 0x1F)`。
   - 官方 `ULTRASND.DRV` (`1000:6f7a`, `1000:6de2`, `1000:6dc4`) 實測細節：
     - 初始化寫入 `I12 |= 0x40` (`MODE2`) 與 **`I16 = 0x81` (`OLB | DACZ`)**，防止 DMA underrun 時輸出直流靜音爆響。
     - 切換格式時寫入 `0x48` (`MCE | I08`) → 寫 `pdfr` → **對 `CODEC_DATA` 連續 dummy read 2 次** → 輪詢 `CODEC_ADDR != 0x80` → 等待 **≥ 2 ms**。
     - 清除 `MCE` 後，若啟用 `AUTOCALIB (I09.0x08)`，會依序輪詢 `I11 & 0x20 (CALIB_IN_PROGRESS)` **先等待上升 (`== 0`) 再等待下降 (`!= 0`)**；本專案 C 驅動**兩段迴圈皆必須加上安全逾時**，避免無回應晶片造成死鎖。
   - `mce_down()`：等待 `CODEC_INIT == 0` → 清除 `CODEC_MCE` → 等待 **≥ 1–2 ms** → 輪詢 `I11 & 0x20 (CALIB_IN_PROGRESS)` 結束（逾時 250 ms）→ 輪詢 `REGSEL & 0x80 (CODEC_INIT)` 清零（逾時 100 ms）。
   - 自動校準期間應先靜音輸出（`snd_wss_calibrate_mute`），避免爆音。

### 5.4 ⚠️ GUS MAX Mixer 路由（防止 MIDI 無聲）

> [!CAUTION]
> **GUS MAX `AUX1` 靜音陷阱**  
> 在 GUS MAX 電路設計中，GF1 波表合成器的類比輸出是接在 **CS4231A 的 `AUX1` (`I02`/`I03`)**！而 CS4231A 預設值 `I02 = I03 = 0x9F` 的 bit 7 (`MUTE_INPUT`) 為 **1（靜音）**！  
> 初始化完成後**必須**執行以下設定，否則 GF1 MIDI 將完全無聲：
> - **取消靜音 GF1 合成器 (`AUX1`)**：`I02 = 0x08`, `I03 = 0x08`（bit7=0，0dB unity gain；衰減範圍 `0x00`=+12dB .. `0x08`=0dB .. `0x1F`=-34.5dB）。官方 `ULTRASND.DRV` (`1008:0cb2`) 甚至在**卸載驅動時也刻意維持 `I02 = I03 = 0x08`**，確保返回 DOS 後 GF1 仍有聲音。
> - **取消靜音 DAC 輸出**：`I06 = 0x00`, `I07 = 0x00`（bit7=0，0dB；可依主音量設 `0x00..0x3F`）；官方 `ULTRASND.DRV` (`1000:7082` / `1000:710e`) 在**停止播放前會先將 `I06`/`I07` bit 7 設 1（靜音，例如 `0x80`）再清除 `PLAYBACK_ENABLE`**，有效消除停播爆音。
> - 維持 `I04`/`I05` (`AUX2`/CD) 靜音（`0x9F`），避免底噪。

### 5.5 取樣率與資料格式表（`I08 PLAYBK_FORMAT`，`wss_lib.c:41-61`）

`XTAL1 = 0x00` (24.576 MHz)，`XTAL2 = 0x01` (16.9344 MHz)：

| Hz | `freq_bits` (`I08[3:0]`) | XTAL | Hz | `freq_bits` (`I08[3:0]`) | XTAL |
| ---: | :---: | :---: | ---: | :---: | :---: |
| 5510 | `0x01` | XTAL2 | 22050 | `0x07` | XTAL2 |
| 6620 | `0x0F` | XTAL2 | 27042 | `0x04` | XTAL1 |
| 8000 | `0x00` | XTAL1 | 32000 | `0x06` | XTAL1 |
| 9600 | `0x0E` | XTAL1 | 33075 | `0x0D` | XTAL2 |
| 11025 | `0x03` | XTAL2 | 37800 | `0x09` | XTAL2 |
| 16000 | `0x02` | XTAL1 | **44100** | **`0x0B`** | XTAL2 |
| 18900 | `0x05` | XTAL2 | **48000** | **`0x0C`** | XTAL1 |

- 格式位元 `I08[7:5]`：`0x00`=8-bit unsigned、`0x20`=8-bit µ-law、`0x40`=**16-bit signed LE**、`0x60`=8-bit A-law；`I08[4]`=`0x10` Stereo。
- **常用組合**：**44.1kHz 16-bit Signed Stereo = `0x40 | 0x10 | 0x0B = 0x5B`**。
- **CS4231A 快速切換（避免爆音與 250ms 校準）**：當新舊 `I08 & 0x0F` 取樣率相同時，直接 `I16 |= 0x10` → 寫 `I08` → `I16 &= ~0x10` → 等待 `100 µs`（`wss_lib.c:612-625`）。

### 5.6 ISA 8237 DMA、IRQ 與精確播放指標

- **Low-Memory DMA Buffer**：透過 DPMI `int 31h, ax=0100h` 分配 1MB 以下實體記憶體，確認緩衝區**不跨 64KB 邊界**（8-bit DMA Ch 1/3）或**不跨 128KB 邊界**（16-bit DMA Ch 5/6/7）。
  - 16-bit DMA 位址與長度均以 **16-bit word** 計：`word_addr = phys >> 1`、`word_count = (bytes >> 1) - 1`。

> [!IMPORTANT]
> **未文件化硬體技巧：GUS MAX `MAXCNTRLPORT (base+0x106)` DMA Bridge 重置脈衝（`ULTRASND.DRV` `1000:71bc`）**  
> 在官方 Win95 驅動中，**每次設定 8237 ISA DMA 通道前**，都會對 `base + 0x106` 先暫時清除對應的 16-bit DMA 位元，再立即寫回完整映像值：
> ```c
> /* GUS MAX (ULTRASND.DRV 1000:71bc): flush 8<->16-bit DMA bridge latch before 8237 setup */
> uint8_t reset_mask = is_capture ? 0xEFu : 0xDFu; /* clear bit 4 (cap) or bit 5 (play) */
> outb(base + 0x106, max_ctrl_img & reset_mask);
> outb(base + 0x106, max_ctrl_img);
> ```
> 此脈衝用來清空 GUS MAX 板載 8-bit ↔ 16-bit DMA 寬度轉換橋接器的 byte-packing 正反器（flip-flop），防止使用 16-bit ISA DMA 通道（DMA 5/6/7）時出現左右聲道互換或高低位元組失步。

- **Auto-Init DMA Mode**：`DMA_MODE_WRITE | DMA_AUTOINIT`（`0x58 | (ch & 3)`）。
- **週期計數器**：`period_frames = period_bytes >> (is_16bit + is_stereo)`，寫入 `I15 = (period_frames - 1) & 0xFF`、`I14 = (period_frames - 1) >> 8`。
- **啟動播放**：
  - `I10 |= 0x02` (`IRQ_ENABLE`)
  - `I09 |= 0x01` (`PLAYBACK_ENABLE`)（Single-DMA 時同時設 `0x04`）
- **IRQ 確認與清除**：
  - 官方 `ULTRASND.DRV`（`1000:7198` / 檔案偏移 `0x77c8`）先讀 `st = inb(codec_base + 2)`，若 `st & 0x01` (`CODEC_INT`) 則寫回 `outb(codec_base + 2, st & 0xFE)`。
  - 在 MODE 2 下建議同時讀取 `status = in(I24)`，處理 `0x10 (PLAYBACK_IRQ)` / `0x40 (TIMER_IRQ)` 後寫入 `out(I24, ~status)`，以明確區分多中斷來源。
- **硬體游標 (`GetCurrentPosition`)**：讀取 8237 DMA 剩餘計數暫存器並換算回 byte offset（`dma_buf_size - remaining_bytes`），達成次毫秒級精準度。

---

## 6. GF1 合成器與硬體波表 MIDI 規格（含 `.PAT` 與 QEMU PCM 模式）

### 6.1 GF1 Global 與 Voice 暫存器總表（`gf1hware.h`, `2-Hardware.md`）

**Global Registers**（寫入 `3X3` 選擇）：

| 索引 | R/W | 寬度 | 名稱 | 功能 |
| :--- | :---: | :---: | :--- | :--- |
| `0x41` | R/W | 8 | `DMA_CONTROL` | bit0=Enable, bit1=Read, bit2=16-bit DMA ch, `[4:3]`=Rate(00最速~650kHz), bit5=IRQ En, bit6=(R)IRQ Pend/(W)16-bit data, bit7=Invert MSB |
| `0x42` | W | 16 | `SET_DMA_ADDRESS` | DMA 起始位址 `A19..A4`（8-bit 16B 對齊 / 16-bit 32B 對齊） |
| `0x43`/`0x44` | W | 16/8 | `SET_DRAM_LOW/HIGH` | PIO `3X7` 存取的 20-bit DRAM 位址 |
| `0x45`..`0x47` | R/W, W | 8 | `TIMER_CONTROL/1/2` | Timer1 (`80 µs`/tick) / Timer2 (`320 µs`/tick)，上數至 `0xFF` 觸發 IRQ |
| `0x48`/`0x49` | W, R/W | 8 | `SET_SAMPLE_RATE` / `SAMPLE_CONTROL` | ADC 錄音控制（`rate = 9878400 / (16 * (FREQ + 2))`） |
| `0x4B` | W | 8 | `SET_JOYSTICK` | Joystick trim DAC |
| `0x4C` | W (R實機) | 8 | `MASTER_RESET` | bit0=釋放 Reset, bit1=DAC Output Enable, bit2=Master IRQ Enable（全開=`0x07`） |

**Voice Registers**（先設 `3X2` Voice `0..31`；讀時加 `0x80`）：

| W/R | 寬度 | 名稱 | 位元與意義 |
| :--- | :---: | :--- | :--- |
| `0x00`/`0x80` | 8 | `CONTROL` | bit0=`VOICE_STOPPED`, bit1=`STOP_VOICE`, bit2=`16-bit`, bit3=`LOOP`, bit4=`BI_LOOP`, bit5=`WAVE_IRQ`, bit6=`BACKWARD`, bit7=`IRQ_PENDING` |
| `0x01`/`0x81` | 16 | `FREQUENCY` | 頻率步進 `FC`（bit0=unused, `[9:1]` 小數, `[15:10]` 整數） |
| `0x02`/`0x03` | 16/16 | `START_HIGH/LOW` | Loop 起點位址（20.9 格式） |
| `0x04`/`0x05` | 16/16 | `END_HIGH/LOW` | Loop 終點位址（20.9 格式） |
| `0x06` | 8 | `VOLUME_RATE` | `RRMMMMMM`（`RR` 速率分頻, `MMMMMM` 步進 `1..63`） |
| `0x07`/`0x08` | 8/8 | `VOLUME_START/END` | `EEEEMMMM`（音量坡道起訖） |
| `0x09` | 16 | `CURRENT_VOLUME` | `EEEEMMMMMMMM0000`（對數音量 `[15:4]`） |
| `0x0A`/`0x0B` | 16/16 | `ACC_HIGH/LOW` | 目前播放累加器位置（20.9 格式） |
| `0x0C` | 8 | `BALANCE` (Pan) | `0`=極左、`7`=置中、`15`=極右 |
| `0x0D` | 8 | `VOLUME_CONTROL` | bit0=`STOPPED`, bit1=`STOP`, bit2=`ROLLOVER`, bit3=`LOOP`, bit4=`BI_LOOP`, bit5=`IRQ_EN`, bit6=`DECREASING`, bit7=`IRQ_PENDING` |
| `0x0E` | 8 | `ACTIVE_VOICES` | `0xC0 | (voices - 1)`（有效 `voices = 14..32`） |
| `0x8F` (RO) | 8 | `GET_IRQV` | `[4:0]`=voice#, bit6=0 Volume IRQ, bit7=0 Wave IRQ（`(v & 0xC0) == 0xC0` 表示佇列已空） |

### 6.2 Voice 數量與輸出取樣率表及 `FC` 公式（`vocfreq.c`）

$$\text{divisor} = \frac{1{,}000{,}000}{1.619695497 \times \text{voices}}$$

| Active Voices | 輸出頻率 (Hz) | Active Voices | 輸出頻率 (Hz) | Active Voices | 輸出頻率 (Hz) |
| :---: | ---: | :---: | ---: | :---: | ---: |
| **14** | **44100** | 20 | 30870 | 27 | 22866 |
| 15 | 41160 | 21 | 29400 | **28** | **22050** |
| **16** | **38587** | 22 | 28063 | 29 | 21289 |
| 17 | 36317 | 23 | 26843 | 30 | 20580 |
| 18 | 34300 | **24** | **25725** | 31 | 19916 |
| 19 | 32494 | 25 | 24696 | **32** | **19293** |
| | | 26 | 23746 | | |

```c
uint16_t fc = (uint16_t)((((freq_hz << 9) + (div >> 1)) / div) << 1);
```

### 6.3 16-bit 樣本位址轉換與 256KB Bank 邊界規則（`gus_io.c:92-119`）

Classic GF1（含 GUS MAX）的 16-bit 樣本**嚴禁跨越 256KB (`0x40000`) Bank 邊界**！

- **20-bit byte address (`byte_addr`)**：
  ```c
  uint32_t a16 = w_16bit
      ? ((byte_addr & 0x000C0000u) | ((byte_addr & 0x0003FFFEu) >> 1))
      : byte_addr;
  uint16_t high16 = (uint16_t)((a16 >> 7) & 0x1FFFu);
  uint16_t low16  = (uint16_t)((a16 & 0x7Fu) << 9);
  ```
- **ALSA 20.4 fixed-point (`addr_20_4`)**：
  ```c
  uint32_t a16 = w_16bit
      ? ((addr_20_4 & 0x00C0000Fu) | ((addr_20_4 & 0x003FFFF0u) >> 1))
      : addr_20_4;
  uint16_t high16 = (uint16_t)(a16 >> 11);
  uint16_t low16  = (uint16_t)(a16 << 5);
  ```

### 6.4 UltraClick 消除與 Volume Ramp（`gus_io.c:30-38`, `2-Hardware.md:2.22`）

- 停止 voice 時**先啟動快速 volume ramp down**（或讀回狀態後安全停止），避免 DAC 瞬斷爆音：
  ```c
  uint8_t val = gf1_read8(base, reg | 0x80);
  gf1_write8(base, reg, (uint8_t)((val | 0x03) & ~(0x80 | 0x20)));
  ```
- Volume Ramp 更新率基底 `FUR = 1 / (1.6197 µs × active_voices)`；`RR = 00/01/10/11` 分別對應 `FUR` / `FUR/8` / `FUR/64` / `FUR/512`。
- 全刻度 `0..4095`（14 voices）最速 (`RR=0, inc=63`) 約 **1.4 ms**，避免觸及極端值 `0`/`4095` 產生振盪；官方 `ULTRASND.DRV`（`1000:0b92`、`1000:0fa8`）在寫入 `0x07`/`0x08` 前強制下限箝制 **`>= 8`**。

### 6.5 DRAM 上傳（PIO vs DMA）與 GF1 IRQ 分派

- **PIO POKE**：設 `0x43` (低 16-bit)、`0x44` (高 4-bit)，讀寫 `3X7`（每次需更新位址或以 `gus_dram.c` 方式逐 byte 寫入）。
- **GF1 DMA（`gus_dma.c`）**：
  - 8-bit DMA 需 **16-byte 對齊**；16-bit DMA 需 **32-byte 對齊**，並先做 `(addr & 0x000C0000) | ((addr & 0x0003FFFF) >> 1)` 轉換。
  - 寫入 `0x42 = address >> 4`，再寫 `0x41 = DMA_ENABLE | flags`。
- **GF1 IRQ 迴圈（`gus_irq.c`）**：
  - 讀取 `2X6`，處理 `0x02`/`0x01` MIDI、`0x04`/`0x08` Timer、`0x80` DMA TC。
  - 若 `status & (0x20 | 0x40)`：迴圈讀取 `0x8F` 直至 `(voice_status & 0xC0) == 0xC0`，bit 7=0 為 Wave IRQ、bit 6=0 為 Volume IRQ。

### 6.6 `.PAT` (`GF1PATCH110`) 二進位格式規格（`incs/patch.h`）

> [!WARNING]
> **32-bit Clang 結構體對齊陷阱**  
> 官方 `patch.h` 為 16-bit DOS 編譯器撰寫（`int` = 2 bytes、`long` = 4 bytes）。在 32-bit Clang 下**必須**改用 `<stdint.h>` 定寬型別並加上 `__attribute__((packed))`，否則欄位位移會完全錯位！

| 結構體 | 精確大小 | 欄位（Little-Endian, packed） |
| :--- | :---: | :--- |
| **`PATCHHEADER`** | **129 B** | `char header[12]` (`"GF1PATCH110"`), `char gravis_id[10]` (`"ID#000002"`), `char description[60]`, `uint8_t instruments`, `int8_t voices`, `int8_t channels`, `uint16_t wave_forms`, `uint16_t master_volume`, `uint32_t data_size`, `char reserved[36]` |
| **`INSTRUMENTDATA`** | **63 B** | `uint16_t instrument`, `char instrument_name[16]`, `int32_t instrument_size`, `int8_t layers`, `char reserved[40]` |
| **`LAYERDATA`** | **47 B** | `int8_t layer_duplicate`, `int8_t layer`, `int32_t layer_size`, `int8_t samples`, `char reserved[40]` |
| **`PATCHDATA`** | **96 B** | `char wave_name[7]`, `uint8_t fractions`, `int32_t wave_size`, `int32_t start_loop`, `int32_t end_loop`, `uint16_t sample_rate`, `int32_t low_frequency`, `int32_t high_frequency`, `int32_t root_frequency`, `int16_t tune`, `uint8_t balance`, `uint8_t envelope_rate[6]`, `uint8_t envelope_offset[6]`, `uint8_t tremolo_{sweep,rate,depth}`, `uint8_t vibrato_{sweep,rate,depth}`, `uint8_t modes`, `int16_t scale_frequency`, `uint16_t scale_factor`, `char reserved[36]` |

- `PATCHDATA.modes` 位元定義：bit0=`16-bit`, bit1=`Unsigned`, bit2=`Loop Enable`, bit3=`Bidirectional Loop`, bit4=`Backward`, bit5=`Sustain (Env pt 3)`, bit6=`Envelope Enable`。
- **樂器載入與記憶體管理**：讀取 `ULTRADIR` 環境變數解析 `DEFAULT.CFG` / `ULTRAMID.INI` 取得 GM Program → `.PAT` 對應；以 **4 × 256KB Bank LRU Cache** 管理 1MB DRAM（確保 16-bit 樣本永不跨 Bank）。若無 `.PAT` 檔案（如 QEMU CI 環境），載入內建輕量合成波形（正弦/三角/鋸齒/雜訊）至 Bank 1，確保 MIDI 仍可發聲驗證。

### 6.7 QEMU `-device gus` / GUS Classic 雙任務配置

當偵測無 CS4231A 時，GF1 固定以 `14 voices = 44100 Hz` 運作：

- **Voice 0（左聲道，Pan=0）+ Voice 1（右聲道，Pan=15）**：鎖定 Bank 0 的 32KB DRAM（16KB L + 16KB R 環形雙緩衝），透過 GF1 Timer 1（`80 µs` tick）或 Voice IRQ 驅動 DMA/PIO 續填 PCM。
- **Voices 2..13（12 voices）+ Banks 1–3（~992KB）**：專供 GF1 硬體波表 MIDI 使用。

---

## 7. HX-DOS-X 軟體整合藍圖與驗證計畫（Milestone 2）

### 7.1 `SB16.DLL` 統一 HAL（14 個匯出 API）

維持 `Include/SB16.INC` / `Src/SB16/SB16.DEF` 的 ABI 不變，以 CMake 選項 `HX_ENABLE_GUS_HAL` 控制新增的 `hx_gus_*.c` 模組（不改動上游 `.ASM`）：

- **PCM / Mixer 介面**：`SndInit`, `SndDeinit`, `SndPlay`, `SndStop`, `SndSetFormat`, `SndGetPos`, `SndSetVolume` 等對應至 `ops->pcm_*`（GUS MAX → CS4231A；GUS Classic/QEMU → GF1 Voices 0–1；Fallback → SB16）。
- **MIDI 介面（`MIDIPROCS`）**：`SndGetMidiPort`, `SndMidiOut*` 等對應至 `ops->midi_*`（GF1 硬體波表合成器）。
- **上游 Bug 修正（Phase 2B）**：`SrcEmu/WINMM/MIDIOUT.ASM` 第 446 行 `midiOutGetDevCapsA` 條件反向（`.if (eax != -1) / jmp error`），應修正為 `.if (eax == -1)`。

### 7.2 `DSOUND.DLL` Katmai SSE1 64 聲道混音器

以 CMake 選項 `HX_ENABLE_GUS_DSOUND` 啟用，透過 `cmake/HxMixedBuild.cmake` 的 `hx_add_c_objects` 編譯（`-m32 -march=pentium3 -msse -mno-sse2 -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -mstackrealign`）：

- 混音核心採用**純 SSE1**（`mulps` / `addps` / `minps` / `maxps` / `cvttss2si`）處理 4-sample 並行縮放、Panning、軟限幅與 int16 打包。
- **嚴禁 SSE2**（無 `lfence`/`mfence`/`movdqa`/`pxor`/`*pd`/`*sd`），且**不使用 MMX**（保持 x87 FPU tag word 乾淨，避免 `EMMS` 漏呼叫）。
- 所有可能於 IRQ 期間呼叫的 ISR / DMA / PIC 回呼函式，一律加上 `HX_NO_SSE`。

### 7.3 分階段實作與驗證閘門

| 階段 | 範圍 | 驗證閘門 |
| :--- | :--- | :--- |
| **Phase 2A** | `SB16.DLL` 統一 HAL（GF1 probe/DRAM + CS4231A + SB16 fallback）+ `HX_ENABLE_GUS_HAL` | `verify_build.ps1`（Zero-SSE2 稽核 + Out-of-Source 檢查）<br>QEMU 11.2.0 `-device gus` 煙霧測試（探測 GF1、DRAM 1MB 大小、Voice 0–1 PCM 輸出與 IRQ 計數） |
| **Phase 2B** | GF1 硬體波表 MIDI（`GF1PATCH110` `.PAT` + 4-Bank LRU + 內建波形 fallback）+ `MIDIOUT.ASM` L446 修正 | QEMU `-device gus` MIDI Note On/Off 與多聲部觸發測試<br>實機確認 `ULTRADIR` `.PAT` 載入與音色正確 |
| **Phase 2C** | `DSOUND.DLL` Katmai SSE1 64 聲道混音器 + `HX_ENABLE_GUS_DSOUND` | QEMU DirectSound 主/次緩衝區混音與 `GetCurrentPosition` 測試<br>**實機 Pentium III + GUS MAX 驗證清單**：<br>1. `I25 & 0xE7 == 0xA0` (CS4231A)<br>2. `AUX1 (I02/I03)` 解除靜音，PCM 與 GF1 MIDI **同時清晰發聲**<br>3. Dual-DMA 與 Single-DMA 模式皆無爆音與當機 |

---

## 8. 官方 Win95 驅動（`ULTRASND.DRV` v1.1）逆向交叉核對紀錄

使用 WSL2 Ghidra 12.1.4 headless 完整反編譯 `gf195v11\ULTRASND.DRV`（371 函式、66 個含 `IN`/`OUT` 埠存取函式）後，與 ALSA / GUSDK v2.22 的交叉核對結果如下：

| 函式位址 (`ULTRASND.DRV`) | 驗證 / 發現內容 | 與 ALSA / GUSDK 對照 | 對 Phase 2A/2B C 驅動影響 |
| :--- | :--- | :--- | :--- |
| **`1000:71bc`** | 設定 8237 DMA 前，先寫入 `base+0x106 = max_ctrl & (is_cap ? 0xEF : 0xDF)` 再寫回 `max_ctrl` | **ALSA 與 GUSDK 未文件化** | **必加！**防止 16-bit DMA（5/6/7）左右聲道互換或高低位元組失步 |
| **`1000:6f7a`** | CS4231A 初始化寫入 `I12 |= 0x40 (MODE2)` 與 **`I16 = 0x81` (`OLB | DACZ`)** | ALSA 預設 `I16 = 0x80`（未設 `DACZ`） | 採 `0x81`，DMA underrun 時自動歸零避免爆響 |
| **`1000:6de2` + `1000:6dc4`** | MCE 設 `0x48` 寫 `pdfr` 後 dummy read `CODEC_DATA` 2 次、等 `REGSEL != 0x80` + 2ms；清 `MCE` 後輪詢 `I11.0x20` 上升再下降 | 與 ALSA `snd_wss_mce_down` 互補（ALSA 先 sleep 1ms） | 保留 2× dummy read 與 ≥2ms 等待，且**兩段輪詢皆加逾時** |
| **`1000:7082` / `1000:710e`** | 啟停 Codec 播放前後控制 `I06`/`I07` bit 7 靜音（停播先靜音再清 `PLAYBACK_ENABLE`） | 與 ALSA `calibrate_mute` 一致 | 避免啟停爆音 |
| **`1000:7198`**（file `0x77c8`） | Codec ISR 讀 `codec_base + 2`，若 `bit0 == 1` 則寫回 `st & 0xFE` | ALSA 額外使用 `I24` 區分來源 | ISR 同時處理 `codec_base + 2` 與 MODE 2 `I24` |
| **`1008:0cb2`** | 驅動卸載時仍維持 `I02 = I03 = 0x08`（GF1 `AUX1` 解除靜音 0dB）與 `I06 = I07 = 0x80`、`I12/I13 = 0x08` | 強烈佐證 §5.4 `AUX1` 關鍵性 | 初始化與卸載皆保留 `AUX1` `0x08`（避免返回 DOS 後 MIDI 無聲） |
| **`1008:1592`** | GF1 Reset 寫 `0x4C = 0 → 1 → 7`（每步 ≥2ms），`0x0E = 0xDF` 再設 `0xC0 | (voices - 1)`，停 32 voices | 與 ALSA `gus_reset.c` 完全一致 | 直接採用（且探測仍用 DRAM POKE/PEEK 以相容 QEMU） |
| **`1008:18b0`** | `MAXCNTRLPORT (3X6)` 計算與 IRQ/DMA latch 雙寫完全一致（`0x40` combine bit、`2XF=5→0`、`3X2=0` 鎖定） | 與 GUSDK `init.c` / ALSA 完全一致 | 確認零誤差 |
| **`1000:6488`** | `gf1_delay()` 為 **10× `inb(base + 0x103)`** | ALSA 為 6× `inb(base + 0x107)` | PIII / 440BX 實機採用 **10× `inb`** 更穩妥 |
| **`1000:0b92` / `1000:0fa8`** | GF1 Volume Ramp 起訖 (`0x07`/`0x08`) 強制下限 **`>= 8`** | 與 GUSDK 防振盪建議吻合 | 在 MIDI envelope 邏輯強制 clamp `>= 8` |
