/******************************************************************************
 *
 * Copyright (C) 2022-2023 Maxim Integrated Products, Inc. (now owned by 
 * Analog Devices, Inc.),
 * Copyright (C) 2023-2024 Analog Devices, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 ******************************************************************************/

/**
 * @file    main.c
 * @brief   Main for KWS20
 * @details
 *
 *
 */

/* **** Includes **** */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "mxc_sys.h"
#include "fcr_regs.h"
#include "icc.h"
#include "mxc_device.h"
#include "mxc_delay.h"
#include "nvic_table.h"
#include "i2s_regs.h"
#include "board.h"
#include "mxc.h"
#include "i2s.h"
#include "voice_actions.h"
#include "tmr.h"
#include "dma.h"
#include "led.h"
#ifndef BOARD_AUD01_REVA
#include "pb.h"
#endif
#include "cnn.h"
#ifdef BOARD_FTHR_REVA
#include "tft_ili9341.h"
#ifdef ENABLE_CODEC_MIC
#include "i2c.h"
#include "max9867.h"
#endif
#endif
#ifdef BOARD_EVKIT_V1
#include "tft_ssd2119.h"
#include "bitmap.h"
#endif
#include <math.h>

#define VERSION "ZH v30 TEST directionVerifier / dual-radio"
#include "stream200.h"
#include "voice_trace.h"
#include "voice_verify.h"
#include "voice_config.h"
#include "voice_clock.h"
#include "voice_link.h"
/* **** Definitions **** */
#define CLOCK_SOURCE 0 // 0: IPO,  1: ISO, 2: IBRO
#define SLEEP_MODE 0 // 0: no sleep,  1: sleep,   2:deepsleep(LPM)
#define WUT_ENABLE // enables WUT timer
#define WUT_USEC 380 // continuous WUT duration close to I2S polling time in usec
//#define ENERGY            // if enabled, turn off LED2, toggle LED1 for 10sec for energy measurements on Power monitor (System Power)
#define SAMPLE_RATE 16000
#define EXT_I2S_FREQ 12288000

#if SLEEP_MODE == 2 // need WakeUp Timer (WUT) for deepsleep (LPM)
#ifndef WUT_ENABLE
#define WUT_ENABLE
#endif
#endif

#ifdef SEND_MIC_OUT_SDCARD
#undef WUT_ENABLE
#warning !!! Disabling WUT_ENABLE option when SD card is enabled !!!
#ifdef TFT_ENABLE
#undef TFT_ENABLE
#warning !!! TFT cannot be used when SD card is enabled  !!!
#endif
#endif

#ifdef TFT_ENABLE
#define DISPLAY_AUDIO // displays audio waveform on TFT
#endif

/* Enable/Disable Features */
#define ENABLE_PRINT_ENVELOPE // enables printing average waveform envelope for samples
#define ENABLE_CLASSIFICATION_DISPLAY  // enables printing classification result
#define ENABLE_SILENCE_DETECTION // Starts collecting only after avg > THRESHOLD_HIGH, otherwise starts from first sample
#undef EIGHT_BIT_SAMPLES // samples from Mic or Test vectors are eight bit, otherwise 16-bit
#define ENABLE_MIC_PROCESSING // enables capturing Mic, otherwise a header file Test vector is used as sample data

#ifndef ENABLE_MIC_PROCESSING
#include "kws_five.h"
#else
#undef ENABLE_PRINT_ENVELOPE // print is slow with live mic data
#endif

#define CON_BAUD 921600u /* UART3 IBRO 7.3728MHz / 8; external COM6. */
#ifndef VOICE_BENCH_CAPTURE
#define VOICE_BENCH_CAPTURE 1
#endif

/*-----------------------------*/
/* keep following unchanged */
#define SAMPLE_SIZE 16384 // size of input vector for CNN, keep it multiple of 128
#define CHUNK \
    128 // number of data points to read at a time and average for threshold, keep multiple of 128
#define TRANSPOSE_WIDTH 128 // width of 2d data model to be used for transpose
#define NUM_OUTPUTS CNN_NUM_OUTPUTS // number of classes
#define I2S_RX_BUFFER_SIZE 64 // I2S buffer size
#define TFT_BUFF_SIZE 50 // TFT buffer size
/*-----------------------------*/

/* Adjustable Parameters */
#ifdef ENABLE_MIC_PROCESSING
#define SAMPLE_SCALE_FACTOR \
    1 // Avoid excessive amplification before signed 8-bit quantization.
#define THRESHOLD_HIGH 350 // voice detection threshold to find beginning of a keyword
#define THRESHOLD_LOW 100 // voice detection threshold to find end of a keyword
#define SILENCE_COUNTER_THRESHOLD \
    20 // [>20] number of back to back CHUNK periods with avg < THRESHOLD_LOW to declare the end of a word
#define PREAMBLE_SIZE (7 * CHUNK) // how many samples before beginning of a keyword to include
#define INFERENCE_THRESHOLD 91 // min probability (0-100) to accept an inference
#else
#define SAMPLE_SCALE_FACTOR \
    1 // multiplies 16-bit samples by this scale factor before converting to 8-bit
#define THRESHOLD_HIGH 130 // voice detection threshold to find beginning of a keyword
#define THRESHOLD_LOW 70 // voice detection threshold to find end of a keyword
#define SILENCE_COUNTER_THRESHOLD \
    20 // [>20] number of back to back CHUNK periods with avg < THRESHOLD_LOW to declare the end of a word
#define PREAMBLE_SIZE (7 * CHUNK) // how many samples before beginning of a keyword to include
#define INFERENCE_THRESHOLD 49 // min probability (0-100) to accept an inference
#endif

#if defined(ENABLE_CODEC_MIC)
#define PMIC_AUDIO_I2C MXC_I2C1
#endif

/* DEBUG Print */
#ifdef ENERGY
#define PR_DEBUG(fmt, args...) \
    if (0)                     \
    printf(fmt, ##args)
#define PR_INFO(fmt, args...) \
    if (1)                    \
    printf(fmt, ##args)
#else
#define PR_DEBUG(fmt, args...) \
    if (1)                     \
    printf(fmt, ##args)
#define PR_INFO(fmt, args...) \
    if (1)                    \
    printf(fmt, ##args)
#endif

/* **** Globals **** */
static int16_t capture_pcm[32000] __attribute__((aligned(4)));
static volatile uint32_t capture_count;
static int capture_raw_mode;
static int capture_live;
static uint32_t capture_origin;
static volatile int capture_state; /* 0 idle, 1 recording, 2 frozen */
static int capture_rearm;
static uint32_t capture_resume_at;
static volatile uint32_t capture_wut_ticks;
static uint32_t capture_cycles_start, capture_cycles_elapsed, capture_overflows, capture_raw_clip;
static int32_t capture_raw_min, capture_raw_max;
static int diagnostic_mode = 0;
static void capture_poll(void);
volatile uint32_t cnn_time; // Stopwatch
volatile uint32_t fileCount = 0;

int8_t micBuff[SAMPLE_SIZE];
int micBufIndex = 0;

#if defined(SEND_MIC_OUT_SDCARD)
int8_t snippet[SAMPLE_SIZE];
#endif

int utteranceIndex = 0;
uint16_t utteranceAvg = 0;
int zeroPad = 0;

uint8_t pAI85Buffer[SAMPLE_SIZE];

int16_t Max, Min;
uint16_t thresholdHigh = THRESHOLD_HIGH;
uint16_t thresholdLow = THRESHOLD_LOW;

volatile uint8_t i2s_flag = 0;
int32_t i2s_rx_buffer[I2S_RX_BUFFER_SIZE];

/* **** Constants **** */
typedef enum _mic_processing_state {
    STOP = 0, /* No processing  */
    SILENCE = 1, /* Threshold not detected yet  */
    KEYWORD = 2 /* Threshold has been detected, gathering keyword samples */
} mic_processing_state;

/* Set of detected words */
const char keywords[NUM_OUTPUTS][10] = {"SHANG", "XIA", "ZUO", "YOU", "Unknown", "Blank"};

#ifdef SEND_MIC_OUT_SDCARD
static char fileName[16];
unsigned int snippetLength = 16384;
#endif

#ifndef ENABLE_MIC_PROCESSING

#ifndef EIGHT_BIT_SAMPLES
const int16_t voiceVector[] = KWS20_TEST_VECTOR;
#else
const int8_t voiceVector[] = KWS20_TEST_VECTOR;
#endif

int8_t MicReader(int32_t *sample);

#else
void i2s_isr(void)
{
    i2s_flag = 1;
    /* Clear I2S interrupt flag */
    MXC_I2S_ClearFlags(MXC_F_I2S_INTFL_RX_THD_CH0);
}
#endif

/* **** Functions Prototypes **** */
#ifdef SEND_MIC_OUT_SDCARD
extern int sd_init(void);
extern int mkdirSoundSnippet_CD();
extern int writeSoundSnippet(char *snippetFilename, unsigned int snippetLength, int8_t *snippet);
#endif
void fail(void);
uint8_t cnn_load_data(uint8_t *pIn);
uint8_t MicReadChunk(uint16_t *avg);
uint8_t AddTranspose(uint8_t *pIn, uint8_t *pOut, uint16_t inSize, uint16_t outSize,
                     uint16_t width);
uint8_t check_inference(q15_t *ml_soft, int32_t *ml_data, int16_t *out_class, double *out_prob);
void I2SInit(void);
#ifdef ENABLE_CODEC_MIC
static void codec_init(void);
#endif
void HPF_init(void);
int16_t HPF(int16_t input);
#ifdef TFT_ENABLE
void TFT_Intro(void);
void TFT_Print(char *str, int x, int y, int font, int length);
void TFT_End(uint16_t words);
#ifdef BOARD_EVKIT_V1
int image_bitmap = ADI_256_bmp;
int font_1 = urw_gothic_12_white_bg_grey;
int font_2 = urw_gothic_13_white_bg_grey;
#endif
#ifdef BOARD_FTHR_REVA
int image_bitmap = (int)&img_1_rgb565[0];
int font_1 = (int)&Liberation_Sans16x16[0];
int font_2 = (int)&Liberation_Sans16x16[0];
#endif
#endif //#ifdef TFT_ENABLE

int32_t tot_usec = -100000;
#ifdef WUT_ENABLE
void WUT_IRQHandler(void)
{
    i2s_flag = 1;
    ++capture_wut_ticks;
    MXC_WUT_ClearFlags();
    voice_link_tick_us(WUT_USEC);

    uint16_t ignored;
    MicReadChunk(&ignored); /* Keep draining I2S during CNN and UART work. */
    tot_usec += WUT_USEC;
    //LED_On(LED2);
    //LED_Off(LED2);
}
#endif

int console_UART_init(uint32_t baud)
{
    mxc_uart_regs_t *ConsoleUart = MXC_UART_GET_UART(CONSOLE_UART);
    int err;
    NVIC_ClearPendingIRQ(MXC_UART_GET_IRQ(CONSOLE_UART));
    NVIC_DisableIRQ(MXC_UART_GET_IRQ(CONSOLE_UART));
    /* RX and TX are polled; do not enable an unhandled UART interrupt. */

    if ((err = MXC_UART_Init(ConsoleUart, baud, MXC_UART_IBRO_CLK)) != E_NO_ERROR) {
        return err;
    }
    /* SDK UART2 defaults to VDDIO; external USB-TTL uses 3.3 V VDDIOH. */
    err = MXC_GPIO_SetVSSEL(MXC_GPIO2, MXC_GPIO_VSSEL_VDDIOH,
                          MXC_GPIO_PIN_6 | MXC_GPIO_PIN_7);
    if (err != E_NO_ERROR) return err;
    int actual=MXC_UART_GetFrequency(ConsoleUart);
    if(actual<=0 || (uint32_t)actual>baud+baud/100 || (uint32_t)actual<baud-baud/100) return E_BAD_PARAM;
    return 0;
}

#ifdef SEND_MIC_OUT_SERIAL
static void console_uart_send_byte(uint8_t value)
{
    while (MXC_UART_WriteCharacter(MXC_UART_GET_UART(CONSOLE_UART), value) == E_OVERFLOW) {}
}
#endif

#ifdef DISPLAY_AUDIO
static uint32_t setColor(int r, int g, int b)
{
    uint32_t color;

#ifdef BOARD_EVKIT_V1
    color = (0x01000100 | ((b & 0xF8) << 13) | ((g & 0x1C) << 19) | ((g & 0xE0) >> 5) | (r & 0xF8));
#endif
#ifdef BOARD_FTHR_REVA
    color = RGB(r, g, b); // convert to RGB565
#endif

    return color;
}
#endif

/* **************************************************************************** */

int main(void)
{
#if defined(BOARD_FTHR_REVA)
    // Wait for PMIC 1.8V to become available, about 180ms after power up.
    MXC_Delay(200000);
#endif
    /* Enable cache */
    MXC_ICC_Enable(MXC_ICC0);

    switch (CLOCK_SOURCE) {
    case 0:
        MXC_SYS_ClockSourceEnable(MXC_SYS_CLOCK_IPO);
        MXC_SYS_Clock_Select(MXC_SYS_CLOCK_IPO);
        MXC_GCR->pm &= ~MXC_F_GCR_PM_IPO_PD; // enable IPO during sleep
        break;

    case 1:
        MXC_SYS_ClockSourceEnable(MXC_SYS_CLOCK_ISO);
        MXC_SYS_Clock_Select(MXC_SYS_CLOCK_ISO);
        MXC_GCR->pm &= ~MXC_F_GCR_PM_ISO_PD; // enable ISO during sleep
        break;

    case 2:
        MXC_SYS_ClockSourceEnable(MXC_SYS_CLOCK_IBRO);
        MXC_SYS_Clock_Select(MXC_SYS_CLOCK_IBRO);
        MXC_GCR->pm &= ~MXC_F_GCR_PM_IBRO_PD; // enable IBRO during sleep
        break;

    default:
        printf("UNKNOWN CLOCK SOURCE \n");

        while (1) {}
    }

    SystemCoreClockUpdate();

#ifdef ENABLE_MIC_PROCESSING
#if defined(ENABLE_CODEC_MIC)
    codec_init();
#elif defined(BOARD_FTHR_REVA)
    /* Enable microphone power on Feather board only if codec is not enabled */
    Microphone_Power(POWER_ON);
#endif
#endif

    // Initialize UART
    if (console_UART_init(CON_BAUD) != E_NO_ERROR) {
        /* Inspect with SWD if clock/pin initialization fails. */
        while (1) {}
    }

    /* Enable peripheral, enable CNN interrupt, turn on CNN clock */
    /* CNN clock: 50 MHz div 1 */
    cnn_enable(MXC_S_GCR_PCLKDIV_CNNCLKSEL_PCLK, MXC_S_GCR_PCLKDIV_CNNCLKDIV_DIV1);

    /* Configure P2.5, turn on the CNN Boost */
    cnn_boost_enable(MXC_GPIO2, MXC_GPIO_PIN_5);

    PR_INFO("\n\nANALOG DEVICES \nKeyword Spotting Demo\nVer. %s \n", VERSION);
    PR_INFO("\n***** Init *****\n");
    memset(pAI85Buffer, 0x0, sizeof(pAI85Buffer));

    PR_DEBUG("pAI85Buffer: %d\n", sizeof(pAI85Buffer));
#ifdef SEND_MIC_OUT_SDCARD
    /* SD card support */
    sd_init();
#endif
    /* Bring state machine into consistent state */
    cnn_init();
    /* Load kernels */
    cnn_load_weights();
    cnn_load_bias();
    /* Configure state machine */
    cnn_configure();
    extern int stream200_feature_selftest(void);
    if (!stream200_feature_selftest()) fail();
    extern int zh_model_selftest(void);
    if (!zh_model_selftest()) fail();
    cnn_stop();
    cnn_configure();
#ifdef SEND_MIC_OUT_SDCARD
    /* Make Incremental Directory */
    if (mkdirSoundSnippet_CD() != E_NO_ERROR) {
        printf("*** !!!SD ERROR (mounting) !!! ***\n");
        LED_Off(LED_GREEN);
        LED_On(LED_RED); // Permanent Red Led
        while (1) {}
    }
#endif

#if SLEEP_MODE == 1
    NVIC_EnableIRQ(CNN_IRQn);
#endif

#ifdef WUT_ENABLE
    // Get ticks based off of microseconds
    mxc_wut_cfg_t cfg;
    uint32_t ticks;

    MXC_WUT_GetTicks(WUT_USEC, MXC_WUT_UNIT_MICROSEC, &ticks);
    // config structure for one shot timer to trigger in a number of ticks
    cfg.mode = MXC_WUT_MODE_CONTINUOUS;
    cfg.cmp_cnt = ticks;
    // Init WUT
    MXC_WUT_Init(MXC_WUT_PRES_1);
    //Config WUT
    MXC_WUT_Config(&cfg);

    MXC_LP_EnableWUTAlarmWakeup();
    NVIC_EnableIRQ(WUT_IRQn);
#endif

    /* Disable CNN clock  */
    MXC_SYS_ClockDisable(MXC_SYS_PERIPH_CLOCK_CNN);

    /* switch to silence state*/

#ifdef ENABLE_MIC_PROCESSING
    /* initialize I2S interface to Mic */
    I2SInit();
#endif

#ifdef TFT_ENABLE
    MXC_Delay(500000);
    PR_DEBUG("\n*** Init TFT ***\n");
#ifdef BOARD_EVKIT_V1
    MXC_TFT_Init();
    MXC_TFT_ClearScreen();

    MXC_TFT_ShowImage(0, 0, image_bitmap);
    MXC_Delay(1000000);

    MXC_TFT_SetPalette(logo_white_bg_darkgrey_bmp);
    MXC_TFT_SetBackGroundColor(4);
    PR_INFO("if RED LED is not on, disconnect PICO SWD and power cycle!\n");
#endif
#ifdef BOARD_FTHR_REVA
    /* Initialize TFT display */
    MXC_TFT_Init(MXC_SPI0, 1, NULL, NULL);
    MXC_TFT_SetRotation(ROTATE_90);
    MXC_TFT_ShowImage(0, 0, image_bitmap);
    MXC_Delay(1000000);
    MXC_TFT_SetBackGroundColor(4);
    MXC_TFT_SetForeGroundColor(WHITE); // set chars to white
#endif

    PR_INFO("Waiting for PB1(SW1) press\n");
    TFT_Intro();
#else

    MXC_Delay(SEC(2)); // wait for debugger to connect
#endif // #ifdef TFT_ENABLE

    PR_INFO("\n*** READY: ZH MIC 16kHz LPUART3 921600 8N1 TX=P2.7 RX=P2.6 ***\n");
    PR_INFO("Direction test: SHANG/XIA/ZUO/YOU map to arrow keys\n");
    PR_INFO("STREAM action_floor=max(80,2*noise+40) window=200ms hop=%ums\n", VOICE_HOP_SAMPLES/16u);
#ifdef WUT_ENABLE
    /* Start WUT after UART link setup below. */
#endif

    printf("RECOGNITION READY V29_200_DIRECTION_UP15_85: :1=arrows (end with CR or LF); ?=settings\n");
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    if(voice_clock_init()!=0)fail();
    uint32_t profile_start=voice_clock_ticks();MXC_Delay(1000);
    if(voice_clock_elapsed_us(profile_start)<500u)fail();
    printf("[PASS] profile TMR1 APB/16 3125000Hz; confirm20ms switch30ms\n");
    if(!stream200_benchmark())fail();
    if(voice_link_init()!=0)fail();
    stream200_init_timing();
#ifdef WUT_ENABLE
    MXC_WUT_Enable();
#endif
    /* Samples arrive in WUT ISR; main performs inference without stopping capture. */
    while (1) {
        capture_poll();
        if(capture_rearm && (int32_t)(stream200_sample_clock()-capture_resume_at)>=0)capture_rearm=0;
        stream200_poll(diagnostic_mode||capture_rearm);
        if(diagnostic_mode||capture_rearm)voice_link_word(-1);
        voice_link_poll();
    }
}

/* **************************************************************************** */

#ifdef ENABLE_MIC_PROCESSING
#ifdef ENABLE_CODEC_MIC
static void codec_init(void)
{
    int err;
    if (MXC_I2C_Init(PMIC_AUDIO_I2C, 1, 0) != E_NO_ERROR)
        printf("Error initializing I2C controller");
    else
        printf("I2C initialized successfully \n");

    MXC_I2C_SetFrequency(PMIC_AUDIO_I2C, CODEC_I2C_FREQ);
    if ((err = max9867_init(PMIC_AUDIO_I2C, EXT_I2S_FREQ, 1)) != E_NO_ERROR) {
        PR_DEBUG("\nError in max9867_init: %d\n", err);
    }

    if (max9867_enable_record(1) != E_NO_ERROR)
        printf("Error enabling record path");
}
#endif
void I2SInit(void)
{
    mxc_i2s_req_t req;
    int32_t err;

    PR_INFO("\n*** I2S & Mic Init ***\n");
    /* Initialize High Pass Filter */
    HPF_init();
    /* Initialize I2S RX buffer */
    memset(i2s_rx_buffer, 0, sizeof(i2s_rx_buffer));
    /* Configure I2S interface parameters */
    req.wordSize = MXC_I2S_WSIZE_WORD;
    req.sampleSize = MXC_I2S_SAMPLESIZE_THIRTYTWO;
    req.bitsWord = 32;
    req.adjust = MXC_I2S_ADJUST_LEFT;
    req.justify = MXC_I2S_MSB_JUSTIFY;
    req.wsPolarity = MXC_I2S_POL_NORMAL;
    req.channelMode = MXC_I2S_INTERNAL_SCK_WS_0;
    /* Get only left channel data from on-board microphone. Right channel samples are zeros */
    req.stereoMode = MXC_I2S_MONO_LEFT_CH;
    req.bitOrder = MXC_I2S_MSB_FIRST;
    /* I2S clock = PT freq / (2*(req.clkdiv + 1)) */
    /* I2S sample rate = I2S clock/(2*wsize) = 16kHz */
    req.clkdiv = MXC_I2S_CalculateClockDiv(SAMPLE_RATE, req.wordSize, EXT_I2S_FREQ);
    req.rawData = NULL;
    req.txData = NULL;
    req.rxData = i2s_rx_buffer;
    req.length = I2S_RX_BUFFER_SIZE;
#ifdef ENABLE_CODEC_MIC
    req.channelMode = MXC_I2S_EXTERNAL_SCK_EXTERNAL_WS;
#endif
    if ((err = MXC_I2S_Init(&req)) != E_NO_ERROR) {
        PR_DEBUG("\nError in I2S_Init: %d\n", err);

        while (1) {}
    }

    /* Set I2S RX FIFO threshold to generate interrupt */
    MXC_I2S_SetRXThreshold(4);

#ifndef WUT_ENABLE
    MXC_NVIC_SetVector(I2S_IRQn, i2s_isr);
    NVIC_EnableIRQ(I2S_IRQn);
    /* Enable RX FIFO Threshold Interrupt */
    MXC_I2S_EnableInt(MXC_F_I2S_INTEN_RX_THD_CH0);
#endif

    MXC_I2S_RXEnable();
    __enable_irq();
}
#endif

/* **************************************************************************** */
uint8_t check_inference(q15_t *ml_soft, int32_t *ml_data, int16_t *out_class, double *out_prob)
{
#ifdef TFT_ENABLE
    char buff[TFT_BUFF_SIZE];
#endif
    int32_t temp[NUM_OUTPUTS];
    q15_t max = 0; // soft_max output is 0->32767
    int32_t max_ml = 1 << 31; // ml before going to soft_max
    int16_t max_index = -1;

    memcpy(temp, ml_data, sizeof(int32_t) * NUM_OUTPUTS);

    /* find the top 5 classes */
    for (int top = 0; top < 5; top++) {
        /* find the class with highest */
        for (int i = 0; i < NUM_OUTPUTS; i++) {
            if ((int32_t)temp[i] > max_ml) {
                max_ml = (int32_t)temp[i];
                max = ml_soft[i];
                max_index = i;
            }
        }

        /* print top 1 separately */
        if (top == 0) {
            *out_class = max_index;
            *out_prob = 100.0 * max / 32768.0;
#ifndef TFT_ENABLE
            break;
        }

#else
            MXC_TFT_ClearScreen();
            memset(buff, 32, TFT_BUFF_SIZE);
            if (max_index >= 4 || *out_prob <= INFERENCE_THRESHOLD)
                TFT_Print(buff, 20, 30, font_2, snprintf(buff, sizeof(buff), "Unknown"));
            else
                TFT_Print(buff, 20, 30, font_2,
                          snprintf(buff, sizeof(buff), "%s (%0.1f%%)", keywords[max_index],
                                   (double)100.0 * max / 32768.0));
            //TFT_Print(buff, 1, 80, font_1, snprintf(buff, sizeof(buff), "Top classes:"));
        } else {
            /* uncomment to show the next 4 top classes */
            //TFT_Print(buff, 20, 80 + 20 * top, font_1,
            //          snprintf(buff, sizeof(buff), "%s (%0.1f%%)", keywords[max_index],
            //                   (double)100.0 * max / 32768.0));
        }

        /* reset for next top */
        temp[max_index] = 1 << 31;
        max_ml = 1 << 31;
        max_index = -1;

        if (top == 4) {
            TFT_Print(buff, 20, 215, font_1,
                      snprintf(buff, sizeof(buff), "Sample Min: %d    Max: %d", Min, Max));
        }

#endif
    }

    PR_DEBUG("Min: %d,   Max: %d \n", Min, Max);

    /* check if probability is low */
    if (*out_prob > INFERENCE_THRESHOLD) {
        return 1;
    } else {
        return 0;
    }
}

/* **************************************************************************** */
void fail(void)
{
    PR_DEBUG("\n*** FAIL ***\n\n");

    while (1) {}
}
/* **************************************************************************** */
uint8_t cnn_load_data(uint8_t *pIn)
{
    uint32_t mem;
    uint16_t index = 0;

    /* data should already be formatted correctly */
    /* pIn is 16KB, each 1KB belongs to a memory group */
    for (mem = 0x50400000; mem <= 0x50418000; mem += 0x8000) {
        memcpy((uint8_t *)mem, &pIn[index], 1024);
        //PR_DEBUG("%.10X \n",(uint8_t *)mem);
        index += 1024;
    }

    for (mem = 0x50800000; mem <= 0x50818000; mem += 0x8000) {
        memcpy((uint8_t *)mem, &pIn[index], 1024);
        index += 1024;
    }

    for (mem = 0x50C00000; mem <= 0x50C18000; mem += 0x8000) {
        memcpy((uint8_t *)mem, &pIn[index], 1024);
        index += 1024;
    }

    for (mem = 0x51000000; mem <= 0x51018000; mem += 0x8000) {
        memcpy((uint8_t *)mem, &pIn[index], 1024);
        index += 1024;
    }

    return CNN_OK;
}
/* **************************************************************************** */
uint8_t AddTranspose(uint8_t *pIn, uint8_t *pOut, uint16_t inSize, uint16_t outSize, uint16_t width)
{
    /* Data order in Ai85 memory (transpose is included):
    input(series of 8 bit samples): (0,0) ...  (0,127)  (1,0) ... (1,127) ...... (127,0)...(127,127)    16384 samples
    output (32bit word): 16K samples in a buffer. Later, each 1K goes to a separate CNN memory group
    0x0000:
        (0,3)(0,2)(0,1)(0,0)
        (0,67)(0,66)(0,65)(0,64)
        (1,3)(1,2)(1,1)(1,0)
        (1,67)(1,66)(1,65)(1,64)
        ....
        (127,67)(127,66)(127,65)(127,64)
    0x0400:
        (0,7)(0,6)(0,5)(0,4)
        (0,71)(0,70)(0,69)(0,68)
        ....
        (127,71)(127,70)(127,69)(127,68)
    ...
    0x3C00:
        (0,63)(0,62)(0,61)(0,60)
        (0,127)(0,126)(0,125)(0,124)
        ....
        (127,127)(127,126)(127,125)(127,124)
    */

    static uint16_t row = 0, col = 0, total = 0;
    uint16_t secondHalf = 0, wordRow = 0, byteInWord = 0, group = 0, index = 0;

    for (int i = 0; i < inSize; i++) {
        /* is it above 63? */
        if (col >= (width >> 1)) {
            secondHalf = 1; // odd word rows
        } else {
            secondHalf = 0; // even word rows
        }

        /* which group (0-15) it should be */
        group = (col % (width >> 1)) / 4;

        /* which word row (0-255) within the group */
        wordRow = secondHalf + (row << 1);

        /* which byte (0-3) in the word */
        byteInWord = col % 4;

        /* find output index */
        index = 1024 * group + 4 * wordRow + byteInWord;

        /* place sample in correct output location */
        pOut[index] = pIn[i];

        total++;

        /* increment row and col index */
        col++;

        if (col >= width) {
            col = 0;
            row++;
        }
    }

    if (total >= outSize) {
        /* sanity check */
        if (row != width) {
            PR_DEBUG("ERROR: Rearranging!\n");
        }

        total = 0;
        row = 0;
        col = 0;
        return 1;
    } else {
        return 0;
    }
}
/* **************************************************************************** */
#ifndef ENABLE_MIC_PROCESSING
int8_t MicReader(int32_t *sample)
{
    static uint32_t micSampleCount = 0;
    int16_t temp;

    /* reads from Test Vector file and return one sample */
    temp = voiceVector[(micSampleCount++) % KWS20_TEST_VECTOR_SIZE];
    *sample = temp;
    return (1);
}
#endif
/* **************************************************************************** */
uint8_t MicReadChunk(uint16_t *avg)
{
    static uint16_t chunkCount = 0;
    static uint32_t sum = 0;
    int32_t sample = 0;
    int16_t temp = 0;
    uint32_t rx_size = 0;

#ifndef ENABLE_MIC_PROCESSING
    rx_size = 16;
#else
    static uint32_t index = 0;
    /* sample not ready */
    if (!i2s_flag) {
        *avg = 0;
        return 0;
    }

    /* Clear flag */
    i2s_flag = 0;
    if (MXC_I2S->intfl & MXC_F_I2S_INTFL_RX_OV_CH0) {
        if (index >= 10000) { stream200_overflow(); ++capture_overflows; }
        MXC_I2S->intfl = MXC_F_I2S_INTFL_RX_OV_CH0;
    }
    /* Read number of samples in I2S RX FIFO */
    rx_size = MXC_I2S->dmach0 >> MXC_F_I2S_DMACH0_RX_LVL_POS;
    //  PR_DEBUG("%d ", rx_size);
#endif
    /* read until fifo is empty or enough samples are collected */
    while ((rx_size--) && (chunkCount < CHUNK)) {
#ifndef ENABLE_MIC_PROCESSING
        /* Read one sample from mic emulated by test vector and add to buffer*/
        MicReader(&sample);
        temp = sample;
#else
        /* Read microphone sample from I2S FIFO */
        sample = (int32_t)MXC_I2S->fifoch0;

        /* The actual value is 18 MSB of 32-bit word */
        if (capture_raw_mode && capture_state == 1 && capture_count < 16000) {
            if (!capture_count) capture_cycles_start = capture_wut_ticks;
            ((int32_t *)capture_pcm)[capture_count++] = sample;
            if (capture_count == 16000) {
                capture_cycles_elapsed = capture_wut_ticks-capture_cycles_start; capture_state = 2;
            }
        }
        int32_t raw18 = sample >> 14;
        if (capture_state == 1) {
            if (raw18 < capture_raw_min) capture_raw_min = raw18;
            if (raw18 > capture_raw_max) capture_raw_max = raw18;
            if (raw18 < -32768 || raw18 > 32767) ++capture_raw_clip;
        }
        temp = raw18;

        /* Remove DC from microphone signal */
        sample = HPF((int16_t)temp); // filter needs about 1K sample to converge

        /* Discard first 10k samples due to microphone charging cap effect */
        if (index++ < 10000) {
            continue;
        }
#endif

#ifndef ENERGY
        /* Turn on LED2 (Red) */
        LED_On(LED2);
#endif

        if (!capture_raw_mode && capture_state == 1 && capture_count < 32000) {
            if (!capture_count) capture_cycles_start = capture_wut_ticks;
            if (MXC_I2S->intfl & MXC_F_I2S_INTFL_RX_OV_CH0) {
                ++capture_overflows; MXC_I2S->intfl = MXC_F_I2S_INTFL_RX_OV_CH0;
            }
            capture_pcm[capture_count++] = (int16_t)sample;
            if (capture_count == 32000) {
                capture_cycles_elapsed = capture_wut_ticks - capture_cycles_start; capture_state = 2;
            }
        }
        voice_trace_push((int16_t)sample);
        stream200_push((int16_t)sample);
        /* absolute for averaging */
        if (sample >= 0) {
            sum += sample;
        } else {
            sum -= sample;
        }

        chunkCount++; /* Raw streaming producer owns the audio. */
    }

    /* if not enough samples, return 0 */
    if (chunkCount < CHUNK) {
        *avg = 0;
        return 0;
    }

    /* enough samples are collected, calculate average and return 1 */
    *avg = ((uint16_t)(sum / CHUNK));

    chunkCount = 0;
    sum = 0;
    return 1;
}

static int16_t x_0, x_1, Coeff;
static int32_t y_0, y_1;

static void resume_live_inference(void)
{
    capture_state=0;
    capture_resume_at=stream200_sample_clock()+3200u;
    capture_rearm=1;
    diagnostic_mode=0;
}

/* Capture first, transmit later: UART traffic cannot interrupt recording. */
static void capture_poll(void)
{
    static int scope_prefix;
    mxc_uart_regs_t *u = MXC_UART_GET_UART(CONSOLE_UART);
    if (!MXC_UART_GetRXFIFOAvailable(u)) return;
    int c = MXC_UART_ReadCharacter(u);
    unsigned scope=0;
    if(voice_scope_command(&scope_prefix,c,&scope)){
        if(scope)stream200_set_scope(scope);
        return;
    }
    /* Latency Lab sends '2' through '5' for the four profiles. */
    if(c>='2' && c<='5'){
        if(capture_state!=1 && !diagnostic_mode && !capture_rearm)
            stream200_set_profile((unsigned)(c-'2'));
        return;
    }
    if(c=='t' || c=='g'){puts("TRACE V1 NOT SUPPORTED IN TEST2");return;}
    if((c=='6' || c=='7') && capture_state!=1 && !diagnostic_mode) {
        stream200_set_verbose(c=='7');
    } else if(VOICE_BENCH_CAPTURE && (c=='A' || c=='B' || c=='J' || c=='K') && capture_state!=1 && !diagnostic_mode) {
        stream200_set_vote(c=='B' || c=='J',c=='J' || c=='K'?STREAM_COMPARE_LB:STREAM_COMPARE_AB);
    } else if(VOICE_BENCH_CAPTURE && (c=='H' || c=='I') && capture_state!=1 && !diagnostic_mode) {
        stream200_set_vote(c=='I',STREAM_COMPARE_GL);
    } else if(capture_state!=1 && !diagnostic_mode && !capture_rearm &&
              (c=='P' || c=='T' || c=='Q' || (VOICE_BENCH_CAPTURE && (c=='M' || c=='N')))) {
        if(c=='T')stream200_timing_start();
        else if(c=='Q')stream200_timing_report();
        else stream200_set_prefetch(c=='M'?STREAM_PREFETCH_BLOCK:
                                    c=='P'?STREAM_PREFETCH_SPLIT:STREAM_PREFETCH_OFF);
    } else if(VOICE_BENCH_CAPTURE && c=='U' && capture_state!=1 && !capture_rearm) {
        /* Bench PCM replay. Paused inference cannot send presses during replay. */
        diagnostic_mode=1;
        capture_live=0;
        capture_raw_mode=0;
        capture_state=0;
        stream200_poll(1);
        stream200_set_verbose(0);
        stream200_flush();
        printf("UPLOAD READY 64000\n");
        uint8_t *data=(uint8_t *)capture_pcm;
        uint32_t hash=2166136261u, last_byte=voice_clock_ticks();
        for(unsigned i=0;i<sizeof(capture_pcm);){
            if(MXC_UART_GetRXFIFOAvailable(u)){
                int byte=MXC_UART_ReadCharacterRaw(u);
                if(byte<0)continue;
                data[i++]=(uint8_t)byte;
                hash=(hash^(uint8_t)byte)*16777619u;
                last_byte=voice_clock_ticks();
            }else if(voice_clock_elapsed_us(last_byte)>1200000u){
                resume_live_inference();
                printf("UPLOAD TIMEOUT\n");
                return;
            }
        }
        capture_state=2;
        printf("UPLOAD OK %08lx\n",(unsigned long)hash);
    } else if(c=='?' && capture_state!=1) {
        stream200_report_mode();
        char status[80];
        snprintf(status,sizeof(status),"CAPTURE,bench=%u,paused=%u,state=%u",
                 (unsigned)VOICE_BENCH_CAPTURE,(unsigned)(diagnostic_mode||capture_rearm),
                 (unsigned)capture_state);
        stream200_message(status);
        stream200_message("LIVEPCM,READY,32000");
    } else if(c=='L' && capture_state!=1 && !diagnostic_mode && !capture_rearm) {
        char msg[80];
        uint32_t primask=__get_PRIMASK();
        __disable_irq();
        capture_live=1;
        capture_raw_mode=0;
        capture_count=0;
        capture_overflows=capture_raw_clip=0;
        capture_raw_min=INT32_MAX;
        capture_raw_max=INT32_MIN;
        MXC_I2S->intfl=MXC_F_I2S_INTFL_RX_OV_CH0;
        capture_origin=stream200_sample_clock();
        capture_state=1;
        __set_PRIMASK(primask);
        snprintf(msg,sizeof(msg),"LIVEPCM,START,%lu,32000",(unsigned long)capture_origin);
        stream200_message(msg);
    } else if(c=='G' && capture_live && capture_state==2) {
        stream200_poll(1);
        stream200_flush();
        printf("LIVEPCM DATA %lu 64000 %lu\n",(unsigned long)capture_origin,(unsigned long)capture_overflows);
        const uint8_t *p=(const uint8_t *)capture_pcm;
        uint32_t hash=2166136261u;
        for(unsigned i=0;i<sizeof(capture_pcm);++i){
            hash=(hash^p[i])*16777619u;
            while(MXC_UART_WriteCharacter(u,p[i])==E_OVERFLOW){}
        }
        printf("\nLIVEPCM END %08lx\n",(unsigned long)hash);
        capture_state=0;
        capture_live=0;
        capture_resume_at=stream200_sample_clock()+3200u;
        capture_rearm=1;
    } else if(VOICE_BENCH_CAPTURE && c=='u' && diagnostic_mode) {
        resume_live_inference();
        printf("CAPTURE RESUMED\n");
    } else if (VOICE_BENCH_CAPTURE && (c == 'r' || c == 'R' || c == 'b') && capture_state != 1) {
        voice_trace_cancel();diagnostic_mode = 1;
        capture_live=0;
        if(c=='R'){
            stream200_poll(1);stream200_set_verbose(0);stream200_flush();
        }
        capture_raw_mode = c == 'b';
        capture_count = 0; capture_overflows = capture_raw_clip = 0;
        capture_raw_min = INT32_MAX; capture_raw_max = INT32_MIN;
        MXC_I2S->intfl = MXC_F_I2S_INTFL_RX_OV_CH0;
        capture_state = 1;
        printf(capture_raw_mode ? "CAPTURE START 16000 16000 S32LE RAW\n" :
               c=='R' ? "CAPTURE SPEED 32000 16000 S16LE HPF\n" : "CAPTURE START 32000 16000 S16LE HPF\n");
    } else if (c == 's' && capture_state != 1) {
        printf("CAPTURE STATE %d COUNT %lu WUT_PERIODS %lu CPU_HZ %lu OV %lu RAW %ld %ld CLIP %lu\n", capture_state, (unsigned long)capture_count, (unsigned long)capture_cycles_elapsed, (unsigned long)SystemCoreClock, (unsigned long)capture_overflows, (long)capture_raw_min, (long)capture_raw_max, (unsigned long)capture_raw_clip);
    } else if (VOICE_BENCH_CAPTURE && c == 'p' && capture_state == 2 && !capture_raw_mode) {
        stream200_pair_replay(capture_pcm,32000);
    } else if (VOICE_BENCH_CAPTURE && c == 'd' && capture_state == 2) {
        stream200_flush();
        printf("CAPTURE DATA 64000\n");
        uint8_t *p = (uint8_t *)capture_pcm;
        uint32_t hash = 2166136261u;
        for (unsigned int i = 0; i < sizeof(capture_pcm); ++i) {
            hash = (hash ^ p[i]) * 16777619u;
            while (MXC_UART_WriteCharacter(u, p[i]) == E_OVERFLOW) {}
        }
        printf("\nCAPTURE END %08lx\n", (unsigned long)hash);
    }
}

/************************************************************************************/
void HPF_init(void)
{
    Coeff = 32604; //0.995
    x_0 = 0;
    y_0 = 0;
    y_1 = y_0;
    x_1 = x_0;
}

/************************************************************************************/
int16_t HPF(int16_t input)
{
    int16_t Acc, output;
    int32_t tmp;

    /* a 1st order IIR high pass filter (100 Hz cutoff frequency)  */
    /* y(n)=x(n)-x(n-1)+A*y(n-1) and A =.995*2^15 */

    x_0 = input;

    tmp = (Coeff * y_1);
    Acc = (int16_t)((tmp + (1 << 14)) >> 15);
    y_0 = x_0 - x_1 + Acc;

    /* Clipping */
    if (y_0 > 32767) {
        y_0 = 32767;
    }

    if (y_0 < -32768) {
        y_0 = -32768;
    }

    /* Update filter state */
    y_1 = y_0;
    x_1 = x_0;

    output = (int16_t)y_0;

    return (output);
}

/************************************************************************************/
#ifdef TFT_ENABLE
void TFT_Intro(void)
{
    char buff[TFT_BUFF_SIZE];
    memset(buff, 32, TFT_BUFF_SIZE);
    TFT_Print(buff, 55, 10, font_2, snprintf(buff, sizeof(buff), "ANALOG DEVICES"));
    TFT_Print(buff, 35, 40, font_1, snprintf(buff, sizeof(buff), "Keyword Spotting Demo"));
    TFT_Print(buff, 65, 70, font_1, snprintf(buff, sizeof(buff), "Ver. %s", VERSION));
    TFT_Print(buff, 5, 110, font_1, snprintf(buff, sizeof(buff), "Following keywords can be"));
    TFT_Print(buff, 5, 135, font_1, snprintf(buff, sizeof(buff), "detected:"));
    TFT_Print(buff, 35, 160, font_1, snprintf(buff, sizeof(buff), "0...9, up, down, left, right"));
    TFT_Print(buff, 35, 185, font_1, snprintf(buff, sizeof(buff), "stop, go, yes, no, on, off"));
    TFT_Print(buff, 20, 210, font_2, snprintf(buff, sizeof(buff), "PRESS PB1(SW1) TO START!"));

    while (!PB_Get(0)) {}

    MXC_TFT_ClearScreen();
#ifdef BOARD_EVKIT_V1
    TFT_Print(buff, 20, 20, font_1, snprintf(buff, sizeof(buff), "Wait for RED LED to turn on"));
    TFT_Print(buff, 20, 50, font_1, snprintf(buff, sizeof(buff), "and start saying keywords..."));
    TFT_Print(buff, 20, 110, font_1, snprintf(buff, sizeof(buff), "If RED LED didn't turn on in"));
    TFT_Print(buff, 20, 140, font_1, snprintf(buff, sizeof(buff), "2 sec, disconnect SWD and"));
    TFT_Print(buff, 20, 170, font_1, snprintf(buff, sizeof(buff), "power cycle."));
#else
    TFT_Print(buff, 20, 50, font_1, snprintf(buff, sizeof(buff), "Start saying keywords..."));
#endif
}

/***************************************************************************** */
void TFT_Print(char *str, int x, int y, int font, int length)
{
    // fonts id
    text_t text;
    text.data = str;
    text.len = length;
    MXC_TFT_PrintFont(x, y, font, &text, NULL);
}

/***************************************************************************** */
void TFT_End(uint16_t words)
{
    char buff[TFT_BUFF_SIZE];
    memset(buff, 32, TFT_BUFF_SIZE);
    MXC_TFT_ClearScreen();
    TFT_Print(buff, 70, 30, font_2, snprintf(buff, sizeof(buff), "Demo Stopped!"));
    TFT_Print(buff, 10, 60, font_1, snprintf(buff, sizeof(buff), "Number of words: %d ", words));
    TFT_Print(buff, 0, 180, font_1, snprintf(buff, sizeof(buff), "PRESS RESET TO TRY AGAIN!"));
}
#endif
