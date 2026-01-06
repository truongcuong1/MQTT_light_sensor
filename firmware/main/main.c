#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_mac.h"
#include "mqtt_client.h"

// MODULES
#include "bh1750.h"
#include "wifi_config.h" 

static const char *TAG = "MAIN_APP";

// --- CẤU HÌNH PHẦN CỨNG ---
#define I2C_MASTER_NUM      I2C_NUM_0
#define I2C_MASTER_SDA_IO   21
#define I2C_MASTER_SCL_IO   22
#define I2C_MASTER_FREQ_HZ  100000

#define LED_GPIO            GPIO_NUM_2
#define FUNC_BUTTON_GPIO    GPIO_NUM_32
#define BUTTON_ACTIVE_LEVEL 0 

#define MQTT_TOPIC "home/sensor/lux"

esp_mqtt_client_handle_t mqtt_client = NULL;

// --- I2C INIT ---
static void i2c_master_init(void){
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ_HZ
    };
    i2c_param_config(I2C_MASTER_NUM, &conf);
    i2c_driver_install(I2C_MASTER_NUM, conf.mode, 0, 0, 0);
}

// --- MQTT EVENT HANDLER ---
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI("MQTT", "✅ KẾT NỐI BROKER THÀNH CÔNG!");
        // Nháy đèn 3 lần
        for(int i=0; i<3; i++) {
            gpio_set_level(LED_GPIO, 1); vTaskDelay(100/portTICK_PERIOD_MS);
            gpio_set_level(LED_GPIO, 0); vTaskDelay(100/portTICK_PERIOD_MS);
        }
        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW("MQTT", "⚠️ Mất kết nối Broker!");
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE("MQTT", "❌ Lỗi MQTT: %d", event->error_handle->error_type);
        break;
    default:
        break;
    }
}

// --- START MQTT (SOFT CONFIG) ---
static void mqtt_app_start(void) {
    char server_ip[64] = {0};       
    char full_broker_uri[128] = {0}; 

    // 1. Đọc IP từ NVS
    if (nvs_get_server_url(server_ip, sizeof(server_ip)) != ESP_OK) {
        ESP_LOGE(TAG, "❌ LỖI: Không tìm thấy IP Server trong NVS! Hãy Reset và nhập lại.");
        return; 
    } 
    
    // 2. Tạo URL: mqtt://IP:1883
    snprintf(full_broker_uri, sizeof(full_broker_uri), "mqtt://%s:1883", server_ip);
    
    ESP_LOGI(TAG, "🔗 Kết nối tới: %s", full_broker_uri);

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = full_broker_uri, 
    };

    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(mqtt_client);
}

// --- TASK SENSOR ---
void sensor_task(void *pvParameter) {
    i2c_master_init();
    bh1750_init(I2C_MASTER_NUM);
    bh1750_start_measurement(I2C_MASTER_NUM);

    while(1) {
        float lux = 0;
        if (bh1750_read_lux(I2C_MASTER_NUM, &lux) == ESP_OK) {
            ESP_LOGI(TAG, "Lux: %.2f", lux);

            if (mqtt_client) {
                char payload[128];
                uint8_t mac[6];
                esp_read_mac(mac, ESP_MAC_WIFI_STA);
                
                snprintf(payload, sizeof(payload), 
                        "{\"device_id\":\"%02x%02x%02x%02x%02x%02x\",\"lux\":%.2f}",
                        mac[0],mac[1],mac[2],mac[3],mac[4],mac[5], lux);
                
                int msg_id = esp_mqtt_client_publish(mqtt_client, MQTT_TOPIC, payload, 0, 1, 0);
                if (msg_id != -1) {
                    // Nháy đèn nhẹ báo gửi thành công
                    gpio_set_level(LED_GPIO, 1); vTaskDelay(50/portTICK_PERIOD_MS); 
                    gpio_set_level(LED_GPIO, 0);
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5000)); 
    }
}

// --- TASK BUTTON RESET ---
void function_button_task(void *pvParameter) {
    // cấu hình chân GIPO 32
    gpio_reset_pin(FUNC_BUTTON_GPIO);
    gpio_set_direction(FUNC_BUTTON_GPIO, GPIO_MODE_INPUT);
    
    // cấu hình trở kéo (Internal Pull-ip/down)
    //Mạch bạn đã có trở ngoài, nhưng bật thêm trở trong cho chắc chắn
    if (BUTTON_ACTIVE_LEVEL == 0) gpio_set_pull_mode(FUNC_BUTTON_GPIO, GPIO_PULLUP_ONLY); 
    // Nhấn nối đât -> Kéo lên nguồn để bình thường là 1
    else gpio_set_pull_mode(FUNC_BUTTON_GPIO, GPIO_PULLDOWN_ONLY); 
    // Nhấn nối nguồn -> Kéo xuống đất để bình thường là 0

    while (1) {
        // Kiểm tra trạng thái nút nhất
        if (gpio_get_level(FUNC_BUTTON_GPIO) == BUTTON_ACTIVE_LEVEL) {
            ESP_LOGW(TAG, "Giữ 3s để Factory Reset...");
            int hold_time = 0;
            // Vòng lặp chờ giữ nút
            while (gpio_get_level(FUNC_BUTTON_GPIO) == BUTTON_ACTIVE_LEVEL) {
                vTaskDelay(pdMS_TO_TICKS(100));
                hold_time += 100;
                if (hold_time % 500 == 0) gpio_set_level(LED_GPIO, !gpio_get_level(LED_GPIO));
                // Nháy đèn chậm (chu kỳ 0.5s) để báo hiệu đang đếm giờ

                if (hold_time >= 3000) {
                    //Nếu giữ đủ 3s (3000ms) -> kích hoạt Factory Reset
                    ESP_LOGE(TAG, ">>> FACTORY RESET! <<<");
                    for(int i=0; i<10; i++){
                         gpio_set_level(LED_GPIO, 1); vTaskDelay(50/portTICK_PERIOD_MS);
                         gpio_set_level(LED_GPIO, 0); vTaskDelay(50/portTICK_PERIOD_MS);
                    }
                    nvs_flash_erase(); // Xóa sạch NVS (SSID, Pass, IP server)
                    nvs_flash_init(); // Khởi tạo lại NVS
                    esp_restart(); // Khởi động lại chip ngay lập tức
                }
            }
            // Nếu thả nút ra trước 3s thì tắt đèn (hoặc trả về trạng thái cũ)
            gpio_set_level(LED_GPIO, 0);
        }
        vTaskDelay(pdMS_TO_TICKS(100)); // Kiểm tra nút mỗi 100ms
    }
}

// --- MAIN ---
void app_main(void){
    //1. Khởi tạo bộ nhớ NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND){
        nvs_flash_erase(); nvs_flash_init();
    }
    // 2. Khởi tạo TCP/IP Stack & Event Loop
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    
    // 3. Khởi tạo led báo hiệu
    gpio_reset_pin(LED_GPIO); gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);

    // 4. Chạy Task Nút chức năng (Luôn chạy nền để sẵn sàng Reset)
    xTaskCreate(&function_button_task, "func_btn", 2048, NULL, 5, NULL);

    // KIỂM TRA & KẾT NỐI WIFI
    // 5. Lấy IP server từ bộ nhớ (Nếu đã lưu trước đó)
    if (wifi_prov_init() == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "⚠️ Chưa có cấu hình -> Bật AP Mode");
        gpio_set_level(LED_GPIO, 1);
        wifi_prov_start_ap();
    } else {
        ESP_LOGI(TAG, "✅ Đã tải cấu hình WiFi. Đang kết nối...");
        
        // MQTT chạy luôn (nó sẽ đợi có mạng)
        mqtt_app_start();
        
        xTaskCreate(&sensor_task, "sensor_task", 4096, NULL, 5, NULL);
    }
}