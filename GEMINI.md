# HX-DOS 專案建置與重構鐵則

以下規則適用於本專案所有建置腳本與重構作業，必須嚴格遵守：

## 1. Out-of-Source Build 絕對隔離原則
- `Src/` 與 `SrcEmu/` 為純淨原始碼區，**嚴禁在任何原始碼目錄下產生 `.obj`、`.lst`、`.dll`、`.lib`、`.map`、`.bak` 或 `.err` 等任何建置產物**。
- 所有中間物件檔（`.obj`）必須落在 `${CMAKE_CURRENT_BINARY_DIR}`（即 `build/...` 對應子目錄）內。
- 所有最終二進位產物必須統一輸出至：
  - 可執行檔與 DLL：`build/build_out/bin/`（`${CMAKE_RUNTIME_OUTPUT_DIRECTORY}`）
  - 靜態庫與 Import Lib：`build/build_out/lib/`（`${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}`）

## 2. 工具鏈執行工作目錄（`WORKING_DIRECTORY`）規範
- 呼叫 `uasm64`、`clang`、`mkimp.exe`、`PATCHPE.exe`（以及 `windres` 等建置工具）時，`WORKING_DIRECTORY` 一律設為 `${CMAKE_CURRENT_BINARY_DIR}` 或 `${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}`，禁止設在 `${CMAKE_CURRENT_SOURCE_DIR}`，防止工具在原始碼資料夾留下殘留檔（如 `mkimp` 預設輸出在當前工作目錄的 `.lib`）。

## 3. 既有工具鏈鐵則
1. **禁止硬編碼工具鏈路徑與 `find_program`**
   - 禁止在任何子目錄的 `CMakeLists.txt` 中硬編碼工具鏈路徑或使用 `find_program`。
   - 所有子目錄一律繼承最外層 `CMakeLists.txt` 注入的工具鏈變數（如 `UASM64`、`UASM_COMPILER`、`JWLINK`、`JWLINK_COMPILER`、`GENDEF`、`DLLTOOL`、`WINDRES`、`CMAKE_C_COMPILER`、`CLANG_COMPILER` 等）。
2. **UASM64 組譯規範**
   - 呼叫 `UASM64` 進行組譯時，必須包含 `-nomlib` 參數，以防止內建巨集與 `macros.inc` 發生衝突。
   - 禁止使用 `|| true`（或任何類似方式）掩蓋組譯錯誤。
3. **Clang 鏈結系統 DLL 規範**
   - 使用 Clang 鏈結系統 DLL（如 `dkrnl32.dll`）時，必須加上 `-nostdlib` 參數以封鎖系統自帶的 `libkernel32.a`，避免符號重複定義。

## 4. HX-DOS-X 混編與 Pentium III (Katmai) ISA 鐵則
1. **目標架構限制（SSE1 Only, 嚴禁 SSE2）**
   - 實機為 Pentium III 500MHz (Katmai)，所有 C 模組必須使用 `-m32 -march=pentium3 -msse -mno-sse2` 編譯，**嚴禁產生任何 SSE2 指令**（含 `lfence`/`mfence`、`*pd`/`*sd`、`movdqa`、`pxor` 等）。
2. **Freestanding 與堆疊對齊規範**
   - C 模組必須透過 [`cmake/HxMixedBuild.cmake`](cmake/HxMixedBuild.cmake) 的 `hx_add_c_objects` 編譯（強制 `-ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -mstackrealign`），不得依賴 CRT 或 `libgcc`（64 位元除法請用 `hx_udiv64_32`）。
3. **中斷安全（IRQ-Safe）路徑**
   - 可能於中斷期間或 SSE 初始化前呼叫的 C 函式（如 timer callback、PIT 校正），必須加上 `HX_NO_SSE`（`__attribute__((target("no-sse")))`）。

## 5. 類比 VGA 顯示介面與 60Hz VSync 鐵則
1. **硬體加速展示預設一律鎖定 60Hz VSync（`DDFLIP_WAIT`）**
   - 實機透過類比 VGA 60Hz（16.6 ms/幀）輸出，NV11／Voodoo2 雙緩衝切頁皆需等待 VBlank 才生效。
   - 所有硬體加速（NV11 / Voodoo2）的互動展示、遊戲與實機驗證程式，**預設一律使用 `DDFLIP_WAIT`**，嚴禁預設使用 `DDFLIP_NOVSYNC`（否則 200+ FPS 會在掃描途中覆寫前景緩衝區，產生橫向撕裂與半透明斷層）。
   - `DDFLIP_NOVSYNC` 僅限於明確傳入 `--novsync` 的極限效能 benchmark，或低於 60Hz 且由音訊/影音時脈嚴格節流的播放器。
2. **模式切換穩定等待與單一固定模式**
   - 類比 VGA 螢幕切換解析度需要約 1.5–3.5 秒重新同步；展示與測試程式應支援 `--settle <ms>` 讓靜態驗證畫面在螢幕亮起後仍可辨識，並避免在單次執行中反覆切換顯示模式。
