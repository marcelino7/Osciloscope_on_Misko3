/*
 * ui.c - start menu and 2-channel oscilloscope for MiSKo3 (STM32G474)
 *
 * CH1 = PA0 (ADC1), CH2 = PA1 (ADC2). Inputs must stay between 0 and 3.3 V.
 * PA4 (DAC) puts out a test sine while the scope screen is open.
 */
#include "main.h"
#include "lcd.h"
#include "stdio.h"
#include "string.h"
#include "ui.h"

/* hardware handles and flags that live in main.c */
extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern TIM_HandleTypeDef htim2;
extern TIM_HandleTypeDef htim6;
extern volatile uint8_t dma_done;
extern volatile uint8_t button_flag;

#define TIMER_CLOCK   144000000UL

/* ------------------------------ buttons ------------------------------ */

typedef enum { BTN_NONE, BTN_OK, BTN_ESC, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT } btn_t;

/* OK (PC15) uses the EXTI flag. The other five are polled. */
static const struct { GPIO_TypeDef *port; uint16_t pin; btn_t id; } keys[] =
{
    { GPIOC, GPIO_PIN_14, BTN_ESC   },
    { GPIOG, GPIO_PIN_0,  BTN_UP    },
    { GPIOG, GPIO_PIN_1,  BTN_DOWN  },
    { GPIOG, GPIO_PIN_6,  BTN_LEFT  },
    { GPIOG, GPIO_PIN_8,  BTN_RIGHT },
};
#define NUM_KEYS (sizeof(keys) / sizeof(keys[0]))

static void buttons_init(void)
{
    /* GPIO port clocks are already on (MX_GPIO_Init) */
    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    for (unsigned i = 0; i < NUM_KEYS; i++)
    {
        gpio.Pin = keys[i].pin;
        HAL_GPIO_Init(keys[i].port, &gpio);
    }
}

/* Returns a button once per press (debounced), otherwise BTN_NONE. */
static btn_t button_pressed(void)
{
    static uint8_t was_down[NUM_KEYS];

    if (button_flag)
    {
        HAL_Delay(20);
        button_flag = 0;
        if (HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_15) == GPIO_PIN_RESET)
            return BTN_OK;
    }

    for (unsigned i = 0; i < NUM_KEYS; i++)
    {
        if (HAL_GPIO_ReadPin(keys[i].port, keys[i].pin) != GPIO_PIN_RESET)
        {
            was_down[i] = 0;
        }
        else if (!was_down[i])
        {
            HAL_Delay(20);
            if (HAL_GPIO_ReadPin(keys[i].port, keys[i].pin) == GPIO_PIN_RESET)
            {
                was_down[i] = 1;
                return keys[i].id;
            }
        }
    }
    return BTN_NONE;
}

/* ---------------------------- start menu ----------------------------- */

static void menu_item(int y, const char *text, int selected)
{
    UG_COLOR back = selected ? C_YELLOW : C_BLACK;

    UG_FillFrame(50, y, 269, y + 40, back);
    UG_DrawLine(50, y, 269, y, C_YELLOW);
    UG_DrawLine(50, y + 40, 269, y + 40, C_YELLOW);
    UG_DrawLine(50, y, 50, y + 40, C_YELLOW);
    UG_DrawLine(269, y, 269, y + 40, C_YELLOW);

    UG_FontSelect(&FONT_12X20);
    UG_SetBackcolor(back);
    UG_SetForecolor(selected ? C_BLACK : C_WHITE);
    UG_PutString(160 - (int)strlen(text) * 13 / 2, y + 11, text);
    UG_SetBackcolor(C_BLACK);
    UG_SetForecolor(C_WHITE);
    UG_FontSelect(&FONT_8X12);
}

static void menu_items(int selected)
{
    menu_item(90, "Bode analyzer", selected == 0);
    menu_item(145, "Oscilloscope", selected == 1);
}

static void menu_draw(int selected)
{
    LCD_ClearScreen();
    UG_FontSelect(&FONT_16X26);
    UG_PutString(75, 24, "MiSKo3 Lab");
    UG_FontSelect(&FONT_8X12);
    UG_PutString(93, 58, "STM32G474 board");
    menu_items(selected);
    UG_PutString(52, 216, "UP/DOWN select    OK start");
}

/* --------------------------- Bode screen ----------------------------- */

static void bode_screen(void)
{
    int sweep = 1;

    while (1)
    {
        if (sweep)
        {
            bode_run();
            UG_PutString(10, 224, "OK sweep  ESC menu");
            button_flag = 0;          /* ignore OK pressed during the sweep */
            sweep = 0;
        }

        btn_t b = button_pressed();
        if (b == BTN_OK)  sweep = 1;
        if (b == BTN_ESC) return;
    }
}

/* --------------------------- oscilloscope ---------------------------- */

#define CAPTURE   600       /* samples per channel taken in one go      */
#define WIDTH     300       /* samples shown: one per pixel column      */
#define X0        10
#define Y_TOP     30
#define Y_BOTTOM  210       /* 180 px = 0 to 3.3 V, 6 divisions         */
#define DIV_PX    30        /* one grid square                          */

/* sample rate = 30 pixels / (time per division) */
static const struct { uint32_t fs; const char *label; } timebase[] =
{
    { 300000, "0.1ms" }, { 150000, "0.2ms" }, { 60000, "0.5ms" },
    {  30000, "1ms"   }, {  15000, "2ms"   }, {  6000, "5ms"   },
    {   3000, "10ms"  },
};
#define NUM_TIMEBASES ((int)(sizeof(timebase) / sizeof(timebase[0])))

static const uint32_t test_freqs[] = { 50, 100, 160, 300, 500, 1000 };
#define NUM_TEST ((int)(sizeof(test_freqs) / sizeof(test_freqs[0])))

static uint32_t cap[CAPTURE];          /* low half = CH1, high half = CH2 */
static uint8_t  old1[WIDTH];           /* screen y of the previous traces */
static uint8_t  old2[WIDTH];
static int      have_old;

static uint16_t ch1(int i) { return cap[i] & 0xFFFF; }
static uint16_t ch2(int i) { return cap[i] >> 16; }

static int to_y(uint16_t v)
{
    return Y_BOTTOM - (int)(v * (uint32_t)(Y_BOTTOM - Y_TOP) / 4095);
}

/* Fill cap[] with both channels. A button pressed meanwhile goes to *key. */
static int scope_capture(uint32_t fs, btn_t *key)
{
    __HAL_TIM_SET_AUTORELOAD(&htim2, TIMER_CLOCK / fs - 1);
    __HAL_TIM_SET_COUNTER(&htim2, 0);

    HAL_ADC_Start(&hadc2);
    dma_done = 0;
    HAL_ADCEx_MultiModeStart_DMA(&hadc1, cap, CAPTURE);
    HAL_TIM_Base_Start(&htim2);

    uint32_t start = HAL_GetTick();
    while (dma_done == 0 && HAL_GetTick() - start < 1000)
    {
        btn_t b = button_pressed();
        if (b != BTN_NONE) *key = b;
    }

    HAL_TIM_Base_Stop(&htim2);
    HAL_ADCEx_MultiModeStop_DMA(&hadc1);
    return dma_done;
}

static void test_signal(uint32_t freq)
{
    __HAL_TIM_SET_AUTORELOAD(&htim6, TIMER_CLOCK / (100 * freq) - 1);
    __HAL_TIM_SET_COUNTER(&htim6, 0);
    HAL_TIM_Base_Start(&htim6);
    HAL_Delay(20);                      /* let the circuit settle */
}

static void grid_draw(void)
{
    for (int x = X0; x <= X0 + WIDTH; x += DIV_PX)
        UG_DrawLine(x, Y_TOP, x, Y_BOTTOM, C_DIM_GRAY);
    for (int y = Y_TOP; y <= Y_BOTTOM; y += DIV_PX)
        UG_DrawLine(X0, y, X0 + WIDTH, y, C_DIM_GRAY);
}

/*
 * Trigger + frequency: look for rising crossings of the middle level.
 * The signal must first drop below (level - hysteresis), so that noise
 * around the level does not count as a new crossing.
 */
static void analyse(uint32_t fs, int *trigger, float *freq,
                    float *vpp1, float *vpp2)
{
    int min1 = 4095, max1 = 0, min2 = 4095, max2 = 0;
    for (int i = 0; i < CAPTURE; i++)
    {
        int a = ch1(i), b = ch2(i);
        if (a < min1) min1 = a;
        if (a > max1) max1 = a;
        if (b < min2) min2 = b;
        if (b > max2) max2 = b;
    }
    *vpp1 = (max1 - min1) * 3.3f / 4095.0f;
    *vpp2 = (max2 - min2) * 3.3f / 4095.0f;

    int level = (min1 + max1) / 2;
    int hyst  = (max1 - min1) / 10 + 8;
    int armed = 0, count = 0, first = 0, last = 0;
    *trigger = -1;

    for (int i = 0; i < CAPTURE; i++)
    {
        int v = ch1(i);
        if (v < level - hyst)
        {
            armed = 1;
        }
        else if (armed && v >= level)
        {
            armed = 0;
            if (count == 0) first = i;
            last = i;
            count++;
            if (*trigger < 0 && i <= CAPTURE - WIDTH) *trigger = i;
        }
    }

    if (count >= 2 && *vpp1 > 0.1f)
        *freq = (float)fs * (count - 1) / (last - first);
    else
        *freq = 0;
}

static void traces_draw(int start)
{
    /* erase the old traces, repair the grid, draw the new ones */
    if (have_old)
    {
        for (int i = 1; i < WIDTH; i++)
        {
            UG_DrawLine(X0 + i - 1, old1[i - 1], X0 + i, old1[i], C_BLACK);
            UG_DrawLine(X0 + i - 1, old2[i - 1], X0 + i, old2[i], C_BLACK);
        }
    }
    grid_draw();

    for (int i = 0; i < WIDTH; i++)
    {
        old1[i] = to_y(ch1(start + i));
        old2[i] = to_y(ch2(start + i));
        if (i > 0)
        {
            UG_DrawLine(X0 + i - 1, old2[i - 1], X0 + i, old2[i], C_CYAN);
            UG_DrawLine(X0 + i - 1, old1[i - 1], X0 + i, old1[i], C_YELLOW);
        }
    }
    have_old = 1;
}

static void top_line(int tb, int test, int hold)
{
    char text[40];
    snprintf(text, sizeof(text), "%5s/div 0.55V/div  test %4luHz",
             timebase[tb].label, test_freqs[test]);
    UG_PutString(10, 4, text);
    UG_PutString(10, 18, hold ? "HOLD" : "RUN ");
}

static void bottom_line(float vpp1, float vpp2, float freq)
{
    char text[40];

    UG_SetForecolor(C_YELLOW);
    snprintf(text, sizeof(text), "CH1 %4.2fVpp", vpp1);
    UG_PutString(10, 215, text);

    UG_SetForecolor(C_CYAN);
    snprintf(text, sizeof(text), "CH2 %4.2fVpp", vpp2);
    UG_PutString(120, 215, text);

    UG_SetForecolor(C_WHITE);
    if (freq > 0)
        snprintf(text, sizeof(text), "%6.0fHz", freq);
    else
        snprintf(text, sizeof(text), "    --Hz");
    UG_PutString(232, 215, text);

    UG_PutString(10, 228, "<> time  ^v test  OK hold  ESC");
}

static void scope_screen(void)
{
    int tb = 4;              /* 2 ms/div  */
    int test = 2;            /* 160 Hz    */
    int hold = 0;
    int changed = 1;

    have_old = 0;
    LCD_ClearScreen();
    grid_draw();
    test_signal(test_freqs[test]);

    while (1)
    {
        btn_t key = BTN_NONE;

        if (changed)
        {
            top_line(tb, test, hold);
            changed = 0;
        }

        if (!hold && scope_capture(timebase[tb].fs, &key))
        {
            int trigger;
            float freq, vpp1, vpp2;
            analyse(timebase[tb].fs, &trigger, &freq, &vpp1, &vpp2);
            traces_draw(trigger < 0 ? 0 : trigger);   /* no trigger: free run */
            bottom_line(vpp1, vpp2, freq);
        }

        if (key == BTN_NONE) key = button_pressed();

        if (key == BTN_ESC) break;
        if (key == BTN_OK)  { hold = !hold; changed = 1; }
        if (key == BTN_LEFT && tb > 0)                  { tb--; hold = 0; changed = 1; }
        if (key == BTN_RIGHT && tb < NUM_TIMEBASES - 1) { tb++; hold = 0; changed = 1; }
        if (key == BTN_UP && test < NUM_TEST - 1)
        {
            test++; hold = 0; changed = 1;
            test_signal(test_freqs[test]);
        }
        if (key == BTN_DOWN && test > 0)
        {
            test--; hold = 0; changed = 1;
            test_signal(test_freqs[test]);
        }
    }

    HAL_TIM_Base_Stop(&htim6);
}

/* ------------------------------ top level ---------------------------- */

void ui_run(void)
{
    int selected = 0;

    buttons_init();
    button_flag = 0;
    menu_draw(selected);

    while (1)
    {
        btn_t b = button_pressed();

        if (b == BTN_UP || b == BTN_DOWN)
        {
            selected = (b == BTN_DOWN);
            menu_items(selected);
        }
        else if (b == BTN_OK)
        {
            if (selected == 0) bode_screen();
            else               scope_screen();
            menu_draw(selected);
        }
    }
}
