#pragma once

#include <atomic>

#include "ProjectTypes.h"
#include "GpsDiagnostics.h"
#include "esp_err.h"
#include "esp_event.h"
#include "mqtt_client.h"

// Quản lý Wi-Fi và gửi số liệu xe, trạng thái động cơ, cảnh báo qua MQTT.
class TelemetryLink {
public:
    // Gọi một lần và giữ đối tượng cho callback. URI rỗng chỉ khởi động Wi-Fi.
    esp_err_t initialize(const char *brokerUri);
    // Gửi bản tin giám sát hệ thống, đèn và pin.
    esp_err_t publishTelemetry(const TelemetryRecord &record,
                               bool mpuAvailable,
                               bool gpsAvailable,
                               bool powerAvailable,
                               bool powerValid,
                               bool eepromAvailable,
                               const GpsDiagnostics &gpsDiagnostics,
                               bool mpuValid,
                               bool eepromWriteOk,
                               const LightingTelemetry &lighting,
                               const BatteryTelemetry &battery);
    // Gửi trạng thái tay ga, PWM và relay của động cơ.
    esp_err_t publishMotorTelemetry(uint32_t uptimeMs, const char *phase, int raw,
                                    uint32_t throttlePercent, float filteredPercent,
                                    uint32_t dutyPermille, bool relayOn, const char *faultReason);
    // Đưa cảnh báo ngã kèm vị trí vào hàng đợi MQTT.
    esp_err_t publishCrashEvent(const GpsFix &fix);

private:
    // Xử lý khi Wi-Fi bắt đầu, mất kết nối hoặc nhận được địa chỉ IP.
    static void wifiEventHandler(
        void *argument,
        esp_event_base_t eventBase,
        int32_t eventId,
        void *eventData);
    // Cập nhật trạng thái kết nối theo sự kiện MQTT.
    static void mqttEventHandler(
        void *argument,
        esp_event_base_t eventBase,
        int32_t eventId,
        void *eventData);
    // Tạo và khởi động MQTT client sau khi ESP32 có IP.
    esp_err_t startMqttClient();

    char brokerUri_[128] = {};
    std::atomic<esp_mqtt_client_handle_t> mqttClient_{nullptr};
    std::atomic<bool> mqttConnected_{false};
};
