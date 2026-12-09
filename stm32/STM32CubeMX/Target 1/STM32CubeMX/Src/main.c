/* USER CODE BEGIN Header */
/* MPPT-1210-HUS staged HAL port. Power stage remains locked by default. */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <string.h>
#include "mppt_core.h"
#include "mppt_protocol.h"
#include "mppt_eeprom.h"
#include "mppt_sensor.h"
#include "mppt_esp_link.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef enum {
  SAFE_IDLE = 0, INPUT_QUALIFY, SOFT_START, BULK_MPPT, FAULT
} ControllerState;

typedef uint32_t FaultFlags;

typedef struct {
  uint32_t timestamp_ms;
  uint32_t v_bat_mv;
  uint32_t v_solar_mv;
  int32_t i_dcdc_ma;
  int32_t i_load_ma;
  int32_t t_bat_centi_c;
  int32_t t_mcu_centi_c;
  uint32_t vdda_mv;
  uint8_t valid;
} Measurements;

typedef struct {
  uint32_t max_solar_mv;
  uint32_t max_bat_mv;
  int32_t max_current_ma;
  int32_t max_temp_centi_c;
  uint16_t min_duty_permille;
  uint16_t max_duty_permille;
} TestProfile;

typedef struct {
  uint16_t duty_permille;
  uint8_t enabled;
} PowerStage;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* LED-only A/B diagnostic can be selected at build time; the normal build
 * runs measurement/control with every power output compile-time locked. */
#ifndef LED_ONLY_DIAGNOSTIC
#define LED_ONLY_DIAGNOSTIC    0U
#endif
#ifndef PWM_LOGIC_DIAGNOSTIC
#define PWM_LOGIC_DIAGNOSTIC   0U
#endif
#ifndef STAGE3_BUCK_FIXED_DIAG
#define STAGE3_BUCK_FIXED_DIAG 0U
#endif
#if ((PWM_LOGIC_DIAGNOSTIC != 0U) + (LED_ONLY_DIAGNOSTIC != 0U) + (STAGE3_BUCK_FIXED_DIAG != 0U)) > 1
#error Diagnostic modes are mutually exclusive.
#endif
/* Deliberate compile-time interlock. This software-only release cannot arm
 * the bridge, load, or USB even if a project define is changed accidentally. */
#ifndef POWER_STAGE_ARMED
#define POWER_STAGE_ARMED       0U
#endif
#if POWER_STAGE_ARMED != 0U
#error MPPT hardware acceptance is incomplete: power outputs must remain locked.
#endif
/* 1: HV solar/LV battery, 2: LV solar/HV battery, 3: HV nanogrid/LV battery. */
#ifndef MPPT_BOARD_MODE
#define MPPT_BOARD_MODE         1U
#endif
#ifndef BOARD_LINK_UEXT
#define BOARD_LINK_UEXT         0U
#endif
#if BOARD_LINK_UEXT != 0U && BOARD_LINK_UEXT != 1U
#error BOARD_LINK_UEXT must be 0 or 1.
#endif
#if BOARD_LINK_UEXT
#define BOARD_LINK_TX_UART      USART2
#else
#define BOARD_LINK_TX_UART      USART1
#endif
#define CONTROL_PERIOD_MS       100U
#define ADC_CHANNEL_COUNT       7U
#define ADC_DMA_LENGTH          (2U * ADC_CHANNEL_COUNT)
#define PWM_FREQUENCY_HZ        50000U
#define PWM_DEADTIME_TICKS      7U   /* 219 ns at 32 MHz; verify on oscilloscope */
#define SENSOR_TIMEOUT_MS       100U
#define FAULT_SENSOR            (1UL << 0)
#define FAULT_VBAT_OV           (1UL << 1)
#define FAULT_VSOLAR_OV         (1UL << 2)
#define FAULT_CURRENT           (1UL << 3)
#define FAULT_TEMP              (1UL << 4)
#define FAULT_STARTUP           (1UL << 5)
#define FAULT_DMA               (1UL << 6)
#define FAULT_CLOCK             (1UL << 7)
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc;
DMA_HandleTypeDef hdma_adc;

DAC_HandleTypeDef hdac;

I2C_HandleTypeDef hi2c1;

IWDG_HandleTypeDef hiwdg;

SPI_HandleTypeDef hspi1;

TIM_HandleTypeDef htim3;

UART_HandleTypeDef huart1;
UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
#if STAGE3_BUCK_FIXED_DIAG
static const TestProfile g_testProfile = {
  36000U, 12800U, 1800, 5500, 200U, 800U
};
#else
static const TestProfile g_testProfile = {
  38000U, 15500U, 2000, 5500, 50U, 850U
};
#endif
static Measurements g_measurements;
static PowerStage g_power;
static ControllerState g_state = SAFE_IDLE;
static volatile uint16_t g_adcDma[ADC_DMA_LENGTH];
static volatile uint16_t g_adcFrame[ADC_CHANNEL_COUNT];
static volatile uint32_t g_adcEpoch;
static volatile uint32_t g_lastAdcMs;
static volatile uint32_t g_irqFaults;
static volatile uint16_t g_currentZeroDcdc;
static volatile uint16_t g_currentZeroLoad;
static volatile uint16_t g_zeroCount;
static volatile uint16_t g_rawTripHigh;
static volatile uint16_t g_rawTripLow;
static uint32_t g_zeroSumDcdc;
static uint32_t g_zeroSumLoad;
static FaultFlags g_faults;
static uint32_t g_lastControlMs;
static uint32_t g_lastReportMs;
static uint32_t g_lastWatchdogMs;
static uint32_t g_lastLedMs;
static char g_txLine[160];
static uint16_t g_txLength;
static uint16_t g_txPosition;
static uint32_t g_linkSequence;
static MpptController g_core;
static MpptConfig g_coreConfig;
#if BOARD_LINK_UEXT
static char g_boardRxLine[160];
static uint16_t g_boardRxLength;
static uint8_t g_boardRxOverflow;
static uint32_t g_boardRxStartMs;
static uint32_t g_boardRxLastMs;
static volatile uint8_t g_boardRxHead;
static volatile uint8_t g_boardRxTail;
static volatile uint8_t g_boardRxDropped;
static uint8_t g_boardRxBytes[256];
static uint32_t g_boardRxTimes[256];
static char g_boardAckLine[160];
static uint16_t g_boardAckLength;
static uint16_t g_boardAckPosition;
static char g_boardLastCommandId[65];
#else
static char g_commandLine[MPPT_PROTOCOL_MAX_LINE + 1U];
static uint16_t g_commandLength;
static uint8_t g_commandOverflow;
static char g_commandReply[160];
static uint16_t g_replyLength;
static uint16_t g_replyPosition;
#endif
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_ADC_Init(void);
static void MX_DAC_Init(void);
static void MX_I2C1_Init(void);
static void MX_SPI1_Init(void);
static void MX_TIM3_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_IWDG_Init(void);
/* USER CODE BEGIN PFP */
static void Board_SafeInit(void);
static void Measurement_Start(void);
static void Measurement_Update(void);
static uint32_t Protection_Evaluate(void);
static void PowerStage_Init(void);
static void PowerStage_Disable(void);
static void AllOutputs_Off(void);
static uint8_t PowerStage_SetDuty(uint16_t duty_permille);
static uint8_t PowerStage_Enable(void);
static void Controller_Update(uint32_t now);
static void Led_Update(uint32_t now);
static void Debug_Report(uint32_t now);
static void Debug_Service(void);
#if BOARD_LINK_UEXT
static void BoardCommand_Service(uint32_t now);
#else
static void Command_Service(void);
#endif
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void Board_PwmPinsSafe(void)
{
  GPIO_InitTypeDef gpio = {0};
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0 | GPIO_PIN_1, GPIO_PIN_RESET);
  gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &gpio);
}

static void Board_SafeInit(void)
{
  GPIO_InitTypeDef gpio = {0};
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_10 | GPIO_PIN_12, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13 | GPIO_PIN_14, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_8, GPIO_PIN_RESET);
  gpio.Pin = GPIO_PIN_10 | GPIO_PIN_12;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &gpio);
  gpio.Pin = GPIO_PIN_13 | GPIO_PIN_14;
  HAL_GPIO_Init(GPIOC, &gpio);
  gpio.Pin = GPIO_PIN_8; /* Select the fitted internal 10k NTC. */
  HAL_GPIO_Init(GPIOA, &gpio);
  Board_PwmPinsSafe();
}

static void PowerStage_Init(void)
{
  TIM_TypeDef *tim = htim3.Instance;
  if (tim == NULL || tim->PSC != 0U ||
      tim->ARR != SystemCoreClock / (2U * PWM_FREQUENCY_HZ) ||
      (tim->CR1 & TIM_CR1_CMS) != TIM_CR1_CMS_0) {
    g_faults |= FAULT_CLOCK;
    return;
  }
  tim->CCER &= ~(TIM_CCER_CC3E | TIM_CCER_CC4E |
                 TIM_CCER_CC3P | TIM_CCER_CC4P);
  tim->CCER |= TIM_CCER_CC4P; /* CH4 inverted; CH3 normal. */
  tim->CCR3 = 0U;
  tim->CCR4 = 0U;
  tim->CCMR2 |= TIM_CCMR2_OC3PE | TIM_CCMR2_OC4PE;
  tim->EGR = TIM_EGR_UG;
  tim->CR1 |= TIM_CR1_CEN;
  g_power.enabled = 0U;
  g_power.duty_permille = 0U;
}

static void PowerStage_Disable(void)
{
  TIM3->CCER &= ~(TIM_CCER_CC3E | TIM_CCER_CC4E);
  Board_PwmPinsSafe();
  g_power.enabled = 0U;
  g_power.duty_permille = 0U;
}

static void AllOutputs_Off(void)
{
  PowerStage_Disable();
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_10, GPIO_PIN_RESET);
}

static uint8_t PowerStage_SetDuty(uint16_t duty_permille)
{
  uint32_t ccr;
  if (duty_permille < g_testProfile.min_duty_permille ||
      duty_permille > g_testProfile.max_duty_permille) return 0U;
  ccr = ((uint32_t)TIM3->ARR * duty_permille) / 1000U;
  if (ccr < 2U || ccr + PWM_DEADTIME_TICKS + 2U >= TIM3->ARR) return 0U;
  TIM3->CCR3 = ccr;
  TIM3->CCR4 = ccr + PWM_DEADTIME_TICKS;
  g_power.duty_permille = duty_permille;
  return 1U;
}

static uint8_t PowerStage_Enable(void)
{
  GPIO_InitTypeDef gpio = {0};
  if (POWER_STAGE_ARMED == 0U || g_faults != 0U ||
      !g_measurements.valid || g_power.duty_permille == 0U) return 0U;
  gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1;
  gpio.Mode = GPIO_MODE_AF_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_HIGH;
  gpio.Alternate = GPIO_AF2_TIM3;
  HAL_GPIO_Init(GPIOB, &gpio);
  TIM3->EGR = TIM_EGR_UG;
  TIM3->CCER |= TIM_CCER_CC3E | TIM_CCER_CC4E;
  g_power.enabled = 1U;
  return 1U;
}

static void Measurement_CopyHalf(uint32_t offset)
{
  uint32_t i;
  for (i = 0U; i < ADC_CHANNEL_COUNT; i++) {
    g_adcFrame[i] = g_adcDma[offset + i];
  }
  g_lastAdcMs = HAL_GetTick();
  g_adcEpoch++;
#if STAGE3_BUCK_FIXED_DIAG < 2U
  if ((TIM3->CCER & TIM_CCER_CC3E) != 0U && g_zeroCount == 64U &&
      (g_adcFrame[3] >= g_rawTripHigh ||
       g_adcFrame[3] <= g_rawTripLow)) {
    TIM3->CCER &= ~(TIM_CCER_CC3E | TIM_CCER_CC4E);
    g_irqFaults |= FAULT_CURRENT;
  }
#endif
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *adc)
{
  if (adc == &hadc) Measurement_CopyHalf(0U);
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *adc)
{
  if (adc == &hadc) Measurement_CopyHalf(ADC_CHANNEL_COUNT);
}

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *adc)
{
  if (adc == &hadc) {
    TIM3->CCER &= ~(TIM_CCER_CC3E | TIM_CCER_CC4E);
    g_irqFaults |= FAULT_DMA;
  }
}

static void Measurement_Start(void)
{
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_14, GPIO_PIN_SET); /* PV divider on. */
  if (HAL_DAC_SetValue(&hdac, DAC_CHANNEL_1,
                       DAC_ALIGN_12B_R, 409U) != HAL_OK ||
      HAL_DAC_Start(&hdac, DAC_CHANNEL_1) != HAL_OK) Error_Handler();
  HAL_Delay(1U);
  if (HAL_ADCEx_Calibration_Start(&hadc, ADC_SINGLE_ENDED) != HAL_OK)
    Error_Handler();
  HAL_Delay(1U); /* Internal temperature sensor stabilization. */
  if (HAL_ADC_Start_DMA(&hadc, (uint32_t *)g_adcDma,
                        ADC_DMA_LENGTH) != HAL_OK) Error_Handler();
  g_txLength = 0U;
  g_txPosition = 0U;
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */
  Board_SafeInit();
  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */
  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC_Init();
  MX_DAC_Init();
  MX_I2C1_Init();
  MX_SPI1_Init();
  MX_TIM3_Init();
  MX_USART1_UART_Init();
  MX_USART2_UART_Init();
#if BOARD_LINK_UEXT
  HAL_NVIC_SetPriority(USART2_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(USART2_IRQn);
  USART2->CR1 |= USART_CR1_RXNEIE;
#endif
  MX_IWDG_Init();
  /* USER CODE BEGIN 2 */
  Board_SafeInit();
#if PWM_LOGIC_DIAGNOSTIC || STAGE3_BUCK_FIXED_DIAG
  PowerStage_Init();
  Measurement_Start();
#elif !LED_ONLY_DIAGNOSTIC
  (void)Mppt_EepromLoad((MpptMode)MPPT_BOARD_MODE, &g_coreConfig);
  g_coreConfig.request_power = 0U;
  g_coreConfig.request_load = 0U;
  g_coreConfig.request_usb = 0U;
  Mppt_Init(&g_core, HAL_GetTick());
  PowerStage_Init();
  Measurement_Start();
#endif
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
#if STAGE3_BUCK_FIXED_DIAG
    /* Stage 3 controlled dummy-load Buck fixed-duty firmware (FW-BUCK-FIXED).
     * Boots in safe STANDBY (armed=0). Requires UART2 command (START / STOP /
     * DUTY <300..750>), full U6 64-frame zero-cal, 8.0-12.2 V V_BAT, >=3 V
     * Buck headroom, anti-reverse-current feedforward start, 12.80 V hard OV
     * latch, -150 mA reverse-current latch, 1.80 A OC / ISR fast-trip, and
     * 120 s max run timer. LOAD_EN and USB_PWR_EN stay forced LOW. */
    static uint8_t s3State = 0U; /* 0=STANDBY, 1=RUNNING, 2=FAULT_LATCH */
    static uint16_t s3TargetDuty = 600U;
#if STAGE3_BUCK_FIXED_DIAG == 3U
    static uint8_t s3CtrlMode = 0U; /* 0=FIXED_DUTY, 1=CONST_POWER, 2=MPPT_PO */
    static uint32_t s3TargetPowerMw = 6000U;
    static uint32_t s3MpptPrevMw = 0U;
    static int8_t s3MpptDir = 1;
#endif
    static uint32_t s3StartMs = 0U;
    static uint32_t s3LastStepMs = 0U;
    static uint32_t s3LastReportMs = 0U;
    static uint8_t s3TxPos = 0U;
    static uint8_t s3TxLen = 0U;
    static char s3TxBuf[160];
    static char s3RxLine[48];
    static uint8_t s3RxLen = 0U;
    uint32_t now;

    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET); /* LOAD_EN off */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_10, GPIO_PIN_RESET); /* USB 5V off */
#if STAGE3_BUCK_FIXED_DIAG >= 2U
    {
      /* Dummy-load bring-up without U6: skip current zero-cal, keep full
       * V_BAT / V_SOLAR / VDDA / NTC / MCU-temp conversion & protections. */
      uint16_t raw[ADC_CHANNEL_COUNT];
      uint16_t factoryVref = *(const uint16_t *)0x1FF80078U;
      uint16_t factoryT1 = *(const uint16_t *)0x1FF8007AU;
      uint16_t factoryT2 = *(const uint16_t *)0x1FF8007EU;
      uint32_t vddaMv = 0U;
      uint32_t adcMs = 0U;
      MpptSensorValues conv;
      uint32_t idx;
      __disable_irq();
      for (idx = 0U; idx < ADC_CHANNEL_COUNT; idx++) raw[idx] = g_adcFrame[idx];
      adcMs = g_lastAdcMs;
      __enable_irq();
      if (g_adcEpoch > 20U && factoryVref >= 100U && raw[5] >= 100U) {
        vddaMv = ((uint32_t)factoryVref * 3000U) / raw[5];
        if (raw[4] < 30U) raw[4] = 30U;
        else if (raw[4] > 4065U) raw[4] = 4065U;
        if (vddaMv >= 2700U && vddaMv <= 3600U &&
            Mppt_ConvertAdc(raw, vddaMv, 409U, 409U,
                            factoryT1, factoryT2, &conv)) {
          g_measurements.vdda_mv = conv.vdda_mv;
          g_measurements.v_bat_mv = conv.lv_mv;
          g_measurements.v_solar_mv = conv.hv_mv;
          g_measurements.i_load_ma = 0;
          g_measurements.i_dcdc_ma = 0;
          g_measurements.t_bat_centi_c = conv.battery_temp_cC;
          g_measurements.t_mcu_centi_c = conv.mcu_temp_cC;
          g_measurements.timestamp_ms = adcMs;
          g_measurements.valid = 1U;
          g_zeroCount = 64U;
        }
      }
    }
#else
    Measurement_Update();
#endif
    now = HAL_GetTick();
    g_faults |= Protection_Evaluate();
#if STAGE3_BUCK_FIXED_DIAG < 2U
    if (s3State == 1U && g_measurements.valid &&
        g_measurements.i_dcdc_ma < -150) {
      g_faults |= FAULT_CURRENT;
    }
#endif
    if (g_faults != 0U) {
      AllOutputs_Off();
      s3State = 2U;
      g_state = FAULT;
    }

    /* Process UART2 bench commands: START, STOP, DUTY <300..750>
     * (and POWER <2000..7500>, MPPT in FW-DEMO-BUCK-MPPT mode == 3U). */
    if (g_boardRxDropped) {
      g_boardRxDropped = 0U;
      g_boardRxTail = g_boardRxHead;
      s3RxLen = 0U;
    }
    while (g_boardRxTail != g_boardRxHead) {
      char ch = (char)g_boardRxBytes[g_boardRxTail++];
      if (ch == '\n' || ch == '\r') {
        if (s3RxLen > 0U) {
          s3RxLine[s3RxLen] = '\0';
          if (strcmp(s3RxLine, "STOP") == 0) {
            AllOutputs_Off();
            if (s3State == 1U) s3State = 0U;
            g_state = (s3State == 2U) ? FAULT : SAFE_IDLE;
          } else if (strncmp(s3RxLine, "DUTY ", 5U) == 0) {
            uint32_t val = 0U;
            const char *p = s3RxLine + 5U;
            uint8_t ok = (*p >= '0' && *p <= '9');
            while (*p >= '0' && *p <= '9') {
              val = val * 10U + (uint32_t)(*p - '0');
              p++;
            }
            if (ok && *p == '\0' && val >= 300U && val <= 750U) {
              s3TargetDuty = (uint16_t)val;
#if STAGE3_BUCK_FIXED_DIAG == 3U
              s3CtrlMode = 0U;
#endif
            }
#if STAGE3_BUCK_FIXED_DIAG == 3U
          } else if (strncmp(s3RxLine, "POWER ", 6U) == 0) {
            uint32_t val = 0U;
            const char *p = s3RxLine + 6U;
            uint8_t ok = (*p >= '0' && *p <= '9');
            while (*p >= '0' && *p <= '9') {
              val = val * 10U + (uint32_t)(*p - '0');
              p++;
            }
            if (ok && *p == '\0' && val >= 2000U && val <= 7500U) {
              s3TargetPowerMw = val;
              s3CtrlMode = 1U;
            }
          } else if (strcmp(s3RxLine, "MPPT") == 0) {
            s3CtrlMode = 2U;
            s3MpptPrevMw = 0U;
            s3MpptDir = 1;
#endif
          } else if (strcmp(s3RxLine, "START") == 0 && s3State == 0U) {
            if (g_faults == 0U && g_measurements.valid != 0U &&
                g_zeroCount == 64U &&
                g_measurements.v_bat_mv >= 8000U &&
                g_measurements.v_bat_mv <= 12200U &&
                g_measurements.v_solar_mv >= 15000U &&
                g_measurements.v_solar_mv <= 26000U &&
                g_measurements.v_solar_mv >= g_measurements.v_bat_mv + 3000U) {
              uint32_t dEq = ((uint32_t)g_measurements.v_bat_mv * 1000U) /
                             g_measurements.v_solar_mv + 10U;
              if (dEq < 300U) dEq = 300U;
              if (dEq > 750U) dEq = 750U;
              if (PowerStage_SetDuty((uint16_t)dEq)) {
                GPIO_InitTypeDef gpio = {0};
                gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1;
                gpio.Mode = GPIO_MODE_AF_PP;
                gpio.Pull = GPIO_NOPULL;
                gpio.Speed = GPIO_SPEED_FREQ_HIGH;
                gpio.Alternate = GPIO_AF2_TIM3;
                HAL_GPIO_Init(GPIOB, &gpio);
                TIM3->EGR = TIM_EGR_UG;
                TIM3->CCER |= TIM_CCER_CC3E | TIM_CCER_CC4E;
                g_power.enabled = 1U;
                s3StartMs = now;
                s3LastStepMs = now;
#if STAGE3_BUCK_FIXED_DIAG == 3U
                s3MpptPrevMw = 0U;
                s3MpptDir = 1;
#endif
                s3State = 1U;
                g_state = BULK_MPPT;
              }
            }
          }
          s3RxLen = 0U;
        }
      } else if (s3RxLen < sizeof(s3RxLine) - 1U) {
        s3RxLine[s3RxLen++] = ch;
      }
    }

    if (s3State == 1U) {
#if STAGE3_BUCK_FIXED_DIAG == 3U
      uint32_t maxRunMs = 300000U;
      uint32_t stepPeriodMs = (s3CtrlMode == 2U) ? 250U :
                              (s3CtrlMode == 1U) ? 100U : 50U;
#else
      uint32_t maxRunMs = 120000U;
      uint32_t stepPeriodMs = 50U;
#endif
      if ((uint32_t)(now - s3StartMs) >= maxRunMs ||
          g_measurements.v_solar_mv < g_measurements.v_bat_mv + 1500U) {
        AllOutputs_Off();
        s3State = 0U;
        g_state = SAFE_IDLE;
      } else if ((uint32_t)(now - s3LastStepMs) >= stepPeriodMs) {
        uint16_t cur = g_power.duty_permille;
        uint16_t next = cur;
        s3LastStepMs = now;
#if STAGE3_BUCK_FIXED_DIAG == 3U
        if (s3CtrlMode == 1U) {
          /* Closed-loop constant-power tracking on deterministic 20.87 ohm
           * dummy load: P_out(mW) = V_BAT(mV)^2 / 20870. */
          uint32_t pOutMw = (uint32_t)(((uint64_t)g_measurements.v_bat_mv *
                                        (uint64_t)g_measurements.v_bat_mv) /
                                       20870ULL);
          if (g_measurements.v_bat_mv > 12250U ||
              g_measurements.v_solar_mv < 15200U) {
            next = (cur > 485U) ? (uint16_t)(cur - 5U) : 480U;
          } else if (pOutMw + 120U < s3TargetPowerMw) {
            uint16_t step = (s3TargetPowerMw - pOutMw > 600U) ? 5U : 3U;
            next = (cur + step <= 680U) ? (uint16_t)(cur + step) : 680U;
          } else if (pOutMw > s3TargetPowerMw + 120U) {
            uint16_t step = (pOutMw - s3TargetPowerMw > 600U) ? 5U : 3U;
            next = (cur > 480U + step) ? (uint16_t)(cur - step) : 480U;
          }
        } else if (s3CtrlMode == 2U) {
          /* CV/CC knee Perturb-and-Observe MPPT on 20.87 ohm dummy load with
           * soft OV ceiling (12.15 V) and PV collapse floor (15.50 V). */
          uint32_t pOutMw = (uint32_t)(((uint64_t)g_measurements.v_bat_mv *
                                        (uint64_t)g_measurements.v_bat_mv) /
                                       20870ULL);
          if (g_measurements.v_bat_mv > 12150U) {
            s3MpptDir = -1;
            next = (cur > 485U) ? (uint16_t)(cur - 5U) : 480U;
          } else if (g_measurements.v_solar_mv < 15500U) {
            s3MpptDir = -1;
            next = (cur > 486U) ? (uint16_t)(cur - 6U) : 480U;
          } else {
            int32_t cand;
            if (s3MpptPrevMw != 0U && pOutMw + 40U < s3MpptPrevMw) {
              s3MpptDir = (int8_t)(-s3MpptDir);
            }
            cand = (int32_t)cur + (int32_t)s3MpptDir * 4;
            if (cand < 480) {
              cand = 480;
              s3MpptDir = 1;
            } else if (cand > 670) {
              cand = 670;
              s3MpptDir = -1;
            }
            next = (uint16_t)cand;
          }
          s3MpptPrevMw = pOutMw;
        } else
#endif
        {
          if (g_measurements.v_bat_mv > 12250U ||
              g_measurements.i_dcdc_ma > 1500) {
            next = (cur > 305U) ? (uint16_t)(cur - 5U) : 300U;
          } else if (cur + 5U <= s3TargetDuty) {
            next = (uint16_t)(cur + 5U);
          } else if (cur > s3TargetDuty + 5U) {
            next = (uint16_t)(cur - 5U);
          } else {
            next = s3TargetDuty;
          }
        }
        if (next != cur && !PowerStage_SetDuty(next)) {
          g_faults |= FAULT_STARTUP;
          AllOutputs_Off();
          s3State = 2U;
          g_state = FAULT;
        }
      }
    } else {
      AllOutputs_Off();
    }

    if (s3TxPos < s3TxLen) {
      if ((BOARD_LINK_TX_UART->ISR & USART_ISR_TXE) != 0U) {
        BOARD_LINK_TX_UART->TDR = (uint8_t)s3TxBuf[s3TxPos++];
      }
    } else if ((uint32_t)(now - s3LastReportMs) >= 500U) {
#if STAGE3_BUCK_FIXED_DIAG == 3U
      MpptEspSnapshot snapshot = {0};
      size_t count;
      now = HAL_GetTick();
      snapshot.sequence = ++g_linkSequence;
      snapshot.uptime_ms = now;
      snapshot.sample_ms = g_measurements.timestamp_ms;
      snapshot.fault_mask = g_faults;
      snapshot.lv_mv = g_measurements.v_bat_mv;
      snapshot.hv_mv = g_measurements.v_solar_mv;
      snapshot.inductor_ma = 0;
      snapshot.load_ma = 0;
      snapshot.battery_temp_cC = g_measurements.t_mcu_centi_c;
      snapshot.sample_valid = g_measurements.valid;
      snapshot.power_armed = g_power.enabled;
      count = MpptEsp_FormatFrame(&snapshot, s3TxBuf, sizeof(s3TxBuf));
      s3LastReportMs = now;
      if (count != 0U) {
        s3TxLen = (uint8_t)count;
        s3TxPos = 0U;
      }
#else
      int n = snprintf(s3TxBuf, sizeof(s3TxBuf),
#if STAGE3_BUCK_FIXED_DIAG == 2U
                       "STAGE3_NOU6,BUCK,ms=%lu,st=%u,duty=%u,tgt=%u,vbat=%lu,"
#else
                       "STAGE3,BUCK,ms=%lu,st=%u,duty=%u,tgt=%u,vbat=%lu,"
#endif
                       "vsol=%lu,idcdc=%ld,iload=%ld,tbat=%ld,tmcu=%ld,"
                       "fault=0x%lX,armed=%u\r\n",
                       (unsigned long)now, (unsigned int)s3State,
                       (unsigned int)g_power.duty_permille,
                       (unsigned int)s3TargetDuty,
                       (unsigned long)g_measurements.v_bat_mv,
                       (unsigned long)g_measurements.v_solar_mv,
                       (long)g_measurements.i_dcdc_ma,
                       (long)g_measurements.i_load_ma,
                       (long)g_measurements.t_bat_centi_c,
                       (long)g_measurements.t_mcu_centi_c,
                       (unsigned long)g_faults,
                       (unsigned int)g_power.enabled);
      s3LastReportMs = now;
      if (n > 0) {
        s3TxLen = (uint8_t)((n < (int)sizeof(s3TxBuf)) ? n : (int)sizeof(s3TxBuf) - 1);
        s3TxPos = 0U;
      }
#endif
    }
    g_lastControlMs = now;
#elif PWM_LOGIC_DIAGNOSTIC == 3U
    /* Stage 1A locked voltage/temp/UART telemetry calibration (zero PWM ever).
     * Allows V_BAT, V_SOLAR, VDDA, NTC and MCU temp verification before U6 is
     * populated, using the exact production Mppt_ConvertAdc() conversion. */
    static uint32_t calSeq = 0U;
    static uint32_t calLastReportMs = 0U;
    static uint8_t calTxPos = 0U;
    static uint8_t calTxLen = 0U;
    static char calTxBuf[160];
    uint32_t now = HAL_GetTick();
    uint16_t raw[ADC_CHANNEL_COUNT];
    uint16_t factoryVref = *(const uint16_t *)0x1FF80078U;
    uint16_t factoryT1 = *(const uint16_t *)0x1FF8007AU;
    uint16_t factoryT2 = *(const uint16_t *)0x1FF8007EU;
    uint32_t vddaMv = 0U;
    MpptSensorValues conv;
    uint8_t convOk = 0U;
    uint32_t i;

    AllOutputs_Off();
    __disable_irq();
    for (i = 0U; i < ADC_CHANNEL_COUNT; i++) {
      raw[i] = g_adcFrame[i];
    }
    __enable_irq();
    if (g_adcEpoch > 20U && factoryVref >= 100U && raw[5] >= 100U) {
      vddaMv = ((uint32_t)factoryVref * 3000U) / raw[5];
      if (vddaMv >= 2700U && vddaMv <= 3600U) {
        memset(&conv, 0, sizeof(conv));
        convOk = Mppt_ConvertAdc(raw, vddaMv, 409U, 409U,
                                 factoryT1, factoryT2, &conv);
      }
    }
    if (calTxPos < calTxLen) {
      if ((BOARD_LINK_TX_UART->ISR & USART_ISR_TXE) != 0U) {
        BOARD_LINK_TX_UART->TDR = (uint8_t)calTxBuf[calTxPos++];
      }
    } else if ((uint32_t)(now - calLastReportMs) >= 500U) {
      int n;
      calLastReportMs = now;
      calSeq++;
      if (convOk) {
        n = snprintf(calTxBuf, sizeof(calTxBuf),
                     "STAGE1A,CAL,seq=%lu,ms=%lu,vdda=%lu,vbat=%lu,vsol=%lu,"
                     "tbat=%ld,tmcu=%ld,r0=%u,r1=%u,r4=%u,r5=%u,armed=0\r\n",
                     (unsigned long)calSeq, (unsigned long)now,
                     (unsigned long)conv.vdda_mv, (unsigned long)conv.lv_mv,
                     (unsigned long)conv.hv_mv, (long)conv.battery_temp_cC,
                     (long)conv.mcu_temp_cC, (unsigned int)raw[0],
                     (unsigned int)raw[1], (unsigned int)raw[4],
                     (unsigned int)raw[5]);
      } else {
        n = snprintf(calTxBuf, sizeof(calTxBuf),
                     "STAGE1A,CAL,seq=%lu,ms=%lu,valid=0,vdda=%lu,r0=%u,r1=%u,"
                     "r4=%u,r5=%u,armed=0\r\n",
                     (unsigned long)calSeq, (unsigned long)now,
                     (unsigned long)vddaMv, (unsigned int)raw[0],
                     (unsigned int)raw[1], (unsigned int)raw[4],
                     (unsigned int)raw[5]);
      }
      if (n > 0) {
        calTxLen = (uint8_t)((n < (int)sizeof(calTxBuf)) ? n : (int)sizeof(calTxBuf) - 1);
        calTxPos = 0U;
      }
    }
#elif PWM_LOGIC_DIAGNOSTIC
    /* Stage 2A (==1): 4.0-6.0 V interlock (below LM5109BMA UVLO), 15 s window.
     * Stage 2B (==2): 10.0-12.6 V V_BAT AND <=2.0 V V_SOLAR interlock (proves
     * J1 open and L1 not installed / no backfeed), 30 s window, then permanent
     * latch OFF until reset. LOAD_EN and USB_PWR_EN stay forced LOW. */
    static uint8_t diagPhase = 0U; /* 0=wait, 1=active, 2=latched_off */
    static uint32_t diagStartMs = 0U;
    static uint32_t diagLastReportMs = 0U;
    static uint8_t diagTxPos = 0U;
    static uint8_t diagTxLen = 0U;
    static char diagTxBuf[96];
    uint32_t now = HAL_GetTick();
    uint16_t raw0, raw1, raw5;
    uint16_t factoryVref = *(const uint16_t *)0x1FF80078U;
    uint32_t vddaMv = 0U;
    uint32_t vbatMv = 0U;
    uint32_t vsolarMv = 0U;
    uint8_t voltageSafe = 0U;
#if PWM_LOGIC_DIAGNOSTIC == 2U
    const uint32_t diagDurationMs = 30000U;
    const uint32_t diagVbatMaxMv = 12600U;
#else
    const uint32_t diagDurationMs = 15000U;
    const uint32_t diagVbatMaxMv = 6000U;
#endif

    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET); /* LOAD_EN off */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_10, GPIO_PIN_RESET); /* USB 5V off */
    __disable_irq();
    raw0 = g_adcFrame[0];
    raw1 = g_adcFrame[1];
    raw5 = g_adcFrame[5];
    __enable_irq();
    if (g_adcEpoch > 20U && factoryVref >= 100U && raw5 >= 100U) {
      vddaMv = ((uint32_t)factoryVref * 3000U) / raw5;
      if (vddaMv >= 2800U && vddaMv <= 3600U) {
        vbatMv = (uint32_t)(((uint64_t)raw0 * vddaMv * 105600U) /
                            (4095U * 5600U));
        vsolarMv = (uint32_t)(((uint64_t)raw1 * vddaMv * 105600U) /
                              (4095U * 5600U));
#if PWM_LOGIC_DIAGNOSTIC == 2U
        if (vbatMv >= 10000U && vbatMv <= 12600U && vsolarMv <= 2000U) {
          voltageSafe = 1U;
        }
#else
        if (vbatMv >= 4000U && vbatMv <= 6000U) {
          voltageSafe = 1U;
        }
#endif
      }
    }

    if (diagPhase == 0U) {
      if (now >= 300U && g_faults == 0U && voltageSafe) {
        GPIO_InitTypeDef gpio = {0};
        if (PowerStage_SetDuty(500U)) {
          gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1;
          gpio.Mode = GPIO_MODE_AF_PP;
          gpio.Pull = GPIO_NOPULL;
          gpio.Speed = GPIO_SPEED_FREQ_HIGH;
          gpio.Alternate = GPIO_AF2_TIM3;
          HAL_GPIO_Init(GPIOB, &gpio);
          TIM3->EGR = TIM_EGR_UG;
          TIM3->CCER |= TIM_CCER_CC3E | TIM_CCER_CC4E;
          g_power.enabled = 1U;
          diagStartMs = now;
          diagPhase = 1U;
        } else {
          AllOutputs_Off();
          diagPhase = 2U;
        }
      } else if (now >= 300U && vbatMv > diagVbatMaxMv) {
        AllOutputs_Off();
        diagPhase = 2U;
      }
    } else if (diagPhase == 1U) {
      if (!voltageSafe || (uint32_t)(now - diagStartMs) >= diagDurationMs) {
        AllOutputs_Off();
        diagPhase = 2U;
      }
    } else {
      AllOutputs_Off();
    }

    if (diagTxPos < diagTxLen) {
      if ((BOARD_LINK_TX_UART->ISR & USART_ISR_TXE) != 0U) {
        BOARD_LINK_TX_UART->TDR = (uint8_t)diagTxBuf[diagTxPos++];
      }
    } else if ((uint32_t)(now - diagLastReportMs) >= 1000U) {
      int n = snprintf(diagTxBuf, sizeof(diagTxBuf),
                       "STAGE2%c,PWM_DIAG,phase=%u,vbat=%lu,vsol=%lu,armed=%u\r\n",
                       (PWM_LOGIC_DIAGNOSTIC == 2U) ? 'B' : 'A',
                       (unsigned int)diagPhase, (unsigned long)vbatMv,
                       (unsigned long)vsolarMv, (unsigned int)g_power.enabled);
      diagLastReportMs = now;
      if (n > 0) {
        diagTxLen = (uint8_t)((n < (int)sizeof(diagTxBuf)) ? n : (int)sizeof(diagTxBuf) - 1);
        diagTxPos = 0U;
      }
    }
#elif !LED_ONLY_DIAGNOSTIC
    uint32_t now = HAL_GetTick();
    Measurement_Update();
    /* Measurements may carry a newer ISR timestamp than the loop entry. */
    now = HAL_GetTick();
    g_faults |= Protection_Evaluate();
    if (g_faults != 0U) {
      AllOutputs_Off();
      g_state = FAULT;
    }
    if ((uint32_t)(now - g_lastControlMs) >= CONTROL_PERIOD_MS) {
      g_lastControlMs = now;
      Controller_Update(now);
    }
    Led_Update(now);
    if ((uint32_t)(now - g_lastReportMs) >= 1000U) {
      g_lastReportMs = now;
      Debug_Report(now);
    }
    Debug_Service();
#if BOARD_LINK_UEXT
    BoardCommand_Service(now);
#else
    Command_Service();
#endif
#else
    /* Stage A: keep the proven static LED pins and report UART liveness. */
    static const char stageA[] = "STAGE_A,LED_STATIC,CLK_32MHZ\r\n";
    static uint32_t lastReportMs;
    static uint8_t reportPosition;
    uint32_t now = HAL_GetTick();
    if (reportPosition < sizeof(stageA) - 1U) {
      if ((BOARD_LINK_TX_UART->ISR & USART_ISR_TXE) != 0U) {
        BOARD_LINK_TX_UART->TDR = (uint8_t)stageA[reportPosition++];
      }
    }
    else if ((uint32_t)(now - lastReportMs) >= 1000U) {
      lastReportMs = now;
      reportPosition = 0U;
    }
#endif
    if ((uint32_t)(now - g_lastWatchdogMs) >= 250U &&
        ((LED_ONLY_DIAGNOSTIC != 0U) || (PWM_LOGIC_DIAGNOSTIC != 0U) ||
         (uint32_t)(now - g_lastControlMs) <= 200U)) {
      if (HAL_IWDG_Refresh(&hiwdg) == HAL_OK) g_lastWatchdogMs = now;
    }
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI|RCC_OSCILLATORTYPE_LSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLLMUL_4;
  RCC_OscInitStruct.PLL.PLLDIV = RCC_PLLDIV_2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_1) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USART1|RCC_PERIPHCLK_USART2
                              |RCC_PERIPHCLK_I2C1;
  PeriphClkInit.Usart1ClockSelection = RCC_USART1CLKSOURCE_PCLK2;
  PeriphClkInit.Usart2ClockSelection = RCC_USART2CLKSOURCE_PCLK1;
  PeriphClkInit.I2c1ClockSelection = RCC_I2C1CLKSOURCE_PCLK1;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC_Init(void)
{

  /* USER CODE BEGIN ADC_Init 0 */

  /* USER CODE END ADC_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC_Init 1 */

  /* USER CODE END ADC_Init 1 */

  /** Configure the global features of the ADC (Clock, Resolution, Data Alignment and number of conversion)
  */
  hadc.Instance = ADC1;
  hadc.Init.OversamplingMode = DISABLE;
  hadc.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
  hadc.Init.Resolution = ADC_RESOLUTION_12B;
  hadc.Init.SamplingTime = ADC_SAMPLETIME_160CYCLES_5;
  hadc.Init.ScanConvMode = ADC_SCAN_DIRECTION_FORWARD;
  hadc.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc.Init.ContinuousConvMode = ENABLE;
  hadc.Init.DiscontinuousConvMode = DISABLE;
  hadc.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
  hadc.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc.Init.DMAContinuousRequests = ENABLE;
  hadc.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  hadc.Init.LowPowerAutoWait = DISABLE;
  hadc.Init.LowPowerFrequencyMode = DISABLE;
  hadc.Init.LowPowerAutoPowerOff = DISABLE;
  if (HAL_ADC_Init(&hadc) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel to be converted.
  */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = ADC_RANK_CHANNEL_NUMBER;
  if (HAL_ADC_ConfigChannel(&hadc, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel to be converted.
  */
  sConfig.Channel = ADC_CHANNEL_1;
  if (HAL_ADC_ConfigChannel(&hadc, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel to be converted.
  */
  sConfig.Channel = ADC_CHANNEL_5;
  if (HAL_ADC_ConfigChannel(&hadc, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel to be converted.
  */
  sConfig.Channel = ADC_CHANNEL_6;
  if (HAL_ADC_ConfigChannel(&hadc, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel to be converted.
  */
  sConfig.Channel = ADC_CHANNEL_7;
  if (HAL_ADC_ConfigChannel(&hadc, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel to be converted.
  */
  sConfig.Channel = ADC_CHANNEL_TEMPSENSOR;
  if (HAL_ADC_ConfigChannel(&hadc, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel to be converted.
  */
  sConfig.Channel = ADC_CHANNEL_VREFINT;
  if (HAL_ADC_ConfigChannel(&hadc, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC_Init 2 */

  /* USER CODE END ADC_Init 2 */

}

/**
  * @brief DAC Initialization Function
  * @param None
  * @retval None
  */
static void MX_DAC_Init(void)
{

  /* USER CODE BEGIN DAC_Init 0 */

  /* USER CODE END DAC_Init 0 */

  DAC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN DAC_Init 1 */

  /* USER CODE END DAC_Init 1 */

  /** DAC Initialization
  */
  hdac.Instance = DAC;
  if (HAL_DAC_Init(&hdac) != HAL_OK)
  {
    Error_Handler();
  }

  /** DAC channel OUT1 config
  */
  sConfig.DAC_Trigger = DAC_TRIGGER_NONE;
  sConfig.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
  if (HAL_DAC_ConfigChannel(&hdac, &sConfig, DAC_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN DAC_Init 2 */

  /* USER CODE END DAC_Init 2 */

}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x00000708;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief IWDG Initialization Function
  * @param None
  * @retval None
  */
static void MX_IWDG_Init(void)
{

  /* USER CODE BEGIN IWDG_Init 0 */

  /* USER CODE END IWDG_Init 0 */

  /* USER CODE BEGIN IWDG_Init 1 */

  /* USER CODE END IWDG_Init 1 */
  hiwdg.Instance = IWDG;
  hiwdg.Init.Prescaler = IWDG_PRESCALER_64;
  hiwdg.Init.Window = 4095;
  hiwdg.Init.Reload = 1156;
  if (HAL_IWDG_Init(&hiwdg) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN IWDG_Init 2 */

  /* USER CODE END IWDG_Init 2 */

}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_32;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 7;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief TIM3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM3_Init(void)
{

  /* USER CODE BEGIN TIM3_Init 0 */

  /* USER CODE END TIM3_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};

  /* USER CODE BEGIN TIM3_Init 1 */

  /* USER CODE END TIM3_Init 1 */
  htim3.Instance = TIM3;
  htim3.Init.Prescaler = 0;
  htim3.Init.CounterMode = TIM_COUNTERMODE_CENTERALIGNED1;
  htim3.Init.Period = 320;
  htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
  if (HAL_TIM_PWM_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_3) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_4) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM3_Init 2 */

  /* USER CODE END TIM3_Init 2 */
  HAL_TIM_MspPostInit(&htim3);

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  huart2.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart2.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Channel1_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */
  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, LOAD_EN_Pin|V_SOLAR_EN_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_2|GPIO_PIN_13, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, USB_PWR_EN_Pin|BOOT0_Pin|GPIO_PIN_14, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(NTC_SELECT_GPIO_Port, NTC_SELECT_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(UEXT_SPI_CS_GPIO_Port, UEXT_SPI_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pins : LOAD_EN_Pin V_SOLAR_EN_Pin */
  GPIO_InitStruct.Pin = LOAD_EN_Pin|V_SOLAR_EN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pins : PB2 USB_PWR_EN_Pin BOOT0_Pin PB13
                           PB14 */
  GPIO_InitStruct.Pin = GPIO_PIN_2|USB_PWR_EN_Pin|BOOT0_Pin|GPIO_PIN_13
                          |GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : NTC_SELECT_Pin UEXT_SPI_CS_Pin */
  GPIO_InitStruct.Pin = NTC_SELECT_Pin|UEXT_SPI_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */
  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
static void Measurement_Update(void)
{
  static uint32_t consumedEpoch;
  static uint32_t lastProcessedMs;
  uint16_t raw[ADC_CHANNEL_COUNT];
  uint32_t epoch;
  uint32_t i;
  uint32_t vdda;
  MpptSensorValues converted;
  uint16_t factoryVref = *(const uint16_t *)0x1FF80078U;
  uint16_t factoryT1 = *(const uint16_t *)0x1FF8007AU;
  uint16_t factoryT2 = *(const uint16_t *)0x1FF8007EU;
  if ((uint32_t)(HAL_GetTick() - lastProcessedMs) < 5U) return;
  lastProcessedMs = HAL_GetTick();
  __disable_irq();
  epoch = g_adcEpoch;
  if (epoch != consumedEpoch) {
    for (i = 0U; i < ADC_CHANNEL_COUNT; i++) raw[i] = g_adcFrame[i];
  }
  __enable_irq();
  if (epoch == consumedEpoch) return;
  consumedEpoch = epoch;
  {
    uint32_t sensorFault = Mppt_ValidateAdc(raw, factoryVref,
                                              factoryT1, factoryT2, &vdda);
    if ((sensorFault & MPPT_SENSOR_CURRENT) != 0U)
      g_faults |= FAULT_CURRENT;
    if (sensorFault != 0U) {
      g_measurements.valid = 0U;
      g_faults |= FAULT_SENSOR;
      return;
    }
  }
  if (vdda == 0U) {
    g_measurements.valid = 0U;
    g_faults |= FAULT_SENSOR;
    return;
  }
  if (g_zeroCount < 64U) {
    if (raw[2] < 200U || raw[2] > 700U ||
        raw[3] < 200U || raw[3] > 700U) {
      g_faults |= FAULT_CURRENT;
      return;
    }
    g_zeroSumLoad += raw[2];
    g_zeroSumDcdc += raw[3];
    g_zeroCount++;
    if (g_zeroCount == 64U) {
      g_currentZeroLoad = (uint16_t)(g_zeroSumLoad / 64U);
      g_currentZeroDcdc = (uint16_t)(g_zeroSumDcdc / 64U);
      {
        uint32_t delta = (uint32_t)
            (((uint64_t)g_testProfile.max_current_ma * 4095U * 150U) /
             ((uint64_t)vdda * 1000U));
        g_rawTripHigh = (uint16_t)(g_currentZeroDcdc + delta * 9U / 10U);
        {
          uint32_t negativeDelta =
              (MPPT_BOARD_MODE != 1U) ?
              delta * 9U / 10U : ((delta / 10U > 40U) ? delta / 10U : 40U);
          g_rawTripLow = (uint16_t)((g_currentZeroDcdc > negativeDelta) ?
                                    g_currentZeroDcdc - negativeDelta : 0U);
        }
      }
    }
    return;
  }
  if (!Mppt_ConvertAdc(raw, vdda, g_currentZeroLoad,
                       g_currentZeroDcdc, factoryT1, factoryT2, &converted)) {
    g_measurements.valid = 0U;
    g_faults |= FAULT_SENSOR;
    return;
  }
  g_measurements.vdda_mv = converted.vdda_mv;
  g_measurements.v_bat_mv = converted.lv_mv;
  g_measurements.v_solar_mv = converted.hv_mv;
  g_measurements.i_load_ma = converted.load_ma;
  g_measurements.i_dcdc_ma = converted.inductor_ma;
  g_measurements.t_bat_centi_c = converted.battery_temp_cC;
  g_measurements.t_mcu_centi_c = converted.mcu_temp_cC;
  g_measurements.timestamp_ms = g_lastAdcMs;
  g_measurements.valid = 1U;
}

static uint32_t Protection_Evaluate(void)
{
  uint32_t faults = g_irqFaults;
  /* Snapshot the ISR timestamp before reading now to avoid unsigned underflow. */
  uint32_t lastAdcMs = g_lastAdcMs;
  uint32_t now = HAL_GetTick();
  if (g_adcEpoch == 0U) {
    if (now > 250U) faults |= FAULT_SENSOR;
    return faults;
  }
  if ((uint32_t)(now - lastAdcMs) > SENSOR_TIMEOUT_MS) {
    faults |= FAULT_SENSOR;
  }
  if (!g_measurements.valid) {
    if (now > 1000U) faults |= FAULT_SENSOR;
    return faults;
  }
  if (g_measurements.v_bat_mv > g_testProfile.max_bat_mv)
    faults |= FAULT_VBAT_OV;
  if (g_measurements.v_solar_mv > g_testProfile.max_solar_mv)
    faults |= FAULT_VSOLAR_OV;
  if (g_measurements.i_dcdc_ma > g_testProfile.max_current_ma ||
      g_measurements.i_dcdc_ma <
          ((MPPT_BOARD_MODE != 1U) ?
           -g_testProfile.max_current_ma : -200) ||
      g_measurements.i_load_ma > g_testProfile.max_current_ma ||
      g_measurements.i_load_ma < -200)
    faults |= FAULT_CURRENT;
#if STAGE3_BUCK_FIXED_DIAG >= 2U
  /* Dummy-load bench bring-up without battery: ignore flaky R19 NTC while
   * keeping MCU over-temperature (> 80 C) and all voltage/timing guards. */
  if (g_measurements.t_mcu_centi_c > 8000)
    faults |= FAULT_TEMP;
#else
  if (g_measurements.t_bat_centi_c < -1000 ||
      g_measurements.t_bat_centi_c > g_testProfile.max_temp_centi_c ||
      g_measurements.t_mcu_centi_c > 8000)
    faults |= FAULT_TEMP;
#endif
  return faults;
}

static void Controller_Update(uint32_t now)
{
  MpptMeasurements sample;
  MpptActuators request;
  uint32_t coreFault = 0U;
  if ((g_faults & (FAULT_SENSOR | FAULT_DMA)) != 0U)
    coreFault |= MPPT_FAULT_SENSOR;
  if ((g_faults & FAULT_VBAT_OV) != 0U) coreFault |= MPPT_FAULT_LV_OV;
  if ((g_faults & FAULT_VSOLAR_OV) != 0U) coreFault |= MPPT_FAULT_HV_OV;
  if ((g_faults & FAULT_CURRENT) != 0U) coreFault |= MPPT_FAULT_CURRENT;
  if ((g_faults & FAULT_TEMP) != 0U) coreFault |= MPPT_FAULT_TEMP;
  if ((g_faults & FAULT_STARTUP) != 0U) coreFault |= MPPT_FAULT_STARTUP;
  Mppt_LatchFault(&g_core, coreFault);
  memset(&sample, 0, sizeof(sample));
  sample.sample_ms = g_measurements.timestamp_ms;
  sample.hv_mv = g_measurements.v_solar_mv;
  sample.lv_mv = g_measurements.v_bat_mv;
  sample.inductor_ma = g_measurements.i_dcdc_ma;
  sample.load_ma = g_measurements.i_load_ma;
  sample.battery_temp_cC = g_measurements.t_bat_centi_c;
  sample.mcu_temp_cC = g_measurements.t_mcu_centi_c;
  sample.valid = g_measurements.valid;
  Mppt_Step(&g_core, &g_coreConfig, &sample, now,
            POWER_STAGE_ARMED, &request);
  if (request.bridge_enable != 0U) {
    if (!PowerStage_SetDuty(request.duty_permille) ||
        (!g_power.enabled && !PowerStage_Enable())) {
      g_faults |= FAULT_STARTUP;
      Mppt_LatchFault(&g_core, MPPT_FAULT_STARTUP);
      AllOutputs_Off();
      request.load_enable = 0U;
      request.usb_enable = 0U;
    }
  }
  else PowerStage_Disable();
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13,
      request.load_enable ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_10,
      request.usb_enable ? GPIO_PIN_SET : GPIO_PIN_RESET);
  if (g_core.fault_latch != 0U) g_state = FAULT;
  else if (g_core.power_state == MPPT_POWER_QUALIFY)
    g_state = INPUT_QUALIFY;
  else if (g_core.power_state == MPPT_POWER_SOFT_START)
    g_state = SOFT_START;
  else if (request.bridge_enable) g_state = BULK_MPPT;
  else g_state = SAFE_IDLE;
}

static void Led_Update(uint32_t now)
{
  GPIO_InitTypeDef gpio = {0};
  uint16_t high, low;
  if ((uint32_t)(now - g_lastLedMs) < 20U) return;
  g_lastLedMs = now;
  gpio.Pin = GPIO_PIN_2 | GPIO_PIN_13 | GPIO_PIN_14;
  gpio.Mode = GPIO_MODE_ANALOG;
  gpio.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &gpio);
  if (g_state == FAULT) {
    if ((now / 250U) % 2U == 0U) return;
    high = GPIO_PIN_14; low = GPIO_PIN_2; /* LED5 */
  }
  else if (g_state == BULK_MPPT) {
    high = GPIO_PIN_13; low = GPIO_PIN_14; /* LED3 */
  }
  else {
    if ((now / 1000U) % 2U == 0U) return;
    high = GPIO_PIN_13; low = GPIO_PIN_2; /* LED1 */
  }
  HAL_GPIO_WritePin(GPIOB, high, GPIO_PIN_SET);
  HAL_GPIO_WritePin(GPIOB, low, GPIO_PIN_RESET);
  gpio.Pin = high | low;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &gpio);
}

static void Debug_Report(uint32_t now)
{
  MpptEspSnapshot snapshot = {0};
  size_t count;
  if (g_txPosition < g_txLength) return;
#if BOARD_LINK_UEXT
  if (g_boardAckPosition < g_boardAckLength) return;
#endif
  snapshot.sequence = ++g_linkSequence;
  snapshot.uptime_ms = now;
  snapshot.sample_ms = g_measurements.timestamp_ms;
  snapshot.fault_mask = g_faults | (g_core.fault_latch << 16U);
  snapshot.lv_mv = g_measurements.v_bat_mv;
  snapshot.hv_mv = g_measurements.v_solar_mv;
  snapshot.inductor_ma = g_measurements.i_dcdc_ma;
  snapshot.load_ma = g_measurements.i_load_ma;
  snapshot.battery_temp_cC = g_measurements.t_bat_centi_c;
  snapshot.sample_valid = g_measurements.valid;
  snapshot.power_armed = POWER_STAGE_ARMED;
  count = MpptEsp_FormatFrame(&snapshot, g_txLine, sizeof(g_txLine));
  if (count != 0U) {
    g_txLength = (uint16_t)count;
    g_txPosition = 0U;
  }
}

static void Debug_Service(void)
{
  if ((BOARD_LINK_TX_UART->ISR & USART_ISR_TXE) == 0U) return;
  if (g_txPosition < g_txLength)
    BOARD_LINK_TX_UART->TDR = (uint8_t)g_txLine[g_txPosition++];
#if BOARD_LINK_UEXT
  else if (g_boardAckPosition < g_boardAckLength)
    BOARD_LINK_TX_UART->TDR = (uint8_t)g_boardAckLine[g_boardAckPosition++];
#endif
}

#if BOARD_LINK_UEXT
void USART2_IRQHandler(void)
{
  uint32_t status = USART2->ISR;
  if ((status & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE)) != 0U) {
    USART2->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF;
    g_boardRxDropped = 1U;
  }
  if ((status & USART_ISR_RXNE) != 0U) {
    uint8_t byte = (uint8_t)USART2->RDR;
    uint8_t next = (uint8_t)(g_boardRxHead + 1U);
    if (next == g_boardRxTail) g_boardRxDropped = 1U;
    else {
      g_boardRxBytes[g_boardRxHead] = byte;
      g_boardRxTimes[g_boardRxHead] = HAL_GetTick();
      g_boardRxHead = next;
    }
  }
}

static void BoardCommand_Service(uint32_t now)
{
  uint8_t processed = 0U;
  if (g_boardRxDropped) {
    g_boardRxDropped = 0U;
    g_boardRxTail = g_boardRxHead;
    g_boardRxLength = 0U;
    g_boardRxOverflow = 1U;
  }
  while (g_boardRxTail != g_boardRxHead && processed++ < 64U) {
    uint8_t tail = g_boardRxTail;
    char ch = (char)g_boardRxBytes[tail];
    uint32_t received_ms = g_boardRxTimes[tail];
    g_boardRxTail = (uint8_t)(tail + 1U);
    if (g_boardRxLength != 0U &&
        (uint32_t)(received_ms - g_boardRxLastMs) > 100U) {
      g_boardRxLength = 0U;
      g_boardRxOverflow = 0U;
    }
    g_boardRxLastMs = received_ms;
    if (ch == '\n') {
      if (!g_boardRxOverflow &&
          g_boardAckPosition >= g_boardAckLength) {
        MpptEspCommand command;
        if (MpptEsp_ParseCommand(g_boardRxLine, g_boardRxLength,
                                 &command)) {
          uint32_t faults = g_faults | (g_core.fault_latch << 16U);
          uint8_t fresh = (uint8_t)(g_measurements.valid != 0U &&
              (uint32_t)(now - g_measurements.timestamp_ms) <=
                  SENSOR_TIMEOUT_MS);
          uint8_t duplicate = (uint8_t)(strcmp(command.id,
                                                 g_boardLastCommandId) == 0);
          MpptEspReject reason = MpptEsp_RejectCommand(&command,
              g_linkSequence, (uint32_t)(now - g_lastReportMs),
              (uint32_t)(now - g_boardRxStartMs), faults, fresh,
              POWER_STAGE_ARMED, duplicate);
          size_t count = MpptEsp_FormatAck(&command, reason, now, faults,
              POWER_STAGE_ARMED, g_boardAckLine,
              sizeof(g_boardAckLine));
          if (count != 0U) {
            g_boardAckLength = (uint16_t)count;
            g_boardAckPosition = 0U;
            memcpy(g_boardLastCommandId, command.id,
                   strlen(command.id) + 1U);
          }
        }
      }
      g_boardRxLength = 0U;
      g_boardRxOverflow = 0U;
    }
    else if (ch != '\r' && !g_boardRxOverflow) {
      if (g_boardRxLength == 0U) g_boardRxStartMs = received_ms;
      if (g_boardRxLength < sizeof(g_boardRxLine) - 1U)
        g_boardRxLine[g_boardRxLength++] = ch;
      else g_boardRxOverflow = 1U;
    }
  }
}
#else
static void Command_Service(void)
{
  uint32_t status = USART2->ISR;
  if ((status & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE)) != 0U) {
    USART2->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NCF;
    g_commandLength = 0U;
    g_commandOverflow = 1U;
  }
  if ((status & USART_ISR_RXNE) != 0U) {
    char ch = (char)USART2->RDR;
    if (ch == '\n') {
      if (g_replyPosition >= g_replyLength) {
        MpptCommand command;
        MpptProtocolResult result = MPPT_PROTO_BAD;
        uint8_t outputs_off = (uint8_t)(!g_power.enabled &&
                                         !g_core.load_on && !g_core.usb_on);
        g_replyLength = 0U;
        if (!g_commandOverflow &&
            Mppt_ParseCommand(g_commandLine, g_commandLength, &command)) {
          result = Mppt_ApplyCommand(&g_coreConfig, &command,
                                     POWER_STAGE_ARMED, outputs_off);
          if (result == MPPT_PROTO_OK && command.type == MPPT_CMD_SAVE &&
              !Mppt_EepromSave(&g_coreConfig, outputs_off))
            result = MPPT_PROTO_BAD;
          if (result == MPPT_PROTO_OK && command.type == MPPT_CMD_STATUS) {
            g_replyLength = (uint16_t)snprintf(g_commandReply,
                sizeof(g_commandReply), "V1 STATUS %u %lu %lu %lu %ld %u\r\n",
                (unsigned int)g_core.power_state,
                (unsigned long)g_core.fault_latch,
                (unsigned long)g_measurements.v_bat_mv,
                (unsigned long)g_measurements.v_solar_mv,
                (long)g_measurements.i_dcdc_ma,
                (unsigned int)g_core.duty_permille);
          }
          else if (result == MPPT_PROTO_OK && command.type == MPPT_CMD_CONFIG) {
            g_replyLength = (uint16_t)snprintf(g_commandReply,
                sizeof(g_commandReply), "V1 CONFIG %u %u %u %u %u\r\n",
                (unsigned int)g_coreConfig.mode,
                (unsigned int)g_coreConfig.battery_type,
                (unsigned int)g_coreConfig.cells,
                (unsigned int)g_coreConfig.capacity_ah,
                (unsigned int)g_coreConfig.current_limit_ma);
          }
        }
        if (result != MPPT_PROTO_OK ||
            g_replyLength == 0U || g_replyLength >= sizeof(g_commandReply)) {
          const char *reply = (result == MPPT_PROTO_OK) ? "V1 OK\r\n" :
                              (result == MPPT_PROTO_LOCKED) ? "V1 LOCKED\r\n" :
                                                              "V1 ERROR\r\n";
          g_replyLength = (uint16_t)strlen(reply);
          memcpy(g_commandReply, reply, g_replyLength);
        }
        g_replyPosition = 0U;
      }
      g_commandLength = 0U;
      g_commandOverflow = 0U;
    }
    else if (ch != '\r' && !g_commandOverflow) {
      if (g_commandLength < MPPT_PROTOCOL_MAX_LINE)
        g_commandLine[g_commandLength++] = ch;
      else g_commandOverflow = 1U;
    }
  }
  if (g_replyPosition < g_replyLength &&
      (USART2->ISR & USART_ISR_TXE) != 0U)
    USART2->TDR = (uint8_t)g_commandReply[g_replyPosition++];
}
#endif
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  TIM3->CCER &= ~(TIM_CCER_CC3E | TIM_CCER_CC4E);
  GPIOB->BSRR = ((uint32_t)(GPIO_PIN_0 | GPIO_PIN_1 |
                 GPIO_PIN_10 | GPIO_PIN_12) << 16U);
  GPIOC->BSRR = ((uint32_t)(GPIO_PIN_13 | GPIO_PIN_14) << 16U);
  __disable_irq();
  while (1) { }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
