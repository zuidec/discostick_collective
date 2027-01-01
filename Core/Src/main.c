/* USER CODE BEGIN Header */
/**
 ******************************************************************************
 * @file           : main.c
 * @brief          : Main program body
 ******************************************************************************
 * @attention
 *
 * Copyright (c) 2025 STMicroelectronics.
 * All rights reserved.
 *
 * This software is licensed under terms that can be found in the LICENSE file
 * in the root directory of this software component.
 * If no LICENSE file comes with this software, it is provided AS-IS.
 *
 ******************************************************************************
 */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "adc.h"
#include "crc.h"
#include "dma.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "usb_device.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

// #include "fault_log.h"
#include "axis_control.h"
#include "axis_device.h"
#include "board.h"
#include "bus.h"
#include "com_packet.h"
#include "com_port.h"
#include "lfs_conf.h"
#include "logger.h"
#include "spi_bus.h"
#include "stepper.h"
#include "uart.h"

#define LOG_PREFIX "[thrust]"
#define CONFIG_FILENAME "thrust_config"
#define AXIS_NAME "thrust"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
union collective_data_t {
    collective_report_t report;
    uint16_t raw[3];
} collective_data;

const uint8_t dev_com_addr = COM_ADDR_COLL;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
volatile uint16_t adc_buffer[NUM_ADC_CHANNEL] = {0};
volatile bool IRQ_Calibrate_Flag;
volatile bool IRQ_UART_Flag;
volatile uint32_t cdr_debounce_timer = 0;

stepper_handle_t thrust_motor;
bus_t f_handle;
spi_bus_ctx_t spi_ctx = {&hspi1, (void*)FLASH_CS_GPIO_Port, (uint16_t)FLASH_CS_Pin, 500};
static uart_handle_t uart_4, uart_3, uart_2;
uart_handle_t *uart_cyclic, *uart_log, *uart_console = (uart_handle_t*)NULL;
com_port_t cyclic_port, console_port;

// Callback declarations
static com_response_t command_cb(com_packet_t* command, com_packet_t* reply);
static com_port_t* port_addr_cb(com_addr_t addr);
const com_port_cfg_t cp_config = {
    .addr = dev_com_addr,
    .get_addr_port = port_addr_cb,
    .command_cb = command_cb,
    .receive_cb = NULL};

axis_device_t thrust = {
    .axis = axis_thrust,
    .adc_raw = adc_buffer,
    .calibration = {0},
    .config_filename = CONFIG_FILENAME,
    .filter = {0},
    .motor = &thrust_motor,
    .name = AXIS_NAME };
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* htim);
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin);

uint32_t crc_cb(uint32_t* buffer, uint32_t size);

void init_gpio_state(void);
void init_steppers(void);
void init_filesystem(void);
void init_com_packets(void);
void init_collective_input(void);

void update_collective_input(void);
void update_stepper(void);

void send_report(com_addr_t);

void calibration_routine(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
 * @brief  The application entry point.
 * @retval int
 */
int main(void) {

    /* USER CODE BEGIN 1 */

    /* USER CODE END 1 */

    /* MCU Configuration--------------------------------------------------------*/

    /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
    HAL_Init();

    /* USER CODE BEGIN Init */

    /* USER CODE END Init */

    /* Configure the system clock */
    SystemClock_Config();

    /* USER CODE BEGIN SysInit */

    /* USER CODE END SysInit */

    /* Initialize all configured peripherals */
    MX_GPIO_Init();
    MX_DMA_Init();
    MX_ADC1_Init();
    MX_SPI1_Init();
    MX_TIM4_Init();
    MX_USART3_UART_Init();
    MX_CRC_Init();
    MX_UART4_Init();
    MX_TIM8_Init();
    MX_UART5_Init();
    MX_USART2_UART_Init();
    MX_USB_DEVICE_Init();
    MX_TIM1_Init();
    MX_TIM11_Init();
    /* USER CODE BEGIN 2 */
    print_boot_msg();
    log_info("%sHAL initialization complete", LOG_PREFIX);
    uart_cyclic = &uart_4;
    uart_log = &uart_3;
    uart_console = &uart_2;

    init_gpio_state();
    if(UART_OK != uart_init(uart_console, &huart2)) {
        uart_deinit(uart_console);
        if(UART_OK != uart_init(uart_console, &huart2)) {
            uart_deinit(uart_console);
            uart_log = NULL;
            log_error("%sFailed to initialize console UART", LOG_PREFIX);
            panic(LED_4_GPIO_Port,LED_4_Pin);
        }
    }
    if(UART_OK != uart_init(uart_log, &huart3)) {
        uart_deinit(uart_log);
        if(UART_OK != uart_init(uart_log, &huart3)) {
            uart_deinit(uart_log);
            uart_log = NULL;
            log_error("%sFailed to initialize log UART", LOG_PREFIX);
            panic(LED_4_GPIO_Port,LED_4_Pin);
        }
    }
    if(UART_OK != uart_init(uart_cyclic, &huart4)) {
        uart_deinit(uart_cyclic);
        if(UART_OK != uart_init(uart_cyclic, &huart4)) {
            log_error("%sFailed to initialize cyclic UART", LOG_PREFIX);
            panic(LED_4_GPIO_Port,LED_4_Pin);
        }
    }

    HAL_ADC_Start_DMA(&hadc1, (uint32_t*)adc_buffer, NUM_ADC_CHANNEL);
    __HAL_DMA_DISABLE_IT(hadc1.DMA_Handle, DMA_IT_TC | DMA_IT_HT);
    HAL_TIM_Base_Start(&htim8);
    HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_1);

    init_steppers();
    init_filesystem();
    // fault_log_init();
    init_collective_input();
    init_com_packets();

    com_port_init(&console_port, uart_console, &cp_config);
    com_port_init(&cyclic_port, uart_cyclic, &cp_config);

    log_info("%sAll initialization complete, jumping to main program loop", LOG_PREFIX);
    HAL_TIM_Base_Start_IT(&htim11);
    /* USER CODE END 2 */

    /* Infinite loop */
    /* USER CODE BEGIN WHILE */

    while(1) {
        if(IRQ_Calibrate_Flag) {
            calibration_routine();
        }

        com_port_update(&cyclic_port);
        com_port_update(&console_port);
        uart_update(uart_log);
        update_stepper();

        if(IRQ_UART_Flag) {
            update_collective_input();
            send_report(COM_ADDR_CYCLIC);
            send_report(COM_ADDR_CTRL);
            IRQ_UART_Flag = false;
            HAL_TIM_Base_Start_IT(&htim11);
        }
        /* USER CODE END WHILE */

        /* USER CODE BEGIN 3 */
    }
    /* USER CODE END 3 */
}

/**
 * @brief System Clock Configuration
 * @retval None
 */
void SystemClock_Config(void) {
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    /** Configure the main internal regulator output voltage
     */
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    /** Initializes the RCC Oscillators according to the specified parameters
     * in the RCC_OscInitTypeDef structure.
     */
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    RCC_OscInitStruct.HSEState = RCC_HSE_ON;
    RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    RCC_OscInitStruct.PLL.PLLM = 4;
    RCC_OscInitStruct.PLL.PLLN = 168;
    RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ = 7;
    if(HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) {
        Error_Handler();
    }

    /** Initializes the CPU, AHB and APB buses clocks
     */
    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

    if(HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK) {
        Error_Handler();
    }
}

/* USER CODE BEGIN 4 */

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin) {
    switch(GPIO_Pin) {
        case SW_CAL_Pin:
            IRQ_Calibrate_Flag = true;
            break;
        case COLL_CDR_Pin:
            /*   	if(HAL_GetTick()-cdr_debounce_timer >= 250)	{
                   cdr_debounce_timer = HAL_GetTick();
                   if(MAG_REL_PRESSED(collective_data.report.buttons))  {
                           stepper_disable(&thrust_motor);
                   }
                   else    {
                           stepper_enable(&thrust_motor);
                   }
                   }
                   */
            break;
        default:
            break;
    }
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* htim) {
    switch((uint32_t)htim->Instance) {
        case TIM11_BASE:
            IRQ_UART_Flag = true;
            break;
        default:
            break;
    }
}


uint32_t crc_cb(uint32_t* buffer, uint32_t size) {
    return HAL_CRC_Calculate(&hcrc, buffer, size);
}

void init_com_packets(void) {
    if(false == com_packet_init(COM_ADDR_COLL, crc_cb, HAL_GetTick)) {
        log_error("%sFailed to initialize com packet interface", LOG_PREFIX);
    }
}

void init_filesystem(void) {
    HAL_Delay(10); // Give flash module some time to come up
    spi_bus_init(&f_handle, &spi_ctx);
    int32_t result = init_flashfs(&f_handle);
    if(result == W25Q_ERR_BADID) {
        log_error("%sWrong flash chip or config. Cannot continue, halting execution.", LOG_PREFIX);
        HARDFAULT_HANDLING_ASM();
    }
    else if(result == W25Q_ERR_TIMEOUT) {
        log_error("%sTimed out during flash init. Cannot continue, halting execution.", LOG_PREFIX);
        HARDFAULT_HANDLING_ASM();
    }
    else if(result < 0) {
        log_error("%sFailed to initialize filesystem. It may need to be reformatted.\nReformat now? [y/n]:", LOG_PREFIX);
        uint8_t response[1] = {0};
        HAL_UART_AbortReceive(&huart3);
        HAL_UART_Receive(&huart3, response, 1, 10000);
        if(response[0] == 'y' || response[0] == 'Y') {
            log_warning("%sReformatting filesystem...", LOG_PREFIX);
            format_flashfs(&f_handle);
            if(init_flashfs(&f_handle) < 0) {
                log_error("%sFailed to initialize filesystem after reformatting. Cannot continue, halting execution.", LOG_PREFIX);
                HARDFAULT_HANDLING_ASM();
            }
        }
        else {
            log_warning("%sNot reformatting. Attempting to restart filesystem again...", LOG_PREFIX);
            if(init_flashfs(&f_handle) < 0) {
                log_error("%sFailed to initialize filesystem on second attempt. Cannot continue, halting execution.", LOG_PREFIX);
                HARDFAULT_HANDLING_ASM();
            }
        }
    }
    log_info("%sFilesystem initialized", LOG_PREFIX);
}

void init_gpio_state(void) {
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(UART2_EN_GPIO_Port, UART2_EN_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(UART4_EN_GPIO_Port, UART4_EN_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_3_GPIO_Port, LED_3_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_4_GPIO_Port, LED_4_Pin, GPIO_PIN_SET);
}

void init_steppers(void) {

    thrust_motor.en_gpio_port = COLL_STEP_EN_GPIO_Port;
    thrust_motor.en_gpio_pin = COLL_STEP_EN_Pin;
    thrust_motor.dir_gpio_port = COLL_STEP_DIR_GPIO_Port;
    thrust_motor.dir_gpio_pin = COLL_STEP_DIR_Pin;
    thrust_motor.pul_gpio_port = COLL_STEP_PUL_GPIO_Port;
    thrust_motor.pul_gpio_pin = COLL_STEP_PUL_Pin;
    thrust_motor.mode = MICROSTEP_16;
    thrust_motor.timer = &htim8;
    thrust_motor.master_enable = true;

    stepper_enable(&thrust_motor);
}

void init_collective_input(void) {
    collective_data.report.thrust = 0;
    collective_data.report.buttons = 0;

    if(false == axis_calibration_load(&thrust)) {
        log_warning("%sProblem with config load, check logs", LOG_PREFIX);
    }
}

void update_collective_input(void) {
    collective_data.report.thrust = axis_device_update(&thrust);
    collective_data.report.buttons = 0;
    // Used GPIOs are sequential, this bitshifts the used pins from each port
    // into a single variable, 25 bits in total resulting in the following:
    // 31   27   23   19   15   11   7    3  0
    // xxxx xxxB BBBB BCCC CEEE EEEE DDDD DDDD
    collective_data.report.buttons = ((uint32_t)(GPIOB->IDR & GPIOB_BITMASK) << GPIOB_OFFSET) | ((uint32_t)(GPIOC->IDR & GPIOC_BITMASK) << GPIOC_OFFSET) | ((uint32_t)(GPIOD->IDR & GPIOD_BITMASK) >> GPIOD_OFFSET) | ((uint32_t)(GPIOE->IDR & GPIOE_BITMASK) >> GPIOE_OFFSET);
    collective_data.report.buttons = (collective_data.report.buttons ^ THRUST_BUTTON_MASK);
}

static com_port_t* port_addr_cb(com_addr_t addr) {
    com_port_t* ret = NULL;
    switch(addr) {
        case COM_ADDR_CYCLIC:
        case COM_ADDR_PEDAL:
            ret = &cyclic_port;
            break;
        case COM_ADDR_CTRL:
            ret = &console_port;
            break;
        default:
            break;
    }
    return ret;
}

static com_response_t command_cb(com_packet_t* command, com_packet_t* reply) {
    com_response_t response = COM_RESP_NACK;
    switch(com_packet_get_cmd(command)) {
        case CMD_GET_DEVS:
        case CMD_CDR_EN:
        case CMD_CDR_DS:
            response = COM_RESP_NACK;
            break;
        default:
            response = axis_device_command(&thrust, command, reply);
            break;
    }
    return response;
}

void update_stepper(void) {
    if(MAG_REL_PRESSED(collective_data.report.buttons)) {
        stepper_disable(&thrust_motor);
    }
    else {
        stepper_enable(&thrust_motor);
    }
}

void send_report(com_addr_t addr) {
    com_packet_t temp_packet;
    com_packet_create(&temp_packet, addr, (uint8_t*)&collective_data.raw, sizeof(collective_data.raw));
    com_port_send(cp_config.get_addr_port(addr), &temp_packet);
}

static void wait_for_ok(uint32_t blink_ms)  {
    uint32_t time = HAL_GetTick();
    while(HAL_GetTick() - time < 250) {
        if(GPIO_PIN_RESET == HAL_GPIO_ReadPin(SW_OK_GPIO_Port, SW_OK_Pin)) {
            time = HAL_GetTick();
        }
    }
    while(HAL_GPIO_ReadPin(SW_OK_GPIO_Port, SW_OK_Pin)) {
        if(HAL_GetTick() - time > blink_ms) {
            HAL_GPIO_TogglePin(LED_4_GPIO_Port, LED_4_Pin);
            time = HAL_GetTick();
        }
    }
    HAL_GPIO_WritePin(LED_4_GPIO_Port, LED_4_Pin, GPIO_PIN_SET);
}

static void blink_leds(uint8_t blink_count)    {

    HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_3_GPIO_Port, LED_3_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_4_GPIO_Port, LED_4_Pin, GPIO_PIN_RESET);

    uint32_t time = HAL_GetTick();
    uint32_t blinks = 0;
    while(blinks <blink_count*2) {
        if(HAL_GetTick() - time >= 100)  {
            HAL_GPIO_TogglePin(LED_1_GPIO_Port, LED_1_Pin);
            HAL_GPIO_TogglePin(LED_2_GPIO_Port, LED_2_Pin);
            HAL_GPIO_TogglePin(LED_3_GPIO_Port, LED_3_Pin);
            HAL_GPIO_TogglePin(LED_4_GPIO_Port, LED_4_Pin);
            time = HAL_GetTick();
            blinks++;
        }
    }

    HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_3_GPIO_Port, LED_3_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_4_GPIO_Port, LED_4_Pin, GPIO_PIN_SET);
}

void calibration_routine(void) {
    log_info("%sAxis calibration routine initiated. Beginning thrust calibration...", LOG_PREFIX);
    if(false == axis_device_calibration(&thrust, wait_for_ok))  {
        log_warning("%sCalibration failed!", LOG_PREFIX);

    }
    else    {
        log_info("%sCalibration routine complete!", LOG_PREFIX);
    }
    blink_leds(3);
    IRQ_Calibrate_Flag = false;
}

#define PUTCHAR_PROTOTYPE int __io_putchar(int ch)

PUTCHAR_PROTOTYPE {
    /* Place your implementation of fputc here */
    /* e.g. write a character to the USART1 and Loop until the end of transmission */
    HAL_UART_Transmit(&huart3, (uint8_t*)&ch, 1, 0xFF);

    return ch;
}

int _write(int fd, char* ptr, int len) {

    if(uart_log != NULL) {
        uart_write(uart_log, (uint8_t*)ptr, len);
    }
    else {
        HAL_UART_Transmit(&huart3, (uint8_t*)ptr, len, HAL_MAX_DELAY);
    }
    return len;
}

#ifdef USE_HAL_ERRORHANDLER
/* USER CODE END 4 */

/**
 * @brief  This function is executed in case of error occurrence.
 * @retval None
 */
void Error_Handler(void) {
    /* USER CODE BEGIN Error_Handler_Debug */
    /* User can add his own implementation to report the HAL error return state */
    __disable_irq();
    while(1) {
    }
#endif
    /* USER CODE END Error_Handler_Debug */

#ifdef USE_FULL_ASSERT
    /**
     * @brief  Reports the name of the source file and the source line number
     *         where the assert_param error has occurred.
     * @param  file: pointer to the source file name
     * @param  line: assert_param error line source number
     * @retval None
     */
    void assert_failed(uint8_t* file, uint32_t line) {
        /* USER CODE BEGIN 6 */
        /* User can add his own implementation to report the file name and line number,
           example: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
        /* USER CODE END 6 */
    }
#endif /* USE_FULL_ASSERT */
