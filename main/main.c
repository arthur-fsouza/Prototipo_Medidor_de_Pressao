#include <stdio.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"

#include "esp_lvgl_port.h"
#include "lvgl.h"

#define I2C_BUS_PORT            0

#define PIN_SDA                 5
#define PIN_SCL                 4

#define SMP3011_ADDR		0x78

// The pixel number in horizontal and vertical
#define LCD_H_RES              128
#define LCD_V_RES              64

static const char* TAG = "projeto";

void displayInit(i2c_master_bus_handle_t i2c_bus, i2c_master_bus_config_t bus_config);
void sensorInit(i2c_master_bus_handle_t i2c_bus, i2c_master_bus_config_t bus_config,
		i2c_master_dev_handle_t* dev_handle);

esp_err_t ler_sensor(i2c_master_dev_handle_t dev_handle,
		     uint32_t* pressao, uint16_t* temp);

float converter_pressao(uint32_t raw);
float converter_temp(uint16_t raw);

void app_main() {
	//------------------------------------------------
	// I2C scan
	//------------------------------------------------
	ESP_LOGI(TAG, "Inicializar bus I2C");    
	i2c_master_bus_handle_t i2c_bus = NULL;    
	i2c_master_bus_config_t bus_config = {
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.i2c_port = I2C_BUS_PORT,
		.sda_io_num = PIN_SDA,
		.scl_io_num = PIN_SCL,
		.flags.enable_internal_pullup = true,
	};
	ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &i2c_bus));

	printf("Escaneando por dispositivos I2C...\n");
	for (int i = 1; i < 127; i++) {
		esp_err_t err = i2c_master_probe(i2c_bus, i, -1);
		if (err == ESP_OK)
			    printf("Dispositivo encontrado em 0x%02x\n", i);
	}

	//------------------------------------------------
	// LVGL
	//------------------------------------------------
	displayInit(i2c_bus, bus_config);

	lv_obj_t* scr = lv_disp_get_scr_act(NULL);
	lv_obj_t* label = lv_label_create(scr);

	lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL_CIRCULAR); // Circular scroll
	lv_obj_set_width(label, LCD_H_RES);
	lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 0);    

	char label_buf[50];
	lv_label_set_text(label, label_buf);

	//------------------------------------------------
	// Sensor
	//------------------------------------------------
	i2c_master_dev_handle_t sensor_handle;
	sensorInit(i2c_bus, bus_config, &sensor_handle);

	uint32_t leitura_pressao = 0;
	uint16_t leitura_temp = 0;

	//------------------------------------------------
	// Loop
	//------------------------------------------------
	while (1) {
		ler_sensor(sensor_handle, &leitura_pressao, &leitura_temp);

		sprintf(label_buf, "Pressao:\n%.2f psi\nTemp:\n%.2f C",
			converter_pressao(leitura_pressao), converter_temp(leitura_temp));
		lv_label_set_text(label, label_buf);

		vTaskDelay(pdMS_TO_TICKS(100));
	}
}

void displayInit(i2c_master_bus_handle_t i2c_bus, i2c_master_bus_config_t bus_config) {
	//------------------------------------------------
	// SSD1306 Initialization
	//------------------------------------------------
	ESP_LOGI(TAG, "Instalando IO do painél");
	esp_lcd_panel_io_handle_t io_handle = NULL;
	esp_lcd_panel_io_i2c_config_t io_config = {
		.dev_addr            = 0x3C,
		.scl_speed_hz        = 400000,
		.control_phase_bytes = 1,   // According to SSD1306 datasheet
		.lcd_cmd_bits        = 8,   // According to SSD1306 datasheet
		.lcd_param_bits      = 8,   // According to SSD1306 datasheet
		.dc_bit_offset       = 6,   // According to SSD1306 datasheet
	};
	ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(i2c_bus, &io_config, &io_handle));

	ESP_LOGI(TAG, "Instalando driver de painél SSD1306");
	esp_lcd_panel_handle_t panel_handle = NULL;
	esp_lcd_panel_dev_config_t panel_config = {
		.bits_per_pixel = 1,
		.reset_gpio_num = -1,
	};
	esp_lcd_panel_ssd1306_config_t ssd1306_config = {
		.height = LCD_V_RES,
	};
	panel_config.vendor_config = &ssd1306_config;
	ESP_ERROR_CHECK(esp_lcd_new_panel_ssd1306(io_handle, &panel_config, &panel_handle));
	ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
	ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
	ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));
	//------------------------------------------------


	//------------------------------------------------
	// LVGL Initialization
	//------------------------------------------------
	ESP_LOGI(TAG, "Inicializando LVGL");
	const lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
	lvgl_port_init(&lvgl_cfg);

	const lvgl_port_display_cfg_t disp_cfg = {
		.io_handle = io_handle,
		.panel_handle = panel_handle,
		.buffer_size = LCD_H_RES * LCD_V_RES,
		.double_buffer = true,
		.hres = LCD_H_RES,
		.vres = LCD_V_RES,
		.monochrome = true,
		.rotation = {
			.swap_xy = false,
			.mirror_x = false,
			.mirror_y = false,
		}
	};
	lv_disp_t *disp = lvgl_port_add_disp(&disp_cfg);

	/* Rotation of the screen */
	lv_disp_set_rotation(disp, LV_DISP_ROT_NONE);
	//------------------------------------------------
}

void sensorInit(i2c_master_bus_handle_t i2c_bus, i2c_master_bus_config_t bus_config,
		i2c_master_dev_handle_t* dev_handle) {
	//------------------------------------------------
	// Device
	//------------------------------------------------
	i2c_device_config_t dev_config = {
		.dev_addr_length = I2C_ADDR_BIT_LEN_7,
		.device_address = SMP3011_ADDR,
		.scl_speed_hz = 400
	};

	ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c_bus, &dev_config, dev_handle));
	ESP_LOGI(TAG, "Sensor de pressão adicionado com sucesso!");
}

esp_err_t ler_sensor(i2c_master_dev_handle_t dev_handle,
		     uint32_t* pressao, uint16_t* temp) {
	// Pego do datasheet:
	// https://pt.scribd.com/document/627622073/SMP3011%E5%9E%8BI2C-%E9%80%9A%E8%AE%AF%E5%8D%8F%E8%AE%AE%E6%8C%87%E4%BB%A4%E8%AF%B4%E6%98%8E-V2-English

	// Passo 1: Mandar bytes específicos ao sensor
	const uint8_t cmd = 0xAC;
	ESP_ERROR_CHECK(
		i2c_master_transmit(dev_handle, &cmd, 1, -1)
	);

	// Passo 2: Fazer polling e receber dados
	uint8_t dados[6];
	do {
		ESP_ERROR_CHECK(
			i2c_master_receive(dev_handle, dados, sizeof(dados), -1)
		);

		vTaskDelay(pdMS_TO_TICKS(2));
	} while (dados[0] & (1 << 5));	// O 5° bit do 1° byte nos diz se a leitura está pronta

	printf("%02X %02X %02X %02X %02X %02X\n",
	       dados[0], dados[1], dados[2], dados[3], dados[4], dados[5]);

	*pressao = ((uint32_t)dados[1] << 16) | ((uint32_t)dados[2] << 8) | dados[3];
	*temp = ((uint16_t)dados[4] << 8) | dados[5];

	return ESP_OK;
}

// psi
float converter_pressao(uint32_t raw) {
	/*
	 * O datasheet especifica que o sensor é calibrado de 15% a 85%,
	 * porém o nosso está dando valores por volta de 14%.
	 * Por conta disso, valores abaixo de 15% serão lidos apenas como 0.
	 */

	float pct = (float)raw / 16777216.0f;

	float psi = ((pct - .15f) / .7f) * 500.0f * 0.29007548f;
	return psi < 0 ? 0 : psi;
}

// °C
float converter_temp(uint16_t raw) {
	float pct = (float)raw / 65536.0f;
	return 190.0f * pct - 40.0f;			// Calibrado de -40°C - 150°C
}

