/*
 * NUC140 學習板 — 單人圈圈叉叉 (Tic-Tac-Toe)
 * 開發環境：Keil uVision4 + NUC100SeriesBSP_CMSIS_v1.05.003 + NUC1xx-LB_002 函式庫
 * 版本：v1.0
 *
 * 硬體對應：
 *   3x3 Keypad (GPA0~5)  : 按鍵 1~9 對應棋盤九格
 *        1 | 2 | 3
 *        4 | 5 | 6
 *        7 | 8 | 9
 *   LCD 128x64 (SPI3)    : 顯示棋盤 / 狀態 / 獲勝跑條
 *   4 位七段顯示器        : 左兩位 = 電腦分數，右兩位 = 玩家分數
 *   蜂鳴器 GPB11          : Low = 響，High = 停
 *
 * 玩家 = X，電腦 = O，每局輪流先手。
 */
#include <stdio.h>
#include <stdlib.h>
#include "NUC1xx.h"
#include "Driver\DrvSYS.h"
#include "Driver\DrvGPIO.h"
#include "LCD_Driver.h"
#include "Seven_Segment.h"

#define EMPTY 0
#define USER  1
#define CPU   2

/* ---------- 全域變數 ---------- */
static unsigned char board[9];
static unsigned char cpuScore  = 0;
static unsigned char userScore = 0;
static unsigned char segDigit[4];      /* [0]=最右 ... [3]=最左 */
static unsigned char segIdx = 0;
static unsigned int  seedCnt = 0;      /* 等按鍵時累加，當亂數種子 */

static const unsigned char LINES[8][3] = {
    {0,1,2},{3,4,5},{6,7,8},           /* 橫 */
    {0,3,6},{1,4,7},{2,5,8},           /* 直 */
    {0,4,8},{2,4,6}                    /* 斜 */
};

/* ============================================================
 * 3x3 Keypad 掃描（GPA0~2 輪流輸出低電位，讀 GPA3~5）
 * ============================================================ */
static void OpenKeyPad(void)
{
    uint8_t i;
    for (i = 0; i < 6; i++) DrvGPIO_Open(E_GPA, i, E_IO_QUASI);
}

static uint8_t ScanKey(void)
{
    const uint8_t act[3] = {0x3b, 0x3d, 0x3e};
    uint8_t i, pin, temp;
    for (i = 0; i < 3; i++) {
        temp = act[i];
        for (pin = 0; pin < 6; pin++) {
            if (temp & 0x01) DrvGPIO_SetBit(E_GPA, pin);
            else DrvGPIO_ClrBit(E_GPA, pin);
            temp >>= 1;
        }
        if (DrvGPIO_GetBit(E_GPA, 3) == 0) return (uint8_t)(i + 1);
        if (DrvGPIO_GetBit(E_GPA, 4) == 0) return (uint8_t)(i + 4);
        if (DrvGPIO_GetBit(E_GPA, 5) == 0) return (uint8_t)(i + 7);
    }
    return 0;
}

/* ============================================================
 * 七段顯示器（多工掃描）
 * show_seven_segment(no, n)：no=0 為最右邊那顆，no=3 為最左邊。
 * 若你的板子方向相反，把 update_score() 裡的索引對調即可。
 * ============================================================ */
static void update_score(void)
{
    segDigit[3] = cpuScore  / 10;      /* 左：電腦十位 */
    segDigit[2] = cpuScore  % 10;      /*     電腦個位 */
    segDigit[1] = userScore / 10;      /* 右：玩家十位 */
    segDigit[0] = userScore % 10;      /*     玩家個位 */
}

/* 每呼叫一次只點亮一顆，輪流掃描 */
static void seg_refresh_one(void)
{
    close_seven_segment();
    show_seven_segment(segIdx, segDigit[segIdx]);
    segIdx = (segIdx + 1) & 0x03;
}

/* 延遲 ms 毫秒，同時持續掃描七段，數字才不會閃 */
static void seg_wait_ms(unsigned int ms)
{
    while (ms--) {
        seg_refresh_one();
        DrvSYS_Delay(1000);
    }
}

/* ============================================================
 * LCD 小工具：印一行並補空白到 16 字，避免殘影
 * ============================================================ */
static void lcd_line(unsigned char line, const char *s)
{
    char buf[17];
    int i;
    for (i = 0; i < 16 && s[i] != '\0'; i++) buf[i] = s[i];
    for (; i < 16; i++) buf[i] = ' ';
    buf[16] = '\0';
    print_lcd(line, buf);
}

static char cell_char(int i)
{
    if (board[i] == USER) return 'X';
    if (board[i] == CPU)  return 'O';
    return (char)('1' + i);            /* 空格顯示鍵號，提示要按哪顆 */
}

/* 第 0~2 行畫棋盤，第 3 行顯示狀態 */
static void draw_board(const char *status)
{
    static const char *side[3] = { "U:X", "C:O", "   " };
    char buf[17];
    int r;
    for (r = 0; r < 3; r++) {
        sprintf(buf, " %c | %c | %c  %s",
                cell_char(r * 3), cell_char(r * 3 + 1), cell_char(r * 3 + 2),
                side[r]);
        lcd_line(r, buf);
    }
    lcd_line(3, status);
}

/* ============================================================
 * 蜂鳴器：用 GPIO 切換頻率產生音高
 * 每半週期順便掃一顆七段，播音樂時分數也不會熄滅
 * ============================================================ */
static void buzzer_off(void) { DrvGPIO_SetBit(E_GPB, 11); }

static void play_tone(unsigned int freq, unsigned int ms)
{
    unsigned int half, cycles, i;
    if (freq == 0) {                   /* 休止符 */
        buzzer_off();
        seg_wait_ms(ms);
        return;
    }
    half   = 500000UL / freq;          /* 半週期 (us) */
    cycles = (unsigned long)freq * ms / 1000UL;
    for (i = 0; i < cycles; i++) {
        DrvGPIO_ClrBit(E_GPB, 11);
        seg_refresh_one();
        DrvSYS_Delay(half);
        DrvGPIO_SetBit(E_GPB, 11);
        seg_refresh_one();
        DrvSYS_Delay(half);
    }
    buzzer_off();
}

/* ============================================================
 * 按鍵：去彈跳 + 等放開，等待期間持續掃七段
 * ============================================================ */
static unsigned char get_key(void)
{
    unsigned char k;
    while (1) {
        seedCnt++;
        k = ScanKey();
        if (k != 0) {
            seg_wait_ms(20);           /* 去彈跳 */
            if (ScanKey() == k) break;
        }
        seg_wait_ms(1);
    }
    while (ScanKey() != 0) seg_wait_ms(1);   /* 等放開 */
    seg_wait_ms(20);
    return k;
}

/* ============================================================
 * 遊戲邏輯
 * ============================================================ */
static unsigned char check_winner(void)
{
    int i;
    unsigned char a;
    for (i = 0; i < 8; i++) {
        a = board[LINES[i][0]];
        if (a != EMPTY && a == board[LINES[i][1]] && a == board[LINES[i][2]])
            return a;
    }
    return EMPTY;
}

static int board_full(void)
{
    int i;
    for (i = 0; i < 9; i++) if (board[i] == EMPTY) return 0;
    return 1;
}

/* 找出 who 下一步就能連線的位置，找不到回傳 -1 */
static int find_winning_move(unsigned char who)
{
    int i, win;
    for (i = 0; i < 9; i++) {
        if (board[i] != EMPTY) continue;
        board[i] = who;
        win = (check_winner() == who);
        board[i] = EMPTY;
        if (win) return i;
    }
    return -1;
}

static int random_empty(const unsigned char *list, int n)
{
    int cand[9], c = 0, i;
    for (i = 0; i < n; i++)
        if (board[list[i]] == EMPTY) cand[c++] = list[i];
    if (c == 0) return -1;
    return cand[rand() % c];
}

/* 電腦 AI：能贏就贏 → 擋玩家 → 搶中間 → 角落 → 隨便
 * 不是完美 AI（玩家用「雙殺」可以贏），比較好玩 */
static int cpu_move(void)
{
    static const unsigned char corners[4] = {0, 2, 6, 8};
    static const unsigned char all[9]     = {0,1,2,3,4,5,6,7,8};
    int m;

    if ((m = find_winning_move(CPU))  >= 0) return m;
    if ((m = find_winning_move(USER)) >= 0) return m;
    if (board[4] == EMPTY && (rand() % 4) != 0) return 4;   /* 75% 搶中間 */
    if ((m = random_empty(corners, 4)) >= 0) return m;
    return random_empty(all, 9);
}

/* ============================================================
 * 玩家獲勝：音樂 + LCD 跑條
 * ============================================================ */
static void show_run_bar(int pos)
{
    char buf[17];
    int i;
    for (i = 0; i < 16; i++)
        buf[i] = (((i - pos + 16) % 16) < 4) ? '>' : '-';   /* 4 格 '>' 往右跑 */
    buf[16] = '\0';
    lcd_line(2, buf);
}

static void show_progress(int done, int total)
{
    char buf[17];
    int i, n = done * 14 / total;
    buf[0] = '[';
    for (i = 0; i < 14; i++) buf[i + 1] = (i < n) ? '#' : ' ';
    buf[15] = ']';
    buf[16] = '\0';
    lcd_line(3, buf);
}

static void win_celebration(void)
{
    /* 勝利小號曲：{頻率Hz, 長度ms}，0 = 休止 */
    static const unsigned int melody[][2] = {
        {523,120},{659,120},{784,120},{1047,250},{0,60},
        {784,120},{1047,400},{0,80},
        {880,120},{988,120},{1047,120},{1175,120},{1319,450}
    };
    const int N = sizeof(melody) / sizeof(melody[0]);
    int i, pos = 0;

    clr_all_pannal();
    lcd_line(0, "****************");
    lcd_line(1, "  YOU  WIN !!!  ");

    for (i = 0; i < N; i++) {          /* 邊播音樂邊跑條 */
        show_run_bar(pos);
        show_progress(i + 1, N);
        play_tone(melody[i][0], melody[i][1]);
        pos = (pos + 1) % 16;
    }
    for (i = 0; i < 32; i++) {         /* 音樂結束後再多跑兩圈 */
        show_run_bar(pos);
        seg_wait_ms(50);
        pos = (pos + 1) % 16;
    }
}

/* ============================================================
 * 一局遊戲
 * ============================================================ */
static void play_round(int userFirst)
{
    unsigned char turn, w, k;
    int i, m;

    for (i = 0; i < 9; i++) board[i] = EMPTY;
    clr_all_pannal();
    turn = userFirst ? USER : CPU;

    while (1) {
        if (turn == USER) {
            draw_board("Your turn (1-9)");
            while (1) {
                k = get_key();
                if (k >= 1 && k <= 9 && board[k - 1] == EMPTY) break;
                play_tone(200, 120);   /* 格子已被佔：低音警告 */
            }
            board[k - 1] = USER;
            play_tone(1500, 30);       /* 下子提示音 */
        } else {
            draw_board("CPU thinking...");
            seg_wait_ms(500);
            m = cpu_move();
            board[m] = CPU;
        }

        w = check_winner();
        if (w == USER) {
            draw_board("    YOU WIN!");
            if (userScore < 99) userScore++;
            update_score();
            seg_wait_ms(600);
            win_celebration();
            lcd_line(1, "  YOU  WIN !!!  ");
            lcd_line(3, "Key: next game");
            break;
        }
        if (w == CPU) {
            if (cpuScore < 99) cpuScore++;
            update_score();
            draw_board("CPU WINS...");
            play_tone(330, 200);
            play_tone(262, 400);
            lcd_line(3, "Key: next game");
            break;
        }
        if (board_full()) {
            draw_board("DRAW!");
            seg_wait_ms(800);
            lcd_line(3, "DRAW! Key: next");
            break;
        }
        turn = (turn == USER) ? CPU : USER;
    }
    get_key();                         /* 按任一鍵開下一局 */
}

/* ============================================================
 * main
 * ============================================================ */
int main(void)
{
    int userFirst = 1;

    /* 時脈：外部 12MHz 晶振 */
    UNLOCKREG();
    DrvSYS_SetOscCtrl(E_SYS_XTL12M, 1);
    DrvSYS_Delay(5000);
    DrvSYS_SelectHCLKSource(0);
    LOCKREG();
    DrvSYS_SetClockDivider(E_SYS_HCLK_DIV, 0);

    /* 週邊初始化 */
    Initial_pannel();
    clr_all_pannal();
    OpenKeyPad();
    DrvGPIO_Open(E_GPB, 11, E_IO_OUTPUT);
    buzzer_off();

    update_score();

    lcd_line(0, "  TIC TAC TOE   ");
    lcd_line(1, " YOU=X  CPU=O   ");
    lcd_line(2, "7SEG: CPU | YOU ");
    lcd_line(3, " Press any key  ");
    get_key();
    srand(seedCnt);                    /* 用等待時間當亂數種子 */

    while (1) {
        play_round(userFirst);
        userFirst = !userFirst;        /* 每局輪流先手 */
    }
}
