#include "VehicleClock.h"
#include "TelemetryLink.h"
#include "BatteryTelemetryJson.h"

#include <cstdio>
#include <cmath>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {

constexpr char TAG[] = "telemetry_link";
constexpr char kTelemetryTopic[] = "vehicle/telemetry";
constexpr char kMotorTopic[] = "vehicle/motor";
constexpr char kEventTopic[] = "vehicle/event";

// Ghi số JSON theo độ chính xác yêu cầu hoặc null khi dữ liệu thiếu.
void formatJsonNumber(char *output, size_t outputSize, double value, int decimals, bool valid)
{
    if (valid) {
        std::snprintf(output, outputSize, "%.*f", decimals, value);
    } else {
        std::snprintf(output, outputSize, "null");
    }
}

} // namespace

// Kiểm tra cấu hình, đăng ký callback và khởi động Wi-Fi bất đồng bộ.
esp_err_t TelemetryLink::initialize(const char *brokerUri)
{
    if (brokerUri == nullptr ||
        CONFIG_VEHICLE_WIFI_SSID[0] == '\0') {
        ESP_LOGE(TAG, "Set Wi-Fi SSID in menuconfig > Vehicle telemetry");
        return ESP_ERR_INVALID_ARG;
    }

    const size_t brokerUriLength = std::strlen(brokerUri);
    if (brokerUriLength >= sizeof(brokerUri_)) {
        return ESP_ERR_INVALID_ARG;
    }
    std::memcpy(brokerUri_, brokerUri, brokerUriLength + 1);

    wifi_config_t wifiConfig = {};
    const size_t ssidLength = std::strlen(CONFIG_VEHICLE_WIFI_SSID);
    const size_t passwordLength = std::strlen(CONFIG_VEHICLE_WIFI_PASSWORD);
    if (ssidLength > sizeof(wifiConfig.sta.ssid) ||
        passwordLength >= sizeof(wifiConfig.sta.password)) {
        return ESP_ERR_INVALID_ARG;
    }
    std::memcpy(wifiConfig.sta.ssid, CONFIG_VEHICLE_WIFI_SSID, ssidLength);
    std::memcpy(wifiConfig.sta.password, CONFIG_VEHICLE_WIFI_PASSWORD, passwordLength);

    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        // Do not erase application NVS automatically on initialization failure.
        ESP_LOGE(TAG, "NVS initialization failed: %s; Wi-Fi not started", esp_err_to_name(err));
        return err;
    }
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    if (esp_netif_create_default_wifi_sta() == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    wifi_init_config_t wifiInitConfig = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wifiInitConfig);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) {
        return err;
    }

    err = esp_event_handler_register(
        WIFI_EVENT,
        ESP_EVENT_ANY_ID,
        &TelemetryLink::wifiEventHandler,
        this);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_event_handler_register(
        IP_EVENT,
        IP_EVENT_STA_GOT_IP,
        &TelemetryLink::wifiEventHandler,
        this);
    if (err != ESP_OK) {
        return err;
    }

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_set_config(WIFI_IF_STA, &wifiConfig);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        return err;
    }
    ESP_LOGI(TAG, "Wi-Fi started asynchronously; %s",
             brokerUri_[0] == '\0' ? "Wi-Fi-only test (MQTT disabled)" : "MQTT starts after obtaining IP");
    return ESP_OK;
}

// Đóng gói trạng thái động cơ và gửi trực tiếp qua MQTT QoS 0.
esp_err_t TelemetryLink::publishMotorTelemetry(
    uint32_t uptimeMs, const char *phase, int raw, uint32_t throttlePercent,
    float filteredPercent, uint32_t dutyPermille, bool relayOn, const char *faultReason)
{
    const esp_mqtt_client_handle_t client = mqttClient_.load();
    if (client == nullptr || !mqttConnected_.load()) {
        return ESP_ERR_INVALID_STATE; // Skip offline samples instead of accumulating them.
    }
    // Phase is supplied by the application's fixed state names.
    if (phase == nullptr || throttlePercent > 100U || dutyPermille > 1000U) {
        return ESP_ERR_INVALID_ARG;
    }
    // Fault reasons are fixed application strings, not external input.
    if (!faultReason) faultReason = "";
    char payload[384] = {};
    const int length = std::snprintf(
        payload, sizeof(payload),
        "{\"uptime_ms\":%lu,\"phase\":\"%s\",\"raw\":%d,\"throttle_pct\":%lu,"
        "\"filtered_pct\":%.1f,\"pwm_pct\":%.1f,\"relay_cmd\":%s,\"fault_reason\":\"%s\"}",
        static_cast<unsigned long>(uptimeMs), phase, raw,
        static_cast<unsigned long>(throttlePercent),
        static_cast<double>(filteredPercent), static_cast<double>(dutyPermille / 10.0f),
        relayOn ? "true" : "false", faultReason);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(payload)) {
        return ESP_ERR_INVALID_SIZE;
    }
    // This is a live QoS 0 sample. Send it now instead of storing old samples
    // in the outbox when the producer briefly runs faster than the MQTT task.
    return esp_mqtt_client_publish(client, kMotorTopic, payload, length, 0, 0) < 0
               ? ESP_FAIL : ESP_OK;
}

// Ghép dữ liệu cảm biến, đèn và pin thành bản tin MQTT QoS 0.
esp_err_t TelemetryLink::publishTelemetry(const TelemetryRecord &record,
                                           bool mpuAvailable,
                                           bool gpsAvailable,
                                           bool powerAvailable,
                                           bool powerValid,
                                           bool eepromAvailable,
                                           const GpsDiagnostics &gpsDiagnostics,
                                           bool mpuValid,
                                           bool eepromWriteOk,
                                           const LightingTelemetry &lighting,
                                           const BatteryTelemetry &battery)
{
    const esp_mqtt_client_handle_t client = mqttClient_.load();
    if (client == nullptr || !mqttConnected_.load()) {
        return ESP_ERR_INVALID_STATE;
    }

    char payload[2048] = {};
    char lightPayload[384] = {};
    const int lightLength = std::snprintf(lightPayload, sizeof(lightPayload),
        "{\"output_valid\":%s,\"ambient_lux\":%.0f,\"duty_pct\":%lu,\"fault_blink\":%s,"
        "\"servo_ready\":%s,\"servo_tracking\":%s,\"roll_valid\":%s,\"roll_deg\":%.0f,"
        "\"servo_cmd_deg\":%.0f,\"servo_target_deg\":%.0f}",
        lighting.outputValid ? "true" : "false",
        static_cast<double>(std::isfinite(lighting.ambientLux) ? lighting.ambientLux : -1.0F),
        static_cast<unsigned long>(lighting.dutyPercent), lighting.faultBlink ? "true" : "false",
        lighting.servoReady ? "true" : "false", lighting.servoTracking ? "true" : "false",
        lighting.rollValid ? "true" : "false", static_cast<double>(lighting.rollDegrees),
        static_cast<double>(lighting.servoDegrees), static_cast<double>(lighting.servoTargetDegrees));
    if (lightLength < 0 || static_cast<size_t>(lightLength) >= sizeof(lightPayload)) return ESP_ERR_INVALID_SIZE;
    char latitude[24] = {};
    char longitude[24] = {};
    char tilt[24] = {};
    char voltage[24] = {};
    char current[24] = {};
    const bool gpsFixValid = gpsAvailable && record.gps.valid;
    const bool mpuReadingValid = mpuAvailable && mpuValid && std::isfinite(record.tiltDegrees);
    const bool powerReadingValid = powerAvailable && powerValid &&
        std::isfinite(record.busVoltageVolts) && std::isfinite(record.currentMilliamps);
    formatJsonNumber(latitude, sizeof(latitude), record.gps.latitudeDegrees, 7, gpsFixValid);
    formatJsonNumber(longitude, sizeof(longitude), record.gps.longitudeDegrees, 7, gpsFixValid);
    formatJsonNumber(tilt, sizeof(tilt), record.tiltDegrees, 0, mpuReadingValid);
    formatJsonNumber(voltage, sizeof(voltage), record.busVoltageVolts, 3, powerReadingValid);
    formatJsonNumber(current, sizeof(current), record.currentMilliamps, 1, powerReadingValid);
    char batteryPayload[256] = {};
    const int batteryLength = formatBatteryTelemetry(
        batteryPayload, sizeof(batteryPayload), battery, powerReadingValid);
    if (batteryLength < 0 || static_cast<size_t>(batteryLength) >= sizeof(batteryPayload))
        return ESP_ERR_INVALID_SIZE;
    const int payloadLength = std::snprintf(
        payload,
        sizeof(payload),
        "{\"uptime_ms\":%lu,\"mpu_available\":%s,\"mpu_valid\":%s,\"tilt_deg\":%s,"
        "\"gps_available\":%s,\"gps_valid\":%s,\"power_available\":%s,\"power_valid\":%s,"
        "\"eeprom_available\":%s,\"eeprom_write_ok\":%s,\"crash_latched\":%s,\"throttle_percent\":%lu,"
        "\"bus_voltage_v\":%s,\"current_ma\":%s,"
        "\"latitude_deg\":%s,\"longitude_deg\":%s,"
        "\"speed_mps\":%.2f,\"satellites\":%lu,"
        "\"gps_status\":\"%s\",\"gps_rx_bytes\":%lu,\"gps_nmea_ok\":%lu,"
        "\"gps_rejected\":%lu,\"gps_rx_age_ms\":%ld,\"gps_nmea_age_ms\":%ld,\"lighting\":%s,\"battery\":%s}\n",
        static_cast<unsigned long>(record.uptimeMilliseconds),
        mpuAvailable ? "true" : "false",
        mpuReadingValid ? "true" : "false",
        tilt,
        gpsAvailable ? "true" : "false",
        gpsFixValid ? "true" : "false",
        powerAvailable ? "true" : "false",
        powerReadingValid ? "true" : "false",
        eepromAvailable ? "true" : "false",
        eepromAvailable && eepromWriteOk ? "true" : "false",
        record.crashDetected ? "true" : "false",
        static_cast<unsigned long>(record.throttlePercent),
        voltage,
        current,
        latitude,
        longitude,
        static_cast<double>(record.gps.speedMetersPerSecond),
        static_cast<unsigned long>(record.gps.satellitesUsed),
        gpsStatusName(gpsDiagnostics.status),
        static_cast<unsigned long>(gpsDiagnostics.receivedBytes),
        static_cast<unsigned long>(gpsDiagnostics.validSentences),
        static_cast<unsigned long>(gpsDiagnostics.rejectedSentences),
        static_cast<long>(gpsDiagnostics.rxAgeMs),
        static_cast<long>(gpsDiagnostics.nmeaAgeMs), lightPayload, batteryPayload);
    if (payloadLength < 0 || static_cast<size_t>(payloadLength) >= sizeof(payload)) {
        return ESP_ERR_INVALID_SIZE;
    }

    // Only the newest live telemetry sample matters. Publishing QoS 0 directly
    // prevents periodic samples from filling the outbox; QoS 1 events below
    // still use the outbox so they can survive a temporary network stall.
    const int messageId = esp_mqtt_client_publish(
        client, kTelemetryTopic, payload, payloadLength, 0, 0);
    if (messageId < 0) {
        ESP_LOGW(TAG, "System telemetry publish failed: result=%d payload=%d bytes",
                 messageId, payloadLength);
        return ESP_FAIL;
    }
    return ESP_OK;
}

// Xếp cảnh báo ngã vào hàng đợi QoS 1 để gửi khi có kết nối.
esp_err_t TelemetryLink::publishCrashEvent(const GpsFix &fix)
{
    const esp_mqtt_client_handle_t client = mqttClient_.load();
    if (client == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }

    char payload[192] = {};
    char latitude[24] = {};
    char longitude[24] = {};
    formatJsonNumber(latitude, sizeof(latitude), fix.latitudeDegrees, 7, fix.valid);
    formatJsonNumber(longitude, sizeof(longitude), fix.longitudeDegrees, 7, fix.valid);
    const int payloadLength = std::snprintf(
        payload,
        sizeof(payload),
        "{\"event\":\"crash_detected\",\"gps_valid\":%s,"
        "\"latitude_deg\":%s,\"longitude_deg\":%s}",
        fix.valid ? "true" : "false",
        latitude,
        longitude);
    if (payloadLength < 0 || static_cast<size_t>(payloadLength) >= sizeof(payload)) {
        return ESP_ERR_INVALID_SIZE;
    }

    const int messageId = esp_mqtt_client_enqueue(
        client, kEventTopic, payload, payloadLength, 1, 0, false);
    return messageId < 0 ? ESP_FAIL : ESP_OK;
}

// Kết nối lại khi Wi-Fi mất mạng, rồi khởi động NTP và MQTT khi có IP.
void TelemetryLink::wifiEventHandler(
    void *argument,
    esp_event_base_t eventBase,
    int32_t eventId,
    void *eventData)
{
    auto *self = static_cast<TelemetryLink *>(argument);
    if (eventBase == WIFI_EVENT) {
        const bool reconnecting = eventId == WIFI_EVENT_STA_DISCONNECTED;
        if (reconnecting) {
            self->mqttConnected_.store(false);
            const auto *event = static_cast<const wifi_event_sta_disconnected_t *>(eventData);
            ESP_LOGW(TAG, "Wi-Fi disconnected, reason=%u; reconnecting",
                     event == nullptr ? 0U : static_cast<unsigned>(event->reason));
        } else if (eventId != WIFI_EVENT_STA_START) {
            return;
        }

        const esp_err_t err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Wi-Fi %s request failed: %s",
                     reconnecting ? "reconnect" : "connect", esp_err_to_name(err));
        }
        return;
    }

    if (eventBase == IP_EVENT && eventId == IP_EVENT_STA_GOT_IP) {
        VehicleClock::startNtp();
        const auto *event = static_cast<const ip_event_got_ip_t *>(eventData);
        ESP_LOGI(TAG, "Wi-Fi connected, IP=" IPSTR, IP2STR(&event->ip_info.ip));
        if (self->brokerUri_[0] == '\0') {
            ESP_LOGI(TAG, "STEP 1 PASS: IP obtained; MQTT remains disabled");
            return;
        }
        const esp_err_t err = self->startMqttClient();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "MQTT client start failed: %s", esp_err_to_name(err));
        }
    }
}

// Khởi động MQTT client một lần và chỉ lưu handle khi thành công.
esp_err_t TelemetryLink::startMqttClient()
{
    if (mqttClient_.load() != nullptr) {
        return ESP_OK;
    }

    esp_mqtt_client_config_t config = {};
    config.broker.address.uri = brokerUri_;
    // Bound individual socket operations on the local broker. A timeout may
    // still delay network delivery, but never runs in the sensor/control tasks.
    config.network.timeout_ms = 2000;
    // Only QoS 1 events use the outbox; periodic QoS 0 samples are sent live.
    config.outbox.limit = 8192;
    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&config);
    if (client == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_mqtt_client_register_event(
        client,
        MQTT_EVENT_ANY,
        &TelemetryLink::mqttEventHandler,
        this);
    if (err == ESP_OK) {
        err = esp_mqtt_client_start(client);
    }
    if (err != ESP_OK) {
        esp_mqtt_client_destroy(client);
        return err;
    }

    mqttClient_.store(client);
    return ESP_OK;
}

// Ghi nhận kết nối, mất kết nối và lỗi truyền MQTT.
void TelemetryLink::mqttEventHandler(
    void *argument,
    esp_event_base_t,
    int32_t eventId,
    void *)
{
    auto *self = static_cast<TelemetryLink *>(argument);
    if (eventId == MQTT_EVENT_CONNECTED) {
        self->mqttConnected_.store(true);
        ESP_LOGI(TAG, "Connected to MQTT broker");
    } else if (eventId == MQTT_EVENT_DISCONNECTED) {
        self->mqttConnected_.store(false);
        ESP_LOGW(TAG, "Disconnected from MQTT broker; client will reconnect");
    } else if (eventId == MQTT_EVENT_ERROR) {
        ESP_LOGE(TAG, "MQTT transport error");
    }
}
