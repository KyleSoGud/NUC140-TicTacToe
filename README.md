# NUC140 圈圈叉叉（Tic-Tac-Toe）

在 **Nuvoton NUC140 學習板**（ARM Cortex-M0）上完成的單人圈圈叉叉遊戲，是嵌入式系統課程的期末專題。
玩家用 3×3 鍵盤和電腦對戰，LCD 顯示棋盤，七段顯示器記錄雙方分數，玩家獲勝時蜂鳴器會播放音樂，LCD 也會出現跑條慶祝。

> 作者：鍾皓丞（義守大學 資訊工程學系）
> 開發環境：Keil uVision4 · NUC100SeriesBSP_CMSIS v1.05.003 · NUC1xx-LB_002
> 版本：v1.0

---

## 功能

| 功能 | 說明 |
|---|---|
| 人機對戰 | 玩家是 X、電腦是 O，每局輪流先手 |
| LCD 棋盤 | 第 0~2 行顯示棋盤（空格顯示鍵號 1~9 當提示），第 3 行顯示狀態 |
| 電腦 AI | 依序判斷：能贏就贏 → 擋住玩家 → 搶中間 → 下角落 → 隨機 |
| 計分 | 4 位七段顯示器：左兩位是電腦，右兩位是玩家（00~99） |
| 獲勝慶祝 | 蜂鳴器播放勝利音樂，LCD 同時出現 `>>>>` 跑條和進度條 |
| 音效 | 落子提示音、格子已被佔的警告音、輸掉時的低音 |

## 硬體對應

| 周邊 | 腳位 | 用途 |
|---|---|---|
| 3×3 Keypad | GPA0~GPA5 | 按鍵 1~9 對應棋盤九格 |
| LCD 128×64 | SPI3 | 棋盤與狀態文字 |
| 七段顯示器 ×4 | GPE0~7（段）、GPC4~7（位） | 雙方分數 |
| 蜂鳴器 | GPB11 | 音效與音樂（Low = 響） |

```
 1 | 2 | 3
---+---+---
 4 | 5 | 6
---+---+---
 7 | 8 | 9
```

## 實作重點

- **七段顯示器多工掃描**：4 顆共用段線，一次只亮一顆。所有等待都用 `seg_wait_ms()`，每毫秒換下一顆，數字才不會閃。
- **用 GPIO 產生音高**：`play_tone(freq, ms)` 讓 GPB11 照指定頻率切換高低電位；每半個週期順便掃一顆七段，播音樂時分數也不會熄滅。
- **按鍵去彈跳**：`get_key()` 偵測到按鍵後等 20 ms 再確認一次，並等放開才回傳。等待時間同時拿來當亂數種子。
- **勝負判斷**：`LINES[8][3]` 列出 8 條連線；電腦會先假設下在每個空格，檢查是否能贏或需要擋。

## 如何編譯與燒錄

1. 安裝 Keil uVision4，以及新唐的 `NUC100SeriesBSP_CMSIS_v1.05.003`。
2. 打開 BSP 裡的 `NUC1xx-LB_002\Smpl_Start_Kit\Smpl_Start_Kit.uvproj`。
3. 在 `Source files` 移除 `Smpl_Start_Kit.c`，加入本 repo 的 `src/TicTacToe_main.c`。
4. 專案需要 `LCD_Driver.c`、`Ascii_Table.C`、`Seven_Segment.c`、`DrvGPIO.c`、`DrvSYS.c`、`DrvSPI.c`（都是 BSP 內附，本 repo 沒有收錄）。
5. 按 **F7** 編譯，接上 Nu-Link 後選 **Flash → Download** 燒錄，再按 Reset。

> 新唐 BSP 的驅動程式與範例屬於 Nuvoton Technology Corp.，這個 repo 只收錄我自己寫的程式。

## 資料夾結構

```
NUC140-TicTacToe/
├── README.md
├── .gitignore
└── src/
    └── TicTacToe_main.c
```
