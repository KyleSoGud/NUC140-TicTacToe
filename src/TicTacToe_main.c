/*
 * NUC140 學習板 — 圈圈叉叉 
 * 開發環境：Keil uVision4 + NUC100SeriesBSP_CMSIS_v1.05.003 + NUC1xx-LB_002
 *
 * 配置：
 *   Keypad 3x3 (GPA0~5)       : 1~9 代表棋盤九格
 *   LCD 128x64 (SPI3)         : Framebuffer 全繪圖模式 (大井字棋盤 + 勝利劃線)
 *   7-Segment (GPE0~7, GPC4~7): Timer0 中斷自動掃描
 *   Buzzer (GPB11)            : GPIO 輸出方波產生音高（Low = 響）
 *   RGB LED (GPA12~14)        : 綠=玩家 / 藍=思考 / 紅=失敗 / 旋轉=獲勝
 *   LED C12~C15 (GPC12~15)    : 玩家連勝紀錄指示燈 (0~4 連勝)
 *   SW_INT 按鈕 (GPB15 / EINT1): 隨時按下回到開機選單
 *
 * v2.2：AI 難度（EASY / NORMAL / HARD 不敗）、每步 10 秒倒數、
 *       SW_INT 按鈕回選單、選單可歸零分數
 * v2.3：配合 NUC100SeriesBSP_CMSIS_v1.05.003 修正，可在 Keil 直接編譯
 *       （需要 --c99，專案檔已設定）
 * v3.0：消失規則——每人最多 3 子，下第 4 子時自己最早下的那顆消失；
 *       輪到某方且他已有 3 子時，即將消失的棋子會閃爍提示
 *
 * 密技輸入 (Cheat Mode)       :  只有 VS robot (單人模式() 模式有效
 *                               九宮格中間 3 次 + 上下左右 (5 -> 5 -> 5 -> 2 -> 8 -> 4 -> 6)
 *                               啟動後玩家隨便按哪格，都必定直接達成三連線獲勝！
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "NUC1xx.h"
#include "Driver\DrvSYS.h"
#include "Driver\DrvGPIO.h"
#include "Driver\DrvTIMER.h"
#include "LCD_Driver.h"
#include "Seven_Segment.h"

/* LCD_Driver.c 裡有、但 LCD_Driver.h 沒宣告的低階函式 */
extern void SetPACA(unsigned char PA, unsigned char CA);
extern void WriteData(unsigned char data);

#define EMPTY 0
#define USER  1    /* P1 / 玩家 (X) */
#define robot   2    /* P2 / 電腦 (O) */

#define MODE_PVE 1 /* VS robot (單人模式) */
#define MODE_PVP 2 /* 雙人模式(同一台機器) */

#define LEVEL_EASY   1  /* 能贏就贏，其他隨便下（不會擋你） */
#define LEVEL_NORMAL 2  /* 能贏就贏 → 不讓玩家下一步連線 → 搶中間 → 角落 */
#define LEVEL_HARD   3  /* minimax + alpha-beta，往後看 HARD_DEPTH 步 */

#define MAX_PIECES   3  /* 消失規則：每人最多 3 子 */
#define HARD_DEPTH   10 /* HARD 的搜尋深度（步數），太深電腦會想太久 */
#define BLINK_TICKS  120 /* 閃爍半週期：120 次 Timer0 中斷 = 0.3 秒 */

#define TURN_TIME_SEC 10   /* 每步思考時間（秒） */
#define TIMER_HZ      400  /* Timer0 中斷頻率，要和 Init_Timer0() 一致 */

#define KEY_TIMEOUT 0xFE   /* get_key_timed()：時間到 */
#define KEY_MENU    0xFF   /* get_key / get_key_timed：按了 SW_INT 回選單 */

#define MOVE_OK      0
#define MOVE_TIMEOUT 1
#define MOVE_MENU    2

/* ---------------- 全域狀態 ---------------- */
static uint8_t gameMode = MODE_PVE;
static uint8_t board[9];
static uint8_t robotScore  = 0;  /* PvE: robot / PvP: Player 2 */
static uint8_t userScore = 0;  /* Player 1 */
static uint8_t winStreak = 0;  /* 玩家連勝紀錄 (最多 4) */

static volatile uint8_t segDigit[4] = {0, 0, 0, 0}; /* [3]=左 ... [0]=右 */
static volatile uint8_t segIdx = 0;
static uint32_t seedCnt = 0;
static uint8_t  cheatActive = 0; /* 密技啟動旗標 (僅 PvE 有效) */
static uint8_t  aiLevel = LEVEL_NORMAL;

/* 倒數計時：由 Timer0 中斷遞減 */
static volatile uint16_t tickCount    = 0;
static volatile uint8_t  timeLeft     = 0;
static volatile uint8_t  timerRunning = 0;
static volatile uint16_t blinkTick    = 0;   /* 閃爍計時，Timer0 每次中斷 +1 */

/* 消失規則：每位玩家依下子順序記住自己的棋子，[0] 是最早下的 */
static uint8_t pieceQ[3][MAX_PIECES];   /* 以 USER(1) / robot(2) 為索引 */
static uint8_t pieceCnt[3];

/* SW_INT 按鈕（EINT1）按下後設為 1，主程式看到就回選單 */
static volatile uint8_t  menuRequest  = 0;

static const uint8_t LINES[8][3] = {
    {0,1,2},{3,4,5},{6,7,8},  /* 橫 */
    {0,3,6},{1,4,7},{2,5,8},  /* 直 */
    {0,4,8},{2,4,6}           /* 斜 */
};

/* ---------------- 5x7 ASCII 字型表 ---------------- */
static const uint8_t FONT5x7[][5] = {
    [' '] = {0x00, 0x00, 0x00, 0x00, 0x00},
    ['!'] = {0x00, 0x00, 0x5F, 0x00, 0x00},
    ['('] = {0x00, 0x1C, 0x22, 0x41, 0x00},
    [')'] = {0x00, 0x41, 0x22, 0x1C, 0x00},
    ['*'] = {0x14, 0x08, 0x3E, 0x08, 0x14},
    [':'] = {0x00, 0x36, 0x36, 0x00, 0x00},
    ['-'] = {0x08, 0x08, 0x08, 0x08, 0x08},
    ['/'] = {0x20, 0x10, 0x08, 0x04, 0x02},
    ['0'] = {0x3E, 0x51, 0x49, 0x45, 0x3E},
    ['1'] = {0x00, 0x42, 0x7F, 0x40, 0x00},
    ['2'] = {0x42, 0x61, 0x51, 0x49, 0x46},
    ['3'] = {0x21, 0x41, 0x45, 0x4B, 0x31},
    ['4'] = {0x18, 0x14, 0x12, 0x7F, 0x10},
    ['5'] = {0x27, 0x45, 0x45, 0x45, 0x39},
    ['6'] = {0x3C, 0x4A, 0x49, 0x49, 0x30},
    ['7'] = {0x01, 0x71, 0x09, 0x05, 0x03},
    ['8'] = {0x36, 0x49, 0x49, 0x49, 0x36},
    ['9'] = {0x06, 0x49, 0x49, 0x29, 0x1E},
    ['A'] = {0x7E, 0x11, 0x11, 0x11, 0x7E},
    ['B'] = {0x7F, 0x49, 0x49, 0x49, 0x36},
    ['C'] = {0x3E, 0x41, 0x41, 0x41, 0x22},
    ['D'] = {0x7F, 0x41, 0x41, 0x22, 0x1C},
    ['E'] = {0x7F, 0x49, 0x49, 0x49, 0x41},
    ['F'] = {0x7F, 0x09, 0x09, 0x09, 0x01},
    ['G'] = {0x3E, 0x41, 0x49, 0x49, 0x7A},
    ['H'] = {0x7F, 0x08, 0x08, 0x08, 0x7F},
    ['I'] = {0x00, 0x41, 0x7F, 0x41, 0x00},
    ['J'] = {0x20, 0x40, 0x41, 0x3F, 0x01},
    ['K'] = {0x7F, 0x08, 0x14, 0x22, 0x41},
    ['L'] = {0x7F, 0x40, 0x40, 0x40, 0x40},
    ['M'] = {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    ['N'] = {0x7F, 0x04, 0x08, 0x10, 0x7F},
    ['O'] = {0x3E, 0x41, 0x41, 0x41, 0x3E},
    ['P'] = {0x7F, 0x09, 0x09, 0x09, 0x06},
    ['Q'] = {0x3E, 0x41, 0x51, 0x21, 0x5E},
    ['R'] = {0x7F, 0x09, 0x19, 0x29, 0x46},
    ['S'] = {0x46, 0x49, 0x49, 0x49, 0x31},
    ['T'] = {0x01, 0x01, 0x7F, 0x01, 0x01},
    ['U'] = {0x3F, 0x40, 0x40, 0x40, 0x3F},
    ['V'] = {0x1F, 0x20, 0x40, 0x20, 0x1F},
    ['W'] = {0x7F, 0x20, 0x18, 0x20, 0x7F},
    ['X'] = {0x63, 0x14, 0x08, 0x14, 0x63},
    ['Y'] = {0x07, 0x08, 0x70, 0x08, 0x07},
    ['Z'] = {0x61, 0x51, 0x49, 0x45, 0x43}
};
#define FONT_COUNT (sizeof(FONT5x7) / sizeof(FONT5x7[0]))

/* DrvSYS_Delay() 一次最多 335000 us，較長的延遲分段等待 */
static void delay_us(uint32_t us)
{
    while (us > 300000) {
        DrvSYS_Delay(300000);
        us -= 300000;
    }
    if (us > 0) DrvSYS_Delay(us);
}

/* ---------------- 點陣 LCD 緩衝區 (128x64) ---------------- */
static uint8_t fb[8][128];

static void fb_clear(void)
{
    memset(fb, 0x00, sizeof(fb));
}

/* 把整個 framebuffer 送到 LCD。
 * 這塊 LCD 的欄位是左右相反的：畫面 x 對應控制器欄位 129 - x（和 Show_Word() 一致），
 * 所以每一頁從欄位 2 開始寫，資料由 x = 127 往 x = 0 送；每個位元組 bit0 是最上面的點。 */
static void fb_update(void)
{
    int page, x;
    for (page = 0; page < 8; page++) {
        SetPACA((unsigned char)page, 2);
        for (x = 127; x >= 0; x--) WriteData(fb[page][x]);
    }
}

static void fb_set_pixel(int x, int y, uint8_t color)
{
    if (x < 0 || x >= 128 || y < 0 || y >= 64) return;
    if (color) fb[y >> 3][x] |=  (1 << (y & 7));
    else       fb[y >> 3][x] &= ~(1 << (y & 7));
}

static void fb_clear_rect(int x, int y, int w, int h)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            fb_set_pixel(i, j, 0);
}

static void fb_draw_line(int x0, int y0, int x1, int y1, uint8_t color)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    while (1) {
        fb_set_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void fb_draw_thick_line(int x0, int y0, int x1, int y1, uint8_t color)
{
    fb_draw_line(x0, y0, x1, y1, color);
    fb_draw_line(x0 + 1, y0, x1 + 1, y1, color);
    fb_draw_line(x0, y0 + 1, x1, y1 + 1, color);
}

static void fb_draw_char(int x, int y, char ch)
{
    uint8_t c = (uint8_t)ch;
    int i, j;
    if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 'a' + 'A');  /* 小寫用大寫字型顯示 */
    if (c >= FONT_COUNT) return;                              /* 超出字型表範圍就不畫 */
    for (i = 0; i < 5; i++) {
        uint8_t line = FONT5x7[c][i];
        for (j = 0; j < 7; j++) {
            if (line & (1 << j)) fb_set_pixel(x + i, y + j, 1);
        }
    }
}

static void fb_draw_string(int x, int y, const char *str)
{
    while (*str) {
        fb_draw_char(x, y, *str);
        x += 6;
        str++;
    }
}

static void draw_big_x(int cx, int cy)
{
    int i;
    for (i = -7; i <= 7; i++) {
        fb_set_pixel(cx + i, cy + i, 1);
        fb_set_pixel(cx + i + 1, cy + i, 1);
        fb_set_pixel(cx + i, cy - i, 1);
        fb_set_pixel(cx + i + 1, cy - i, 1);
    }
}

static void draw_big_o(int cx, int cy)
{
    int x = 0, y = 7, d = 3 - (2 * 7);
    while (x <= y) {
        fb_set_pixel(cx + x, cy + y, 1); fb_set_pixel(cx - x, cy + y, 1);
        fb_set_pixel(cx + x, cy - y, 1); fb_set_pixel(cx - x, cy - y, 1);
        fb_set_pixel(cx + y, cy + x, 1); fb_set_pixel(cx - y, cy + x, 1);
        fb_set_pixel(cx + y, cy - x, 1); fb_set_pixel(cx - y, cy - x, 1);
        if (d < 0) d += (4 * x) + 6;
        else { d += 4 * (x - y) + 10; y--; }
        x++;
    }
}

/* ============================================================
 * 七段顯示器：Timer0 中斷驅動（2.5ms 自動掃描）
 * TMR0_IRQHandler 由 DrvTIMER.c 提供，這裡用 DrvTIMER_SetTimerEvent 註冊回呼
 * ============================================================ */
static void Timer0_Tick(uint32_t data)
{
    (void)data;
    close_seven_segment();
    show_seven_segment(segIdx, segDigit[segIdx]);
    segIdx = (segIdx + 1) & 0x03;
    blinkTick++;

    /* 每步倒數：每 TIMER_HZ 次中斷 = 1 秒 */
    if (timerRunning) {
        if (++tickCount >= TIMER_HZ) {
            tickCount = 0;
            if (timeLeft > 0) timeLeft--;
        }
    }
}

/* SW_INT 按鈕（GPB15）外部中斷：只設旗標，真正的處理交給主程式 */
void EINT1Callback(void)
{
    menuRequest = 1;
}

static void Init_MenuButton(void)
{
    DrvGPIO_Open(E_GPB, 15, E_IO_INPUT);
    DrvGPIO_EnableEINT1(E_IO_FALLING, E_MODE_EDGE, EINT1Callback);
}

static void start_turn_timer(void)
{
    timerRunning = 0;
    tickCount    = 0;
    timeLeft     = TURN_TIME_SEC;
    timerRunning = 1;
}

static void stop_turn_timer(void)
{
    timerRunning = 0;
}

static void Init_Timer0(void)
{
    DrvTIMER_Init();
    DrvTIMER_Open(E_TMR0, TIMER_HZ, E_PERIODIC_MODE);
    DrvTIMER_SetTimerEvent(E_TMR0, 1, Timer0_Tick, 0);   /* 每次中斷都呼叫 */
    DrvTIMER_EnableInt(E_TMR0);
    DrvTIMER_Start(E_TMR0);
}

static void update_score(void)
{
    segDigit[3] = robotScore  / 10;      /* 左：P2 / robot 十位 */
    segDigit[2] = robotScore  % 10;      /*     個位 */
    segDigit[1] = userScore / 10;      /* 右：P1 / 玩家 十位 */
    segDigit[0] = userScore % 10;      /*     個位 */
}

/* ============================================================
 * 蜂鳴器 (GPB11)：用 GPIO 輸出方波產生音高，Low = 響、High = 停
 * 結束時一定拉回 High，確保不會一直響
 * ============================================================ */
static void buzzer_init(void)
{
    DrvGPIO_Open(E_GPB, 11, E_IO_OUTPUT);
    DrvGPIO_SetBit(E_GPB, 11);
}

static void play_tone(uint32_t freq, uint32_t ms)
{
    uint32_t half, cycles, i;
    if (freq == 0) {                       /* 休止符 */
        DrvGPIO_SetBit(E_GPB, 11);
        delay_us(ms * 1000);
        return;
    }
    half   = 500000UL / freq;              /* 半週期 (us) */
    cycles = freq * ms / 1000UL;
    for (i = 0; i < cycles; i++) {
        DrvGPIO_ClrBit(E_GPB, 11);
        DrvSYS_Delay(half);
        DrvGPIO_SetBit(E_GPB, 11);
        DrvSYS_Delay(half);
    }
    DrvGPIO_SetBit(E_GPB, 11);
}

/* ============================================================
 * RGB LED (GPA12~14) & GPC12~15 LED
 * ============================================================ */
typedef enum { RGB_OFF, RGB_GREEN, RGB_BLUE, RGB_RED } RGB_COLOR;

static void rgb_set(RGB_COLOR c)
{
    DrvGPIO_SetBit(E_GPA, 12);
    DrvGPIO_SetBit(E_GPA, 13);
    DrvGPIO_SetBit(E_GPA, 14);

    if (c == RGB_GREEN) DrvGPIO_ClrBit(E_GPA, 13);
    else if (c == RGB_BLUE)  DrvGPIO_ClrBit(E_GPA, 12);
    else if (c == RGB_RED)   DrvGPIO_ClrBit(E_GPA, 14);
}

static void update_streak_leds(void)
{
    uint8_t i;
    for (i = 0; i < 4; i++) {
        if (i < winStreak) DrvGPIO_ClrBit(E_GPC, 12 + i);
        else              DrvGPIO_SetBit(E_GPC, 12 + i);
    }
}

/* ============================================================
 * Keypad 掃描與密技辨識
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

/* 密技檢查狀態機：5 -> 5 -> 5 -> 2 -> 8 -> 4 -> 6 (只在 MODE_PVE 有效) */
static void check_cheat_sequence(uint8_t k)
{
    static const uint8_t seq[7] = {5, 5, 5, 2, 8, 4, 6};
    static uint8_t seqIdx = 0;

    /* 雙人對戰模式完全忽略密技，保持公平 */
    if (gameMode != MODE_PVE) {
        seqIdx = 0;
        return;
    }

    if (k == seq[seqIdx]) {
        seqIdx++;
        if (seqIdx == 7) {
            cheatActive = 1;
            seqIdx = 0;
            play_tone(1760, 80);
            play_tone(2349, 120);
        }
    } else {
        seqIdx = (k == seq[0]) ? 1 : 0;
    }
}

/* 讀一次按鍵（含去彈跳），沒按回傳 0；按了會等放開才回傳 */
static uint8_t read_key_once(void)
{
    uint8_t k = ScanKey();
    if (k == 0) return 0;
    delay_us(20000);
    if (ScanKey() != k) return 0;
    while (ScanKey() != 0) delay_us(1000);
    delay_us(20000);
    check_cheat_sequence(k);
    return k;
}

/* 等任意鍵；按了 SW_INT 回傳 KEY_MENU */
static uint8_t get_key(void)
{
    uint8_t k;
    while (1) {
        if (menuRequest) return KEY_MENU;
        seedCnt++;
        k = read_key_once();
        if (k != 0) return k;
        delay_us(1000);
    }
}

/* ============================================================
 * 遊戲盤面圖形繪製
 * ============================================================ */
static void get_cell_center(int idx, int *cx, int *cy)
{
    int col = idx % 3;
    int row = idx / 3;
    *cx = 10 + col * 21;
    *cy = 10 + row * 21;
}

/* 只重畫一格（show=0 時把棋子藏起來），閃爍用 */
static void draw_cell(int idx, int show)
{
    int cx, cy;
    get_cell_center(idx, &cx, &cy);
    fb_clear_rect(cx - 9, cy - 9, 19, 19);
    if (!show) return;
    if (board[idx] == USER)       draw_big_x(cx, cy);
    else if (board[idx] == robot) draw_big_o(cx, cy);
}

/* 右側面板第 38 行：倒數秒數（只畫進 framebuffer） */
static void draw_timer_text(uint8_t sec)
{
    char buf[8];
    buf[0] = 'T'; buf[1] = 'I'; buf[2] = 'M'; buf[3] = 'E'; buf[4] = ':';
    buf[5] = (char)('0' + sec / 10);
    buf[6] = (char)('0' + sec % 10);
    buf[7] = '\0';
    fb_clear_rect(66, 36, 62, 10);
    fb_draw_string(68, 38, buf);
}

/* 右下角狀態列：先清掉舊字再寫，避免文字重疊 */
static void show_status(const char *status)
{
    fb_clear_rect(66, 48, 62, 10);
    fb_draw_string(68, 50, status);
    fb_update();
}

static const char *level_label(void)
{
    if (aiLevel == LEVEL_EASY) return "CPU:EASY";
    if (aiLevel == LEVEL_HARD) return "CPU:HARD";
    return "CPU:NORM";
}

static void draw_board_gui(const char *status, int flashIdx)
{
    int i, cx, cy;
    char hint[2];
    fb_clear();

    /* 井字框 */
    fb_draw_line(21, 1, 21, 62, 1);
    fb_draw_line(42, 1, 42, 62, 1);
    fb_draw_line(1, 21, 62, 21, 1);
    fb_draw_line(1, 42, 62, 42, 1);

    /* 繪製 9 格 */
    for (i = 0; i < 9; i++) {
        if (i == flashIdx) continue;
        get_cell_center(i, &cx, &cy);

        if (board[i] == USER) {
            draw_big_x(cx, cy);
        } else if (board[i] == robot) {
            draw_big_o(cx, cy);
        } else {
            hint[0] = '1' + i;
            hint[1] = '\0';
            fb_draw_string(cx - 2, cy - 3, hint);
        }
    }

    /* 右側面板 */
    if (gameMode == MODE_PVE) {
        fb_draw_string(68, 4, level_label());
        fb_draw_string(68, 16, "U:X C:O");
        if (cheatActive) {
            fb_draw_string(68, 28, "*CHEAT*");
        }
    } else {
        fb_draw_string(68, 4, "2-PLAYER");
        fb_draw_string(68, 16, "P1:X P2:O");
    }

    if (timerRunning) draw_timer_text(timeLeft);

    fb_draw_string(68, 50, status);
    fb_update();
}

/* 等玩家按 1~9，同時顯示倒數；blinkCell >= 0 時那一格會閃爍。
 * 回傳按鍵、KEY_TIMEOUT 或 KEY_MENU（回傳前會把閃爍的棋子畫回來） */
static uint8_t get_key_timed(int blinkCell)
{
    uint8_t k, shown = 0xFF, phase = 0xFF, p;
    while (1) {
        if (menuRequest) { k = KEY_MENU; break; }
        if (timeLeft != shown) {               /* 秒數變了才重畫，減少 SPI 傳輸 */
            shown = timeLeft;
            draw_timer_text(shown);
            fb_update();
            if (shown > 0 && shown <= 3) play_tone(1800, 40);  /* 最後 3 秒提示音 */
        }
        if (shown == 0) { k = KEY_TIMEOUT; break; }
        if (blinkCell >= 0) {
            p = (uint8_t)((blinkTick / BLINK_TICKS) & 1);
            if (p != phase) {                  /* 亮暗切換時才重畫 */
                phase = p;
                draw_cell(blinkCell, p == 0);
                fb_update();
            }
        }
        seedCnt++;
        k = read_key_once();
        if (k != 0) break;
        delay_us(1000);
    }
    if (blinkCell >= 0 && phase == 1) {        /* 停在「暗」的時候要畫回來 */
        draw_cell(blinkCell, 1);
        fb_update();
    }
    return k;
}

static void draw_win_line(int lineIdx)
{
    int x0, y0, x1, y1;
    get_cell_center(LINES[lineIdx][0], &x0, &y0);
    get_cell_center(LINES[lineIdx][2], &x1, &y1);

    if (lineIdx < 3)       { x0 = 3;  x1 = 60; }
    else if (lineIdx < 6)  { y0 = 3;  y1 = 60; }
    else if (lineIdx == 6) { x0 = 4;  y0 = 4;  x1 = 59; y1 = 59; }
    else                   { x0 = 59; y0 = 4;  x1 = 4;  y1 = 59; }

    fb_draw_thick_line(x0, y0, x1, y1, 1);
    fb_update();
}

/* ============================================================
 * 遊戲邏輯與 AI
 * ============================================================ */
static int get_winning_line(uint8_t who)
{
    int i;
    for (i = 0; i < 8; i++) {
        if (board[LINES[i][0]] == who &&
            board[LINES[i][1]] == who &&
            board[LINES[i][2]] == who) return i;
    }
    return -1;
}

/* ---------- 消失規則：下子／悔棋 ---------- */
static void reset_pieces(void)
{
    memset(board, EMPTY, sizeof(board));
    pieceCnt[USER] = 0;
    pieceCnt[robot] = 0;
}

/* who 已經有 3 子時，回傳下一步會消失的那一格；否則 -1 */
static int oldest_piece(uint8_t who)
{
    return (pieceCnt[who] == MAX_PIECES) ? pieceQ[who][0] : -1;
}

/* 在 cell 下一子；如果已經有 3 子，最早那顆消失。回傳消失的格子，沒有則 -1 */
static int place_piece(uint8_t who, int cell)
{
    int removed = -1, j;
    board[cell] = who;
    if (pieceCnt[who] == MAX_PIECES) {
        removed = pieceQ[who][0];
        board[removed] = EMPTY;
        for (j = 0; j < MAX_PIECES - 1; j++) pieceQ[who][j] = pieceQ[who][j + 1];
        pieceQ[who][MAX_PIECES - 1] = (uint8_t)cell;
    } else {
        pieceQ[who][pieceCnt[who]++] = (uint8_t)cell;
    }
    return removed;
}

/* place_piece 的反操作，AI 搜尋時用來還原盤面 */
static void undo_piece(uint8_t who, int cell, int removed)
{
    int j;
    board[cell] = EMPTY;
    if (removed >= 0) {
        for (j = MAX_PIECES - 1; j > 0; j--) pieceQ[who][j] = pieceQ[who][j - 1];
        pieceQ[who][0] = (uint8_t)removed;
        board[removed] = who;
    } else {
        pieceCnt[who]--;
    }
}

/* 找 who 下一步能連線的格子（已考慮自己最舊那顆會消失） */
static int find_winning_move(uint8_t who)
{
    int i, win, rem;
    for (i = 0; i < 9; i++) {
        if (board[i] != EMPTY) continue;
        rem = place_piece(who, i);
        win = (get_winning_line(who) >= 0);
        undo_piece(who, i, rem);
        if (win) return i;
    }
    return -1;
}

static int random_empty(const uint8_t *list, int n)
{
    int cand[9], c = 0, i;
    for (i = 0; i < n; i++) {
        if (board[list[i]] == EMPTY) cand[c++] = list[i];
    }
    if (c == 0) return -1;
    return cand[rand() % c];
}

/* 電腦下在 m 之後，玩家下一步能不能直接連線？
 * （電腦下子時自己最舊那顆會消失，可能剛好讓出玩家要的格子，所以要實際模擬） */
static int user_wins_after(int m)
{
    int rem, w;
    rem = place_piece(robot, m);
    w = (find_winning_move(USER) >= 0);
    undo_piece(robot, m, rem);
    return w;
}

/* NORMAL：能贏就贏 → 避開會讓玩家下一步連線的格子 → 搶中間 → 角落 → 其他 */
static int robot_move_normal(void)
{
    static const uint8_t prefer[9] = {0, 2, 6, 8, 1, 3, 5, 7, 4};   /* 角落優先 */
    static const uint8_t all[9]    = {0,1,2,3,4,5,6,7,8};
    uint8_t safe[9];
    int m, i, n = 0, corners = 0;

    if ((m = find_winning_move(robot)) >= 0) return m;

    for (i = 0; i < 9; i++) {
        m = prefer[i];
        if (board[m] == EMPTY && !user_wins_after(m)) {
            safe[n++] = (uint8_t)m;
            if (i < 4) corners++;
        }
    }
    if (n == 0) return random_empty(all, 9);                 /* 怎麼下都擋不住 */
    for (i = 0; i < n; i++)
        if (safe[i] == 4 && (rand() % 4) != 0) return 4;     /* 中間 */
    if (corners > 0) return safe[rand() % corners];          /* 角落 */
    return safe[rand() % n];
}

/* EASY：能贏就贏，其他隨便下，不會擋玩家 */
static int robot_move_easy(void)
{
    static const uint8_t all[9] = {0,1,2,3,4,5,6,7,8};
    int m;
    if ((m = find_winning_move(robot)) >= 0) return m;
    return random_empty(all, 9);
}

/* 搜尋順序：中間 → 角落 → 邊，讓 alpha-beta 剪枝更早生效 */
static const uint8_t SEARCH_ORDER[9] = {4, 0, 2, 6, 8, 1, 3, 5, 7};

/* minimax + alpha-beta：從 robot 角度評分，越快贏分數越高、越慢輸分數越高。
 * 消失規則下棋盤永遠不會下滿、遊戲可能一直下去，所以只往後看 HARD_DEPTH 步，
 * 看不到勝負就當 0 分 */
static int minimax(uint8_t turn, int depth, int alpha, int beta)
{
    int n, i, score, best, rem;

    if (depth >= HARD_DEPTH) return 0;

    best = (turn == robot) ? -1000 : 1000;
    for (n = 0; n < 9; n++) {
        i = SEARCH_ORDER[n];
        if (board[i] != EMPTY) continue;
        rem = place_piece(turn, i);
        if (get_winning_line(turn) >= 0)      /* 這一步直接連線 */
            score = (turn == robot) ? 100 - depth : depth - 100;
        else
            score = minimax(turn == robot ? USER : robot, depth + 1, alpha, beta);
        undo_piece(turn, i, rem);
        if (turn == robot) {
            if (score > best) best = score;
            if (best > alpha) alpha = best;
        } else {
            if (score < best) best = score;
            if (best < beta)  beta  = best;
        }
        if (alpha >= beta) break;   /* 剪枝 */
    }
    return best;
}

/* HARD：每一格都往後搜尋，分數一樣的格子隨機挑一個 */
static int robot_move_hard(void)
{
    int n, i, score, best = -1000, move = -1, ties = 0, rem;
    for (n = 0; n < 9; n++) {
        i = SEARCH_ORDER[n];
        if (board[i] != EMPTY) continue;
        rem = place_piece(robot, i);
        if (get_winning_line(robot) >= 0) score = 100;
        else score = minimax(USER, 1, -1000, 1000);
        undo_piece(robot, i, rem);
        if (score > best) {
            best = score; move = i; ties = 1;
        } else if (score == best) {
            ties++;
            if (rand() % ties == 0) move = i;
        }
    }
    return move;
}

static int robot_move(void)
{
    if (aiLevel == LEVEL_EASY) return robot_move_easy();
    if (aiLevel == LEVEL_HARD) return robot_move_hard();
    return robot_move_normal();
}

/* 密技必勝引擎：挑選包含 chosenCell 且破壞最小的線，自動強行補成三連線 */
static void execute_cheat_win(int chosenCell)
{
    int i, j;
    int bestLine = -1;
    int minRobotCount = 99;

    board[chosenCell] = USER;

    /* 尋找包含剛下格子中，被 robot(O) 佔據最少的一條線 */
    for (i = 0; i < 8; i++) {
        int containsChosen = 0;
        int robotCount = 0;
        for (j = 0; j < 3; j++) {
            if (LINES[i][j] == chosenCell) containsChosen = 1;
            if (board[LINES[i][j]] == robot) robotCount++;
        }
        if (containsChosen && robotCount < minRobotCount) {
            minRobotCount = robotCount;
            bestLine = i;
        }
    }

    if (bestLine == -1) bestLine = 0;

    /* 將該線全部強制設為 USER，確保此手必勝 */
    board[LINES[bestLine][0]] = USER;
    board[LINES[bestLine][1]] = USER;
    board[LINES[bestLine][2]] = USER;
}

/* ============================================================
 * 獲勝慶祝
 * ============================================================ */
static void win_celebration(void)
{
    static const uint32_t melody[][2] = {
        {523,120},{659,120},{784,120},{1047,250},{0,50},
        {784,120},{1047,400},{0,70},
        {880,120},{988,120},{1047,120},{1175,120},{1319,450}
    };
    const int N = sizeof(melody) / sizeof(melody[0]);
    int i;
    RGB_COLOR colors[3] = {RGB_RED, RGB_GREEN, RGB_BLUE};

    for (i = 0; i < N; i++) {
        rgb_set(colors[i % 3]);
        play_tone(melody[i][0], melody[i][1]);
    }
    rgb_set(RGB_GREEN);
}

/* ============================================================
 * 開機選單
 * ============================================================ */
static void reset_scores(void)
{
    userScore = 0;
    robotScore = 0;
    winStreak = 0;
    update_score();
    update_streak_leds();
}

/* 人機模式的難度選單 */
static void show_level_menu(void)
{
    uint8_t k;
    fb_clear();
    fb_draw_string(26, 2,  "SELECT LEVEL");
    fb_draw_string(14, 18, "1: EASY");
    fb_draw_string(14, 30, "2: NORMAL");
    fb_draw_string(14, 42, "3: HARD");
    fb_update();

    while (1) {
        k = get_key();
        if (k == KEY_MENU) { menuRequest = 0; continue; }  /* 已經在選單裡，忽略 */
        if (k >= 1 && k <= 3) { aiLevel = k; break; }
        play_tone(200, 100);
    }
    play_tone(1200, 80);
}

static void draw_main_menu(void)
{
    fb_clear();
    fb_draw_string(32, 2,  "TIC-TAC-TOE");
    fb_draw_string(14, 16, "1: VS CPU");
    fb_draw_string(14, 28, "2: 2-PLAYER");
    fb_draw_string(14, 40, "3: RESET SCORE");
    fb_draw_string(14, 54, "SELECT (1-3)");
    fb_update();
}

static void show_menu(void)
{
    uint8_t k;

    stop_turn_timer();
    rgb_set(RGB_OFF);
    delay_us(200000);   /* 等按鈕彈跳結束再清旗標 */
    menuRequest = 0;
    draw_main_menu();

    while (1) {
        k = get_key();
        if (k == KEY_MENU) { menuRequest = 0; continue; }  /* 已經在選單裡，忽略 */
        if (k == 1) { gameMode = MODE_PVE; show_level_menu(); break; }
        if (k == 2) { gameMode = MODE_PVP; break; }
        if (k == 3) {
            reset_scores();
            play_tone(1047, 80); play_tone(784, 120);
            continue;
        }
        play_tone(200, 100);
    }
    cheatActive = 0; /* 切換模式重設密技 */
    menuRequest = 0;
    play_tone(1200, 80);
}

/* 玩家（P1 或 P2）下一步，有倒數計時。回傳 MOVE_OK / MOVE_TIMEOUT / MOVE_MENU */
static uint8_t human_turn(uint8_t who)
{
    uint8_t k;
    int blinkCell = oldest_piece(who);   /* 已有 3 子：最舊那顆閃爍提示 */

    start_turn_timer();
    draw_timer_text(timeLeft);
    fb_update();

    while (1) {
        k = get_key_timed(blinkCell);
        if (k == KEY_MENU || k == KEY_TIMEOUT) break;
        if (k >= 1 && k <= 9) {
            /* VS robot 模式且密技已啟動：直接亂按任一格都會自動獲勝！ */
            if (who == USER && gameMode == MODE_PVE && cheatActive) {
                execute_cheat_win(k - 1);
                cheatActive = 0; /* 密技生效後自動關閉 */
                break;
            }
            /* 正常下棋：格子不能被佔用 */
            if (board[k - 1] == EMPTY) {
                place_piece(who, k - 1);   /* 已有 3 子時，最舊那顆會消失 */
                break;
            }
        }
        play_tone(220, 100); /* 佔用警告音 */
    }
    stop_turn_timer();

    if (k == KEY_MENU) return MOVE_MENU;
    if (k == KEY_TIMEOUT) {
        /* 時間到：這一步跳過，換對方 */
        draw_board_gui("TIME UP!", -1);
        play_tone(330, 150);
        play_tone(220, 300);
        delay_us(500000);
        return MOVE_TIMEOUT;
    }
    play_tone(who == USER ? 1500 : 1000, 30); /* 落子音效 */
    return MOVE_OK;
}

/* ============================================================
 * 單局流程
 * ============================================================ */
static void play_round(int userFirst)
{
    uint8_t turn = userFirst ? USER : robot;
    int m, winLine;

    int old, i;

    reset_pieces();

    while (1) {
        if (turn == USER) {
            rgb_set(RGB_GREEN);
            draw_board_gui(gameMode == MODE_PVE ? "YOUR TURN" : "P1 TURN", -1);
            if (human_turn(USER) == MOVE_MENU) return;

        } else {
            /* robot 或 Player 2 回合 */
            if (gameMode == MODE_PVE) {
                rgb_set(RGB_BLUE);
                old = oldest_piece(robot);
                if (old >= 0) {
                    /* 電腦已有 3 子：先閃爍提示哪一顆要消失 */
                    for (i = 0; i < 2; i++) {
                        draw_board_gui("THINKING", old);
                        delay_us(150000);
                        draw_board_gui("THINKING", -1);
                        delay_us(150000);
                    }
                } else {
                    draw_board_gui("THINKING", -1);
                    delay_us(400000);
                }

                m = robot_move();
                if (m >= 0 && m < 9) {
                    place_piece(robot, m);

                    play_tone(900, 40); /* 電腦落子音效 */

                    /* 剛下的格子閃爍兩次提示 */
                    draw_board_gui("CPU MOVED", m);
                    delay_us(120000);
                    draw_board_gui("CPU MOVED", -1);
                    delay_us(120000);
                    draw_board_gui("CPU MOVED", m);
                    delay_us(120000);
                    draw_board_gui("CPU MOVED", -1);
                }
            } else {
                /* PvP 模式 P2 回合 (密技對 P2 完全無效) */
                rgb_set(RGB_BLUE);
                draw_board_gui("P2 TURN", -1);
                if (human_turn(robot) == MOVE_MENU) return; /* P2 也用 robot 代表 O */
            }
        }

        /* 檢查獲勝者 */
        winLine = get_winning_line(USER);
        if (winLine >= 0) {
            draw_board_gui("WIN!", -1);
            draw_win_line(winLine);

            if (userScore < 99) userScore++;
            if (winStreak < 4)  winStreak++;
            update_score();
            update_streak_leds();

            delay_us(1000000);

            if (winStreak == 4) {
                play_tone(1047, 100); play_tone(1319, 100);
                play_tone(1568, 100); play_tone(2093, 300);
            }

            win_celebration();
            show_status("PRESS KEY");
            break;
        }

        winLine = get_winning_line(robot);
        if (winLine >= 0) {
            draw_board_gui("LOSE!", -1);
            draw_win_line(winLine);

            if (robotScore < 99) robotScore++;
            winStreak = 0;
            update_score();
            update_streak_leds();

            rgb_set(RGB_RED);
            delay_us(800000);
            play_tone(330, 250);
            play_tone(262, 500);

            show_status("PRESS KEY");
            break;
        }

        /* 消失規則下棋盤最多 6 子，不會下滿，所以沒有平手 */
        turn = (turn == USER) ? robot : USER;
    }

    get_key(); /* 按任意鍵開下一局（按 SW_INT 則回選單） */
}

/* ============================================================
 * main
 * ============================================================ */
int main(void)
{
    int userFirst = 1;
    uint8_t i;

    /* 1. 系統時脈設定 (50MHz) */
    UNLOCKREG();
    DrvSYS_Open(50000000);
    LOCKREG();

    /* 2. 週邊初始化 */
    Initial_pannel();
    OpenKeyPad();
    buzzer_init();

    /* RGB LED (GPA12~14) */
    for (i = 12; i <= 14; i++) {
        DrvGPIO_Open(E_GPA, i, E_IO_OUTPUT);
        DrvGPIO_SetBit(E_GPA, i);
    }

    /* 七段顯示器：段 GPE0~7、位 GPC4~7 */
    for (i = 0; i < 8; i++) DrvGPIO_Open(E_GPE, i, E_IO_OUTPUT);
    for (i = 4; i < 8; i++) DrvGPIO_Open(E_GPC, i, E_IO_OUTPUT);
    close_seven_segment();

    /* 連勝 LED (GPC12~15) */
    for (i = 12; i <= 15; i++) {
        DrvGPIO_Open(E_GPC, i, E_IO_OUTPUT);
        DrvGPIO_SetBit(E_GPC, i);
    }

    /* 3. 啟動 Timer0 中斷（七段掃描 + 倒數計時）與 SW_INT 按鈕中斷 */
    Init_Timer0();
    Init_MenuButton();
    update_score();
    update_streak_leds();

    /* 4. 主迴圈：選單 → 連續對局，按 SW_INT 回選單 */
    while (1) {
        show_menu();
        srand(seedCnt);
        while (!menuRequest) {
            play_round(userFirst);
            userFirst = !userFirst;
        }
    }
}
