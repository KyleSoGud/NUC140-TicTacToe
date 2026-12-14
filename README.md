# NUC140 圈圈叉叉（Tic-Tac-Toe）

在 **Nuvoton NUC140 學習板**（ARM Cortex-M0）上完成的圈圈叉叉遊戲，是嵌入式系統課程的期末專題。
支援 **人機對戰** 和 **雙人對戰**，用 3×3 鍵盤下棋，LCD 會畫出完整的井字棋盤；七段顯示器、RGB LED、連勝燈和蜂鳴器會一起呈現遊戲狀態。

> 作者：鍾皓丞（義守大學 資訊工程學系）
> 開發環境：Keil uVision4 · NUC100SeriesBSP_CMSIS v1.05.003 · NUC1xx-LB_002
> 版本：v2.0（版本紀錄見 [CHANGELOG.md](CHANGELOG.md)）

---

## 功能特色

| 功能 | 說明 |
|---|---|
| 兩種遊戲模式 | 開機選單選 `1: VS robot`（人機對戰）或 `2: 2-PLAYER`（同一台板子雙人輪流） |
| 圖形化棋盤 | 自己寫 128×64 Framebuffer，畫出井字框、大 X、大 O（Bresenham 畫線、中點畫圓演算法），連線時畫出勝利線 |
| 電腦 AI | 依序判斷：能贏就贏 → 擋住玩家 → 搶中間 → 下角落 → 隨機 |
| 計分 | 4 位七段顯示器：左兩位是電腦／P2，右兩位是玩家／P1（00~99） |
| 中斷驅動顯示 | Timer0 每 2.5 ms 中斷一次，自動掃描七段顯示器，主程式不用自己做多工 |
| 硬體 PWM 音效 | 用 PWM4 推動蜂鳴器，落子、錯誤、輸、贏都有不同音效，獲勝時播放勝利音樂 |
| RGB 狀態燈 | 綠＝輪到玩家、藍＝電腦思考中、紅＝輸了、三色輪流閃＝獲勝 |
| 連勝紀錄 | GPC12~15 四顆 LED 顯示玩家連勝數（0~4），連勝 4 場有額外音效 |
| 隱藏密技 | 人機模式下依序按 `5 5 5 2 8 4 6`，下一步不管下哪格都會直接連線獲勝（雙人模式無效） |

## 硬體對應

| 周邊 | 腳位 | 用途 |
|---|---|---|
| 3×3 Keypad | GPA0~GPA5 | 按鍵 1~9 對應棋盤九格 |
| LCD 128×64 | SPI3 | 圖形化棋盤與狀態文字 |
| 七段顯示器 ×4 | GPE0~7（段）、GPC4~7（位） | 雙方分數 |
| 蜂鳴器 | GPB11（PWM4） | 音效與音樂 |
| RGB LED | GPA12~GPA14 | 回合／結果狀態 |
| LED ×4 | GPC12~GPC15 | 玩家連勝數 |

按鍵和棋盤的對應：

```
 1 | 2 | 3
---+---+---
 4 | 5 | 6
---+---+---
 7 | 8 | 9
```

## 遊戲流程

```mermaid
flowchart TD
    A[開機：初始化 LCD / Keypad / PWM / LED / Timer0] --> B[選單：1 人機 / 2 雙人]
    B --> C[開新局，先手輪替]
    C --> D{輪到誰？}
    D -- 玩家 / P1 --> E[等按鍵 1~9，檢查格子是否已被佔]
    D -- 電腦 --> F[AI 選位置，閃爍提示落點]
    D -- P2 --> G[等 P2 按鍵]
    E --> H{有人連線？}
    F --> H
    G --> H
    H -- 玩家贏 --> I[畫勝利線、加分、連勝燈、勝利音樂]
    H -- 電腦 / P2 贏 --> J[畫勝利線、加分、紅燈、失敗音效]
    H -- 平手 --> K[顯示 DRAW]
    H -- 都沒有 --> D
    I --> L[按任意鍵開下一局]
    J --> L
    K --> L
    L --> C
```

## 程式架構

所有程式都在 [`src/TicTacToe_main.c`](src/TicTacToe_main.c)，依功能分成這幾區：

| 區塊 | 主要函式 | 說明 |
|---|---|---|
| Framebuffer 繪圖 | `fb_set_pixel` `fb_draw_line` `fb_draw_char` `draw_big_x` `draw_big_o` | 在記憶體裡畫好整個畫面，再用 `draw_LCD()` 一次送到 LCD |
| 七段顯示器 | `TMR0_IRQHandler` `Init_Timer0` `update_score` | 中斷裡每次只亮一顆，輪流掃描 |
| 音效 | `buzzer_init` `play_tone` `win_celebration` | 用 PWM4 設定頻率，產生不同音高 |
| 鍵盤 | `OpenKeyPad` `ScanKey` `get_key` | 3×3 矩陣掃描、去彈跳、等按鍵放開 |
| 密技 | `check_cheat_sequence` `execute_cheat_win` | 用狀態機辨識按鍵順序 |
| 遊戲邏輯 | `get_winning_line` `find_winning_move` `robot_move` | 判斷勝負與電腦 AI |
| 流程控制 | `show_menu` `play_round` `main` | 選單、單局流程、主迴圈 |

## 如何編譯與燒錄

1. 安裝 Keil uVision4，以及新唐的 `NUC100SeriesBSP_CMSIS_v1.05.003`。
2. 打開 BSP 裡的 `NUC1xx-LB_002\Smpl_Start_Kit\Smpl_Start_Kit.uvproj`。
3. 在專案的 `Source files` 移除 `Smpl_Start_Kit.c`，加入本 repo 的 `src/TicTacToe_main.c`。
4. 確認專案裡有這些檔案（BSP 內附，本 repo 沒有收錄）：
   `LCD_Driver.c`、`Ascii_Table.C`、`Seven_Segment.c`、`DrvGPIO.c`、`DrvSYS.c`、`DrvSPI.c`，
   以及 `DrvPWM.c`、`DrvTIMER.c`（這兩個要另外從 BSP 的 Driver 資料夾加入）。
5. 按 **F7** 編譯，用 Nu-Link 接上板子後選 **Flash → Download** 燒錄，再按板子上的 Reset。

> 新唐 BSP 的驅動程式和範例屬於 Nuvoton Technology Corp.，所以這個 repo 只收錄我自己寫的程式。

## 資料夾結構

```
NUC140-TicTacToe/
├── README.md
├── CHANGELOG.md           ← 版本更新紀錄
├── .gitignore             ← 排除 Keil 編譯產生的 obj / lst 等檔案
└── src/
    └── TicTacToe_main.c   ← 遊戲主程式（本專題全部的程式碼）
```

## 學到的東西

- 不用作業系統，直接操作 GPIO、SPI、PWM、Timer 這些 MCU 周邊
- 用中斷處理需要定時更新的工作（七段顯示器掃描），讓主程式專心跑遊戲
- 在記憶體有限的環境自己實作 Framebuffer 和基本繪圖演算法
- 用狀態機處理按鍵輸入（去彈跳、密技順序辨識）
- 設計簡單但有策略的遊戲 AI
