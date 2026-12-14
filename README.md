# NUC140 圈圈叉叉（Tic-Tac-Toe）

在 **Nuvoton NUC140 學習板**（ARM Cortex-M0）上完成的圈圈叉叉遊戲，是嵌入式系統課程的期末專題。
支援 **人機對戰**（三種難度）和 **雙人對戰**，用 3×3 鍵盤下棋，LCD 會畫出完整的井字棋盤；七段顯示器、RGB LED、連勝燈和蜂鳴器會一起呈現遊戲狀態。

> 作者：鍾皓丞（義守大學 資訊工程學系）
> 開發環境：Keil uVision4 · NUC100SeriesBSP_CMSIS v1.05.003 · NUC1xx-LB_002
> 版本：v3.0（版本紀錄見 [CHANGELOG.md](CHANGELOG.md)）

---

## 功能特色

### 遊戲規則：消失圈叉（v3.0 起）

每人棋盤上最多只能有 **3 顆**棋子。已經有 3 顆時再下第 4 顆，**自己最早下的那顆就會消失**。
輪到某方而且他已經有 3 顆時，即將消失的那顆會閃爍提示。棋盤永遠下不滿，所以**不會平手**，一直下到有人連成一線為止。

| 功能 | 說明 |
|---|---|
| 開機選單 | `1: VS CPU`（人機對戰，接著選難度）、`2: 2-PLAYER`（同一台板子雙人輪流）、`3: RESET SCORE`（分數歸零） |
| 圖形化棋盤 | 自己寫 128×64 Framebuffer，畫出井字框、大 X、大 O（Bresenham 畫線、中點畫圓演算法），連線時畫出勝利線 |
| 三種 AI 難度 | EASY：能贏就贏、不會擋你；NORMAL：能贏就贏 → 避開會讓玩家下一步連線的格子 → 搶中間 → 下角落；HARD：minimax + alpha-beta 剪枝，往後看 10 步 |
| 消失提示 | 已有 3 子的一方輪到時，最舊那顆每 0.3 秒閃一次（由 Timer0 計時） |
| 每步倒數 | 每步 10 秒，LCD 顯示 `TIME:xx`，最後 3 秒有提示音，時間到自動跳過這一步 |
| 隨時回選單 | 按板子上的 SW_INT 按鈕（外部中斷 EINT1），任何時候都能回到開機選單 |
| 計分 | 4 位七段顯示器：左兩位是電腦／P2，右兩位是玩家／P1（00~99） |
| 中斷驅動 | Timer0 每 2.5 ms 中斷一次，負責掃描七段顯示器和倒數計時，主程式不用自己做多工 |
| 音效 | 用 GPIO 輸出方波推動蜂鳴器，落子、錯誤、輸、贏都有不同音效，獲勝時播放勝利音樂 |
| RGB 狀態燈 | 綠＝輪到玩家、藍＝電腦思考中、紅＝輸了、三色輪流閃＝獲勝 |
| 連勝紀錄 | GPC12~15 四顆 LED 顯示玩家連勝數（0~4），連勝 4 場有額外音效 |
| 隱藏密技 | 人機模式下依序按 `5 5 5 2 8 4 6`，下一步不管下哪格都會直接連線獲勝（雙人模式無效） |

## 硬體對應

| 周邊 | 腳位 | 用途 |
|---|---|---|
| 3×3 Keypad | GPA0~GPA5 | 按鍵 1~9 對應棋盤九格 |
| LCD 128×64 | SPI3 | 圖形化棋盤與狀態文字 |
| 七段顯示器 ×4 | GPE0~7（段）、GPC4~7（位） | 雙方分數 |
| 蜂鳴器 | GPB11 | 音效與音樂（Low = 響） |
| RGB LED | GPA12~GPA14 | 回合／結果狀態 |
| LED ×4 | GPC12~GPC15 | 玩家連勝數 |
| SW_INT 按鈕 | GPB15（EINT1） | 回到開機選單 |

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
    A[開機：初始化 LCD / Keypad / 蜂鳴器 / LED / Timer0 / EINT1] --> B[選單：1 人機 / 2 雙人 / 3 分數歸零]
    B -- 1 人機 --> B2[選難度：EASY / NORMAL / HARD]
    B2 --> C[開新局，先手輪替]
    B -- 2 雙人 --> C
    B -- 3 歸零 --> B
    C --> D{輪到誰？}
    D -- 玩家 / P1 --> E[最舊的子閃爍；10 秒倒數內按 1~9，逾時跳過]
    D -- 電腦 --> F[AI 選位置，閃爍提示落點]
    D -- P2 --> G[P2 同樣 10 秒倒數]
    E --> V[下第 4 子時，自己最舊那顆消失]
    F --> V
    G --> V
    V --> H{有人連線？}
    H -- 玩家贏 --> I[畫勝利線、加分、連勝燈、勝利音樂]
    H -- 電腦 / P2 贏 --> J[畫勝利線、加分、紅燈、失敗音效]
    H -- 都沒有 --> D
    I --> L[按任意鍵開下一局]
    J --> L
    L --> C
    S[任何時候按 SW_INT] -.-> B
```

## 程式架構

所有程式都在 [`src/TicTacToe_main.c`](src/TicTacToe_main.c)，依功能分成這幾區：

| 區塊 | 主要函式 | 說明 |
|---|---|---|
| Framebuffer 繪圖 | `fb_set_pixel` `fb_draw_line` `fb_draw_char` `draw_big_x` `draw_big_o` `fb_update` | 在記憶體裡畫好整個畫面，再透過 `SetPACA()`、`WriteData()` 一次送到 LCD |
| 七段顯示器與倒數 | `Timer0_Tick` `Init_Timer0` `update_score` `start_turn_timer` | 中斷裡每次只亮一顆七段，並每秒遞減倒數秒數 |
| 回選單按鈕 | `EINT1Callback` `Init_MenuButton` | 外部中斷只設旗標，主程式在等按鍵時檢查並回選單 |
| 音效 | `buzzer_init` `play_tone` `win_celebration` | GPIO 輸出指定頻率的方波，產生不同音高 |
| 鍵盤 | `OpenKeyPad` `ScanKey` `read_key_once` `get_key` `get_key_timed` | 3×3 矩陣掃描、去彈跳、等按鍵放開、倒數中等待輸入 |
| 密技 | `check_cheat_sequence` `execute_cheat_win` | 用狀態機辨識按鍵順序 |
| 消失規則 | `reset_pieces` `place_piece` `undo_piece` `oldest_piece` | 每位玩家用一個長度 3 的佇列記下子順序；`undo_piece` 讓 AI 搜尋時能還原盤面 |
| 閃爍提示 | `draw_cell` `get_key_timed` | 等按鍵時依 Timer0 的計數切換最舊那顆的顯示 |
| 遊戲邏輯與 AI | `get_winning_line` `find_winning_move` `robot_move_easy` `robot_move_normal` `minimax` `robot_move_hard` | 判斷勝負；三種難度的電腦 AI |
| 流程控制 | `show_menu` `show_level_menu` `human_turn` `play_round` `main` | 選單、玩家回合、單局流程、主迴圈 |

## 如何編譯與燒錄

1. 安裝 Keil uVision4，以及新唐的 `NUC100SeriesBSP_CMSIS_v1.05.003`。
2. 在 BSP 的 `NuvotonPlatform_Keil\Sample\NUC1xx-LB_002\` 底下新增資料夾 `Smpl_TicTacToe`。
3. 把本 repo 的 `keil/Smpl_TicTacToe.uvproj` 和 `src/TicTacToe_main.c` 複製到這個資料夾（兩個檔案放在同一層）。
4. 用 Keil 開啟 `Smpl_TicTacToe.uvproj`，按 **F7** 編譯。專案檔已經加好 BSP 內附的
   `LCD_Driver.c`、`Ascii_Table.C`、`Seven_Segment.c`、`DrvGPIO.c`、`DrvSYS.c`、`DrvSPI.c`、`DrvTIMER.c`，
   並設定 `--c99`（字型表用到 C99 的指定初始化）。
5. 用 Nu-Link 接上板子，選 **Flash → Download** 燒錄，再按板子上的 Reset。

> 新唐 BSP 的驅動程式和範例屬於 Nuvoton Technology Corp.，所以這個 repo 只收錄我自己寫的程式。

## 資料夾結構

```
NUC140-TicTacToe/
├── README.md
├── CHANGELOG.md           ← 版本更新紀錄
├── .gitignore             ← 排除 Keil 編譯產生的 obj / lst 等檔案
├── keil/
│   └── Smpl_TicTacToe.uvproj   ← Keil uVision4 專案檔
└── src/
    └── TicTacToe_main.c   ← 遊戲主程式（本專題全部的程式碼）
```

## 學到的東西

- 不用作業系統，直接操作 GPIO、SPI、Timer、外部中斷這些 MCU 周邊
- 用中斷處理需要定時更新的工作（七段顯示器掃描），讓主程式專心跑遊戲
- 在記憶體有限的環境自己實作 Framebuffer 和基本繪圖演算法
- 用狀態機處理按鍵輸入（去彈跳、密技順序辨識）
- 設計不同難度的遊戲 AI，並用 minimax + alpha-beta 剪枝做出很難打敗的電腦
- 改成消失規則後，用程式把整個遊戲解出來（約 13 萬種盤面），發現**先手只要每步都下對就一定會贏**，最多 17 步內分出勝負；所以 HARD 不可能再「永遠不輸」，改成深度限制搜尋
- 用外部中斷（EINT1）處理按鈕，中斷裡只設旗標、主程式負責處理，避免在中斷裡做太多事
- 讀 BSP 原始碼對照 API，解決範例程式和實際 BSP 版本不相容的問題（v2.3）
