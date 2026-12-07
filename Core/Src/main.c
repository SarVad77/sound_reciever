/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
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

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "fpv_protocol.h"
#include "e32_lora.h"
#include "ssd1306_min.h"
#include "ssd1306.h"
#include "fonts.h"
#include "e32_config.h"
#include "delayer.h"
#include "button2.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef struct
{
    uint8_t detector_id;
    uint8_t threat;
    uint16_t rms;
    uint16_t fpv_score;
    uint8_t fpv_ratio;
    uint16_t noise_floor;
    uint32_t last_seen;
    uint8_t active;
} detector_entry_t;

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define DETECTOR_TABLE_SIZE 6

// Thresholds for detectors activity
#define DETECTOR_STANDBY_TIME 20
#define DETECTOR_OFFLINE_TIME 60

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_USART1_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
detector_entry_t detectors[DETECTOR_TABLE_SIZE];

static delay_t delay;      // Delayer, soon to be used
static button_t button;    // Button structure
static uint8_t bstate = 0; // State of button

static bool draw_full = false;   // Service mode
static uint8_t muted = 0;        // No alert

__weak void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  /* Prevent unused argument(s) compilation warning */
  UNUSED(GPIO_Pin);
  /* NOTE: This function Should not be modified, when the callback is needed,
           the HAL_GPIO_EXTI_Callback could be implemented in the user file
   */
  if (GPIO_Pin != button.h_button_pin)
	  return;

  uint8_t pressed = button_pressed(&button); // 0 - unpressed, 1 - pressed
  button_irq_handler(&button, pressed);
}

static uint8_t read_receiver_dip(void)
{
    uint8_t v = 0;

    if (HAL_GPIO_ReadPin(ADDR0_RX_GPIO_Port, ADDR0_RX_Pin) == GPIO_PIN_SET) v |= 1 << 0;
    if (HAL_GPIO_ReadPin(ADDR1_RX_GPIO_Port, ADDR1_RX_Pin) == GPIO_PIN_SET) v |= 1 << 1;
    if (HAL_GPIO_ReadPin(ADDR2_RX_GPIO_Port, ADDR2_RX_Pin) == GPIO_PIN_SET) v |= 1 << 2;

    return v & 0x07;
}


static void buzzer_on(void)
{
	if (!(muted & 1))
		HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_SET);
	if (!(muted & 2))
		HAL_GPIO_WritePin(LAKUCHKA_GPIO_Port, LAKUCHKA_Pin, GPIO_PIN_SET);

}

static void buzzer_off(void)
{
    HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LAKUCHKA_GPIO_Port, LAKUCHKA_Pin, GPIO_PIN_RESET);
}


static void detector_table_update(fpv_packet_t *p)
{
    int free_index = -1;
    int oldest_index = 0;

    for (int i = 0; i < DETECTOR_TABLE_SIZE; i++)
    {
        if (detectors[i].active && detectors[i].detector_id == p->detector_id)
        {
            detectors[i].threat = p->threat;
            detectors[i].rms = p->rms;
            detectors[i].fpv_score = p->fpv_score;
            detectors[i].fpv_ratio = p->fpv_ratio;
            detectors[i].noise_floor = p->noise_floor;
            detectors[i].last_seen = HAL_GetTick();
            return;
        }

        if (!detectors[i].active && free_index < 0)
            free_index = i;

        if (detectors[i].last_seen < detectors[oldest_index].last_seen)
            oldest_index = i;
    }

    int idx = free_index >= 0 ? free_index : oldest_index;

    detectors[idx].active = 1;
    detectors[idx].detector_id = p->detector_id;
    detectors[idx].threat = p->threat;
    detectors[idx].rms = p->rms;
    detectors[idx].fpv_score = p->fpv_score;
    detectors[idx].fpv_ratio = p->fpv_ratio;
    detectors[idx].noise_floor = p->noise_floor;
    detectors[idx].last_seen = HAL_GetTick();
}

static void draw_detector_full(fpv_packet_t *p)
{
	uint8_t y = 0;
	ssd1306_clear();

	char msg[40];

	sprintf(msg,"Sco: %d (%d)", p->fpv_score, p->fpv_ratio);
	ssd1306_print(0,y,msg);

	sprintf(msg,"NFL: %d", p->noise_floor);
	ssd1306_print(0,10,msg);

	sprintf(msg,"RMS: %d", p->rms);
	ssd1306_print(0,20,msg);

	sprintf(msg,"Pea: %d", p->peak);
	ssd1306_print(0,30,msg);

	sprintf(msg,"Seq: %d", p->seq);
		ssd1306_print(0,40,msg);

	if (p->threat)
	{
		sprintf(msg,"Alert !!!");
		ssd1306_print(0,50,msg);
	}

	sprintf(msg,"TX:%d",p->detector_id);
	ssd1306_print(89,50,msg);

	sprintf(msg," ");
	switch (muted)
	{
	  case 1: {sprintf(msg,"B"); break;}
	  case 2: {sprintf(msg,"L"); break;}
	  case 3: {sprintf(msg,"A"); break;}
	}

	if (msg[0]!=' ')
		ssd1306_print_inverted(120,0,msg);
	else
		ssd1306_print(120,0,msg);

	ssd1306_update();
}

static void draw_detector_table(uint8_t my_id)
{
	char msg[40];
	char msg_litera[2];

	sprintf(msg_litera," ");
	switch (muted)
	{
		  case 1: {sprintf(msg_litera,"B"); break;}
		  case 2: {sprintf(msg_litera,"L"); break;}
		  case 3: {sprintf(msg_litera,"A"); break;}
	}


    ssd1306_clear();
    sprintf(msg,"RX:%d",my_id);
	ssd1306_print(0, 0, msg);
    //ssd1306_print(0, 0, "RX:");
    //ssd1306_print_num(20, 0, "", my_id);

	if (msg_litera[0]!=' ')
		ssd1306_print_inverted(35, 0, msg_litera);
	else
		ssd1306_print(35, 0, msg_litera);

    ssd1306_print(49, 0, "SCORE");
    ssd1306_print(96, 0, "AGE");

    sprintf(msg,"%s",msg_litera);

	ssd1306_update();


    for (int i = 0; i < DETECTOR_TABLE_SIZE; i++)
    {
        uint8_t y = 10 + i * 9;

        if (!detectors[i].active)
        {
        	ssd1306_print(0, y, "--");
            continue;
        }

        uint32_t age = (HAL_GetTick() - detectors[i].last_seen) / 1000;

        ssd1306_print_num(0, y, "", detectors[i].detector_id);

        char msg[5];


        if (detectors[i].threat)
            sprintf(msg,"ALR");
        else
        	sprintf(msg,"OK ");


        if (age > DETECTOR_STANDBY_TIME)
        	sprintf(msg,"OFF");

        if (age > DETECTOR_OFFLINE_TIME)
        	detectors[i].active = 0;

        ssd1306_print(22, y, msg);


        ssd1306_print_num(49, y, "", detectors[i].fpv_score);
        ssd1306_print_num(96, y, "", age);
    }

    ssd1306_update();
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

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */

    e32_t lora =
    {
        .huart = &huart1,
        .m0_port = LoRa_M0_GPIO_Port,
        .m0_pin = LoRa_M0_Pin,
        .m1_port = LoRa_M1_GPIO_Port,
        .m1_pin = LoRa_M1_Pin,
        .aux_port = LoRa_AUX_GPIO_Port,
        .aux_pin = LoRa_AUX_Pin
    };

    //e32_wait_aux(&lora);

    uint8_t my_id = read_receiver_dip();

	e32_write_config_fixed(&lora, my_id, 0x17);

    ssd1306_init(&hi2c1);

    ssd1306_clear();
    ssd1306_set_current_font(SSD1306_MEDIUM_FONT,1);
    ssd1306_print(0, 0, "FPV RX");
    ssd1306_print(0,19, "READY !!!");

    ssd1306_update();
    HAL_Delay(500);

    ssd1306_set_current_font(SSD1306_DEFAULT_FONT,0);



    uint32_t last_alarm_time = 0;
    uint32_t last_oled_update = 0;

    fpv_packet_t last_packet = {0};

    init_button(&button);

    button.h_button_port = GPIOB;
    button.h_button_pin = GPIO_PIN_13;

    button.s_max_pressed_count = 4;

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
        fpv_packet_t packet;

        if (e32_receive(&lora, (uint8_t *)&packet, FPV_PACKET_SIZE, 100) == HAL_OK)
        {
            if (fpv_packet_check(&packet))
            {
                if (packet.receiver_id == my_id)
                {
                	last_packet = packet;

                	detector_table_update(&packet);

                	if (!draw_full)
                		draw_detector_table(my_id);
                	else
                		draw_detector_full(&packet);

                    if (packet.threat)
                    {
                        buzzer_on();
                        last_alarm_time = HAL_GetTick();
                    }

                    //alarm_update(packet.seq, packet.threat);

                }


            }
        }

        if (HAL_GetTick() - last_alarm_time > 1500)
            buzzer_off();

        if (HAL_GetTick() - last_oled_update > 1000)
        {
        	if (!draw_full)
                draw_detector_table(my_id);
        	else
        		draw_detector_full(&last_packet);

            last_oled_update = HAL_GetTick();
        }

        button_query(&button);
        bstate = button_result(&button);

        if (bstate)
        {
            if (bstate == RB_HOLD )
            {
                reset_delay(&delay);
                muted = 0;
                draw_full = false;
            }
            else
            {
            	if (bstate<=3)
            	{
            	   muted = bstate; // Set mute mode
            	}
            	else
            	{
            		draw_full = !draw_full; // Switch draw mode
            	}
            }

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
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 25;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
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
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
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
  hi2c1.Init.ClockSpeed = 400000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 240;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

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
  huart1.Init.BaudRate = 9600;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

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
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LoRa_M0_Pin|LoRa_M1_Pin|BUZZER_Pin|LAKUCHKA_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : ADDR0_RX_Pin ADDR1_RX_Pin ADDR2_RX_Pin */
  GPIO_InitStruct.Pin = ADDR0_RX_Pin|ADDR1_RX_Pin|ADDR2_RX_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : LoRa_M0_Pin LoRa_M1_Pin BUZZER_Pin LAKUCHKA_Pin */
  GPIO_InitStruct.Pin = LoRa_M0_Pin|LoRa_M1_Pin|BUZZER_Pin|LAKUCHKA_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : LoRa_AUX_Pin */
  GPIO_InitStruct.Pin = LoRa_AUX_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(LoRa_AUX_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : KNOBKA_Int_Pin */
  GPIO_InitStruct.Pin = KNOBKA_Int_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(KNOBKA_Int_GPIO_Port, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI15_10_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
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
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
