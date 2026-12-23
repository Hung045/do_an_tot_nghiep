#include <cmath>
#include <cstdio>
#include <ctime>
#include <cstdint>
#include <atomic>
#include <limits>
#include <cstring>
#include <algorithm>

#include "BoardConfig.h"
#include "CrashDetector.h"
#include "MpuHealth.h"
#include "FlightRecorder.h"
#include "GpsTracker.h"
#include "HeadlightController.h"
#include "AdaptiveServo.h"
#include "MotorController.h"
#include "PowerMonitor.h"
#include "BatteryEstimator.h"
#include "ProjectTypes.h"
#include "TelemetryLink.h"
#include "VehicleClock.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "nvs.h"
#include "nvs_flash.h"

// In log Monitor gọn, kèm mức log và thời gian kể từ lúc chạy.
#define MONITOR_LOGI(format, ...) \
    esp_log_write(ESP_LOG_INFO, TAG, "I (%lu) " format "\n", \
                  static_cast<unsigned long>(esp_log_timestamp()), ##__VA_ARGS__)
#define MONITOR_LOGW(format, ...) \
    esp_log_write(ESP_LOG_WARN, TAG, "W (%lu) " format "\n", \
                  static_cast<unsigned long>(esp_log_timestamp()), ##__VA_ARGS__)

#ifndef THROTTLE_ADC_MIN
#define THROTTLE_ADC_MIN 0
#endif
#ifndef THROTTLE_ADC_MAX
#define THROTTLE_ADC_MAX 4095
#endif

namespace {

constexpr char TAG[] = "vehicle_system";
constexpr uint32_t kControlPeriodMs = 20;
constexpr uint32_t kTelemetryPeriodMs = 200;
constexpr uint32_t kStoragePeriodMs = 1000;
constexpr uint32_t kEepromSamplePeriodMs = 5000;
constexpr uint32_t kMonitorPeriodMs = 1000;
constexpr uint32_t kZeroThrottle = 2;
constexpr uint32_t kStartThrottle = 5;
constexpr bool kInvertThrottleDirection = true;
constexpr uint32_t kJournalDump = 1U;
constexpr uint32_t kJournalArm = 2U;

enum class ControlState { Locked, Ready, RelaySettling, Running, SensorWait, Fault };

// Trạng thái điều khiển tại thời điểm lấy mẫu.
struct TelemetrySnapshot {
    uint32_t uptimeMilliseconds;
    float tiltDegrees;
    int throttleRaw;
    uint32_t throttlePercent;
    float filteredThrottlePercent;
    uint32_t dutyPermille;
    bool relayOn;
    ControlState state;
    bool crashEvent;
    float rollDegrees;
    float servoDegrees;
    float servoTargetDegrees;
    bool rollValid;
    bool tiltValid;
    bool servoReady;
    bool servoTracking;
    const char *faultReason;
};

// Dữ liệu motor, cảm biến và pin gửi cùng một lượt MQTT.
struct NetworkSnapshot {
    TelemetrySnapshot motor;
    TelemetryRecord record;
    GpsDiagnostics gpsDiagnostics;
    bool powerValid;
    bool eepromWriteOk;
    LightingTelemetry lighting;
    BatteryTelemetry battery;
};

// Số đo ánh sáng, lệnh đèn và thời điểm cập nhật.
struct LightSnapshot {
    float ambientLux = -1.0F;
    uint32_t duty;
    bool outputValid;
    bool faultBlink;
    TickType_t sampledAt;
};

// Số đo INA219, ước tính pin và kết quả ghi EEPROM mới nhất.
struct StorageSnapshot {
    PowerReading power;
    BatteryEstimate battery;
    bool powerValid;
    bool writeOk;
    TickType_t sampledAt;
};

// Các module phần cứng, lưu trữ và truyền dữ liệu.
CrashDetector crashDetector;
FlightRecorder dataLogger;
GpsTracker gpsTracker;
MotorController motor;
HeadlightController headlight;
AdaptiveServo headlightServo;
PowerMonitor powerMonitor;
TelemetryLink telemetry;

QueueHandle_t telemetryQueue = nullptr;
QueueHandle_t networkQueue = nullptr;
QueueHandle_t crashQueue = nullptr;
QueueHandle_t lightQueue = nullptr;
QueueHandle_t storageQueue = nullptr;
QueueHandle_t storageStatusQueue = nullptr;
QueueHandle_t journalEventQueue = nullptr;
std::atomic<uint32_t> journalCommands{0};
QueueHandle_t batteryCommandQueue = nullptr;
enum BatteryCommand : uint8_t { BatteryStatus, BatteryFull, BatteryTestFull,
    BatteryTestEmpty, BatteryCancel, BatteryResume };
std::atomic<uint32_t> journalDropped{0};
std::atomic<bool> safetyFault{false};
// Gán kết quả khởi tạo trước khi tạo các tác vụ sử dụng chúng.
bool mpuReady = false;
bool powerReady = false;
bool gpsReady = false;
bool loggerReady = false;

// Đổi trạng thái điều khiển thành tên dùng trong Monitor và MQTT.
const char *phaseName(ControlState state)
{
    switch (state) {
    case ControlState::Locked: return "LOCKED";
    case ControlState::Ready: return "READY";
    case ControlState::RelaySettling: return "RELAY_WAIT";
    case ControlState::Running: return "RUNNING";
    case ControlState::SensorWait: return "SENSOR_WAIT";
    case ControlState::Fault: return "FAULT_LOCKED";
    }
    return "FAULT_LOCKED";
}

// Gửi dữ liệu và sự kiện qua MQTT từ tác vụ riêng.
void networkTask(void *)
{
    const esp_err_t err = telemetry.initialize(CONFIG_VEHICLE_MQTT_BROKER_URI);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Network unavailable: %s; local tasks continue", esp_err_to_name(err));
    }
    for (;;) {
        NetworkSnapshot frame = {};
        const bool received = xQueueReceive(networkQueue, &frame, pdMS_TO_TICKS(100)) == pdPASS;

        // Chỉ lấy sự kiện ngã ra khi MQTT đã nhận vào hàng đợi QoS 1.
        GpsFix eventFix = {};
        if (xQueuePeek(crashQueue, &eventFix, 0) == pdPASS &&
            telemetry.publishCrashEvent(eventFix) == ESP_OK) {
            xQueueReceive(crashQueue, &eventFix, 0);
        }
        if (!received) continue;

        // Lấy mẫu mới nhất sau khi xử lý hàng đợi sự kiện.
        xQueueReceive(networkQueue, &frame, 0);
        const auto sampleAgeMs = [&]() -> uint32_t {
            return static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS) -
                   frame.record.uptimeMilliseconds;
        };
        if (sampleAgeMs() > 1500U) continue;

        const TickType_t started = xTaskGetTickCount();
        const auto &snapshot = frame.motor;
        const esp_err_t motorErr = telemetry.publishMotorTelemetry(
            frame.record.uptimeMilliseconds, phaseName(snapshot.state), snapshot.throttleRaw,
            snapshot.throttlePercent, snapshot.filteredThrottlePercent,
            snapshot.dutyPermille, snapshot.relayOn, snapshot.faultReason);
        esp_err_t systemErr = ESP_ERR_INVALID_STATE;
        // Kiểm tra lại tuổi mẫu sau lần gửi dữ liệu motor.
        if (sampleAgeMs() <= 1500U) {
            systemErr = telemetry.publishTelemetry(
                frame.record, mpuReady, gpsReady, powerReady, frame.powerValid,
                loggerReady, frame.gpsDiagnostics,
                snapshot.rollValid, frame.eepromWriteOk, frame.lighting, frame.battery);
        }
        const uint32_t elapsedMs = (xTaskGetTickCount() - started) * portTICK_PERIOD_MS;
        if (elapsedMs >= 500U ||
            (motorErr != ESP_OK && motorErr != ESP_ERR_INVALID_STATE) ||
            (systemErr != ESP_OK && systemErr != ESP_ERR_INVALID_STATE)) {
            ESP_LOGW(TAG, "MQTT send=%lu ms | motor=%s system=%s | local tasks continue",
                     static_cast<unsigned long>(elapsedMs),
                     esp_err_to_name(motorErr), esp_err_to_name(systemErr));
        }
    }
}

// Đọc độ rọi, cập nhật PWM đèn và chuyển kết quả sang tác vụ giám sát.
void headlightTask(void *)
{
    esp_err_t previousError = ESP_OK;
    for (;;) {
        LightSnapshot reading = {};
        reading.faultBlink = safetyFault.load();
        const esp_err_t lightErr = headlight.updateAutoHeadlight(
            reading.faultBlink, reading.ambientLux, reading.duty);
        reading.outputValid = lightErr == ESP_OK;
        reading.sampledAt = xTaskGetTickCount();
        if (lightErr != ESP_OK && lightErr != previousError) {
            ESP_LOGW(TAG, "Headlight PWM error: %s", esp_err_to_name(lightErr));
        }
        previousError = lightErr;
        xQueueOverwrite(lightQueue, &reading);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// Mã hóa nguyên nhân sự cố theo định dạng nhật ký EEPROM.
uint8_t journalFault(const TelemetrySnapshot &snapshot)
{
    if (snapshot.crashEvent) return 5;
    if (snapshot.state == ControlState::SensorWait) return 2;
    const char *reason = snapshot.faultReason;
    if (!reason || !*reason) return 0;
    if (std::strstr(reason, "unavailable")) return 1;
    if (std::strstr(reason, "MPU6050")) return 2;
    if (std::strstr(reason, "ADC")) return 3;
    if (std::strstr(reason, "allocation")) return 6;
    return 4;
}

// Ghép trạng thái điều khiển với dữ liệu cảm biến đã ghi nhận trước đó.
JournalRecord journalControl(const TelemetrySnapshot &snapshot, JournalRecord record)
{
    const uint32_t delta = snapshot.uptimeMilliseconds - record.uptimeMs;
    // Loại bỏ dữ liệu cảm biến có thời điểm sau sự kiện điều khiển.
    if (delta < 0x80000000U) {
        if ((record.flags & J_POSITION) && record.gpsAgeMs != UINT32_MAX) {
            const uint64_t age = static_cast<uint64_t>(record.gpsAgeMs) + delta;
            record.gpsAgeMs = static_cast<uint32_t>(std::min<uint64_t>(age, UINT32_MAX - 1ULL));
        }
        if (record.sourceAgeMs != UINT16_MAX) {
            const uint32_t age = record.sourceAgeMs + delta;
            record.sourceAgeMs = static_cast<uint16_t>(std::min<uint32_t>(age, UINT16_MAX - 1U));
        }
    } else {
        record.flags &= ~(J_POSITION | J_GPS | J_POWER | J_LIGHT);
        record.gpsAgeMs = UINT32_MAX;
        record.sourceAgeMs = UINT16_MAX;
    }
    if (record.gpsAgeMs >= 5000) {
        record.flags &= ~J_GPS;
        record.speedMps = NAN;
    }
    if (record.sourceAgeMs > 2500) {
        record.flags &= ~J_POWER;
        record.voltage = record.currentMa = NAN;
    }
    record.uptimeMs = snapshot.uptimeMilliseconds;
    record.utcSeconds = VehicleClock::now();
    record.flags &= ~(J_MPU | J_RELAY | J_CRASH | J_SERVO | J_TRACKING);
    if (snapshot.tiltValid) record.flags |= J_MPU;
    if (snapshot.relayOn) record.flags |= J_RELAY;
    if (snapshot.crashEvent) record.flags |= J_CRASH;
    if (snapshot.servoReady) record.flags |= J_SERVO;
    if (snapshot.servoTracking) record.flags |= J_TRACKING;
    record.tilt = snapshot.tiltValid ? snapshot.tiltDegrees : NAN;
    record.roll = snapshot.tiltValid ? snapshot.rollDegrees : NAN;
    record.servo = snapshot.servoReady ? snapshot.servoDegrees : NAN;
    record.throttle = static_cast<uint8_t>(std::min<uint32_t>(snapshot.throttlePercent, 100U));
    record.pwmPermille = static_cast<uint16_t>(snapshot.dutyPermille);
    record.state = static_cast<uint8_t>(snapshot.state);
    record.fault = journalFault(snapshot);
    return record;
}

// Xếp sự kiện EEPROM vào hàng đợi và đếm số sự kiện bị bỏ lỡ.
bool queueJournalEvent(const JournalRecord &record)
{
    if (journalEventQueue && xQueueSend(journalEventQueue, &record, 0) == pdPASS) return true;
    journalDropped.fetch_add(1);
    return false;
}

// Đọc lệnh UART rồi chuyển cho tác vụ lưu trữ thực thi.
void journalConsoleTask(void *)
{
    constexpr struct {
        const char *name;
        BatteryCommand command;
    } batteryRequests[] = {
        {"battery status", BatteryStatus}, {"battery full", BatteryFull},
        {"battery test_full", BatteryTestFull}, {"battery test_empty", BatteryTestEmpty},
        {"battery cancel", BatteryCancel}, {"battery resume", BatteryResume},
    };
    char line[32] = {};
    unsigned used = 0;
    bool overflow = false;
    ESP_LOGI(TAG, "EEPROM commands: eeprom dump | eeprom arm (release protected history)");
    ESP_LOGI(TAG, "Battery commands: battery status | full | test_full | test_empty | cancel | resume (prefix each with battery)");
    for (;;) {
        const int c = std::getchar();
        if (c == EOF) {
            std::clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        if (c == '\r' || c == '\n') {
            line[used] = '\0';
            if (!overflow) {
                if (std::strcmp(line, "eeprom dump") == 0) journalCommands.fetch_or(kJournalDump);
                if (std::strcmp(line, "eeprom arm") == 0) journalCommands.fetch_or(kJournalArm);
                for (const auto &request : batteryRequests) {
                    if (std::strcmp(line, request.name) != 0) continue;
                    if (!batteryCommandQueue ||
                        xQueueSend(batteryCommandQueue, &request.command, 0) != pdPASS)
                        ESP_LOGW(TAG, "Battery command queue unavailable/full; retry");
                    break;
                }
            }
            used = 0;
            overflow = false;
        } else if (c == 8 || c == 127) {
            if (used) --used;
        } else if (used < sizeof(line) - 1) {
            line[used++] = static_cast<char>(c);
        } else {
            overflow = true;
        }
    }
}

// Đọc INA219, cập nhật SOC và xử lý đọc ghi EEPROM, NVS.
void storageTask(void *)
{
    BatteryConfig batteryConfig;
    batteryConfig.emptyVolts = BATTERY_EMPTY_MILLIVOLTS / 1000.0F;
    batteryConfig.fullVolts = BATTERY_FULL_MILLIVOLTS / 1000.0F;
    batteryConfig.designCapacityMah = BATTERY_DESIGN_CAPACITY_MAH;
    batteryConfig.measuredCapacityMah = BATTERY_MEASURED_CAPACITY_MAH;
    batteryConfig.measuresWholePack = BATTERY_CURRENT_MEASURES_WHOLE_PACK != 0;
    batteryConfig.initialSocPercent = BATTERY_INITIAL_SOC_PERCENT;
    batteryConfig.currentOffsetMa = BATTERY_CURRENT_OFFSET_MA;
    batteryConfig.dischargeSign = BATTERY_DISCHARGE_SIGN;
    batteryConfig.maxGapMs = BATTERY_MAX_SAMPLE_GAP_MS;
    batteryConfig.voltageFilterMs = 5000;
    nvs_handle_t batteryNvs=0;
    const bool batteryNvsReady = nvs_open("battery", NVS_READWRITE, &batteryNvs) == ESP_OK;
    uint32_t savedSoc=UINT32_MAX, savedDesign=0, savedCapacity=0;
    if(batteryNvsReady && nvs_get_u32(batteryNvs,"design",&savedDesign)==ESP_OK &&
       savedDesign==static_cast<uint32_t>(batteryConfig.designCapacityMah)) {
        if(nvs_get_u32(batteryNvs,"capacity",&savedCapacity)==ESP_OK && savedCapacity>0 &&
           batteryConfig.measuredCapacityMah<=0) batteryConfig.measuredCapacityMah=savedCapacity;
        (void)nvs_get_u32(batteryNvs,"soc",&savedSoc);
    }
    if(savedSoc<=10000) ESP_LOGI(TAG,"BATTERY saved SOC=%.2f%%; not auto-restored: off-time charge is unknown. battery resume confirms unchanged pack",
        static_cast<double>(savedSoc)/100.0);
    if(!batteryNvsReady) ESP_LOGW(TAG,"BATTERY NVS unavailable; calibration cannot survive reset");
    BatteryEstimator batteryEstimator(batteryConfig);
    ESP_LOGI(TAG, "BATTERY %dS | label=%.0f mAh | INA219 scope=%s | measured capacity=%.0f mAh (0=unknown)",
             BATTERY_SERIES_CELLS, static_cast<double>(batteryConfig.designCapacityMah),
             batteryConfig.measuresWholePack ? "PACK" : "MOTOR",
             static_cast<double>(batteryConfig.measuredCapacityMah));
    StorageSnapshot status = {};
    JournalRecord pending;
    pending.kind=JournalKind::Boot;
    pending.resetReason=static_cast<uint8_t>(esp_reset_reason());
    bool hasPending = true;
    TickType_t lastPower=xTaskGetTickCount()-pdMS_TO_TICKS(kStoragePeriodMs);
    TickType_t lastEepromSample=xTaskGetTickCount()-pdMS_TO_TICKS(kEepromSamplePeriodMs);
    TickType_t lastEventTry=lastPower;
    TickType_t lastBatterySave=lastPower;
    bool batteryDirty=false, lastTestFailed=false, batteryAwaitSample=false;
    uint32_t persistedSoc=savedSoc;
    uint16_t dumpSlot=FlightRecorder::kSlots;
    uint32_t dumpMaxSequence = 0, dumped = 0, droppedSeen = 0;
    ESP_LOGI(TAG,"EEPROM session=%lu | pre-incident history=%s",static_cast<unsigned long>(dataLogger.session()),
             dataLogger.frozen()?"FROZEN":"RECORDING");
    for (;;) {
        const TickType_t now=xTaskGetTickCount();
        if (!hasPending) hasPending = xQueueReceive(journalEventQueue, &pending, 0) == pdPASS;
        if (hasPending && (now - lastEventTry) >= pdMS_TO_TICKS(250)) {
            lastEventTry = now;
            status.writeOk = loggerReady && dataLogger.appendEvent(pending) == ESP_OK;
            if (status.writeOk) {
                ESP_LOGI(TAG,"EEPROM EVENT %s | t=%lu ms | session=%lu | pre=%s",FlightRecorder::kindName(pending.kind),
                         static_cast<unsigned long>(pending.uptimeMs),static_cast<unsigned long>(dataLogger.session()),
                         dataLogger.frozen()?"FROZEN":"RECORDING");
                hasPending = false;
            }
        }
        if(static_cast<TickType_t>(now-lastPower)>=pdMS_TO_TICKS(kStoragePeriodMs)) {
            lastPower=now;
            JournalRecord record;
            const bool haveRecord=xQueuePeek(storageQueue,&record,0)==pdPASS &&
                static_cast<uint32_t>(xTaskGetTickCount()*portTICK_PERIOD_MS)-record.uptimeMs<=1500U;
            const esp_err_t err = powerReady ? powerMonitor.read(&status.power) : ESP_ERR_INVALID_STATE;
            status.powerValid = err == ESP_OK && std::isfinite(status.power.busVoltageVolts) &&
                                std::isfinite(status.power.currentMilliamps);
            status.sampledAt = xTaskGetTickCount();
            // Cập nhật tích phân dòng một lần cho mỗi mẫu INA219.
            status.battery = batteryEstimator.update(status.power.busVoltageVolts,
                status.power.rawCurrentMilliamps, status.powerValid,
                static_cast<uint32_t>(status.sampledAt * portTICK_PERIOD_MS));
            batteryAwaitSample=false;
            const bool testFailed = batteryEstimator.capacityTestFailed();
            if (testFailed && !lastTestFailed)
                ESP_LOGW(TAG,"BATTERY capacity test INVALID: missing data, long gap or charging; repeat from full; old SOH retained");
            lastTestFailed = testFailed;
            // Cập nhật SOC mỗi giây và lưu mẫu EEPROM mỗi 5 giây.
            if(static_cast<TickType_t>(now-lastEepromSample)>=pdMS_TO_TICKS(kEepromSamplePeriodMs)) {
                lastEepromSample=now;
                // Ưu tiên ghi sự kiện rồi mới ghi mẫu định kỳ đã chụp.
                const bool eventsWaiting = hasPending || uxQueueMessagesWaiting(journalEventQueue) != 0;
                if (haveRecord && loggerReady && !eventsWaiting)
                    status.writeOk = dataLogger.appendSample(record) == ESP_OK;
            }
            xQueueOverwrite(storageStatusQueue, &status);
        }
        BatteryCommand batteryCommand = BatteryStatus;
        const bool handledBatteryCommand = batteryCommandQueue &&
            xQueueReceive(batteryCommandQueue, &batteryCommand, 0) == pdPASS;
        if(handledBatteryCommand) {
            bool accepted=true;
            const bool fresh=status.powerValid && (xTaskGetTickCount()-status.sampledAt)<=pdMS_TO_TICKS(1500) &&
                status.power.busVoltageVolts>=batteryConfig.emptyVolts*0.5F;
            switch(batteryCommand) {
            case BatteryFull: accepted=fresh && batteryEstimator.setSoc(100); break;
            case BatteryTestFull: accepted=fresh && batteryEstimator.beginCapacityTest(); break;
            case BatteryTestEmpty: accepted=fresh && batteryEstimator.finishCapacityTest(); break;
            case BatteryCancel: batteryEstimator.cancelCapacityTest(); break;
            case BatteryResume: accepted=fresh && savedSoc<=10000 && batteryEstimator.setSoc(savedSoc/100.0F); break;
            case BatteryStatus: break;
            }
            if(batteryCommand!=BatteryStatus) {
                ESP_LOGI(TAG,"BATTERY command=%u %s",static_cast<unsigned>(batteryCommand),accepted?"OK":"REJECTED: check PACK scope, fresh sensor, calibration state and saved SOC");
                if(accepted) {batteryDirty=true; batteryAwaitSample=true;}
            }
            ESP_LOGI(TAG,"BATTERY scope=%s | capacity=%.0f/%.0f mAh | test=%s | discharge=%.2f mAh",
                batteryConfig.measuresWholePack?"PACK":"MOTOR",static_cast<double>(batteryEstimator.measuredCapacityMah()),
                static_cast<double>(batteryConfig.designCapacityMah),batteryEstimator.capacityTestActive()?"ACTIVE":
                batteryEstimator.capacityTestFailed()?"INVALID":"IDLE",static_cast<double>(batteryEstimator.testDischargedMah()));
        }
        const uint32_t checkpointSoc=status.battery.method==BatterySocMethod::CoulombCount && status.battery.socValid
            ? static_cast<uint32_t>(std::lround(status.battery.socPercent*100.0F)) : UINT32_MAX;
        // Lưu SOC sau mẫu INA219 mới, thường mỗi phút hoặc ngay sau hiệu chỉnh.
        if(batteryNvsReady && !handledBatteryCommand && !batteryAwaitSample && (xTaskGetTickCount()-status.sampledAt)<pdMS_TO_TICKS(200) &&
           (now-lastBatterySave)>=pdMS_TO_TICKS(1000) &&
           (batteryDirty || (now-lastBatterySave)>=pdMS_TO_TICKS(60000) ||
            (persistedSoc<=10000 && checkpointSoc==UINT32_MAX))) {
            lastBatterySave=now;
            esp_err_t saved=nvs_set_u32(batteryNvs,"design",static_cast<uint32_t>(batteryConfig.designCapacityMah));
            if(saved==ESP_OK) saved=nvs_set_u32(batteryNvs,"capacity",static_cast<uint32_t>(std::lround(batteryEstimator.measuredCapacityMah())));
            if(saved==ESP_OK) saved=nvs_set_u32(batteryNvs,"soc",checkpointSoc);
            if(saved==ESP_OK) saved=nvs_commit(batteryNvs);
            if(saved==ESP_OK) {batteryDirty=false; persistedSoc=checkpointSoc;}
            else ESP_LOGW(TAG,"BATTERY save failed: %s",esp_err_to_name(saved));
        }
        const uint32_t dropped=journalDropped.load();
        if(dropped!=droppedSeen) {
            ESP_LOGW(TAG,"EEPROM event queue overflow/unavailable: dropped=%lu",static_cast<unsigned long>(dropped));
            droppedSeen=dropped;
        }
        const auto commands=journalCommands.exchange(0);
        if (commands & kJournalArm) {
            const auto err = loggerReady ? dataLogger.armHistory() : ESP_ERR_INVALID_STATE;
            ESP_LOGI(TAG,"EEPROM arm protected history: %s",esp_err_to_name(err));
        }
        if ((commands & kJournalDump) && loggerReady) {
            dumpSlot = 0;
            dumped = 0;
            dumpMaxSequence = dataLogger.sequence();
            ESP_LOGI(TAG,"EEPROM DUMP BEGIN | order=physical slots; sort by session/seq | bound=%lu",
                     static_cast<unsigned long>(dumpMaxSequence));
            std::puts(FlightRecorder::kCsvHeader);
        }
        if(dumpSlot<FlightRecorder::kSlots) {
            JournalRecord r; const auto err=dataLogger.readSlot(dumpSlot,&r);
            if(err==ESP_OK && (r.kind==JournalKind::Legacy || static_cast<int32_t>(r.sequence-dumpMaxSequence)<=0)) {
                FlightRecorder::printCsv(dumpSlot,r); ++dumped;
            }
            if(++dumpSlot==FlightRecorder::kSlots)
                ESP_LOGI(TAG,"EEPROM DUMP END | rows=%lu | empty/bad/newer/read-error=%lu",
                         static_cast<unsigned long>(dumped), static_cast<unsigned long>(dumpSlot - dumped));
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// Gom dữ liệu điều khiển và cảm biến để ghi nhật ký, gửi MQTT và in Monitor.
void telemetryTask(void *)
{
    GpsFix gpsFix = {};
    GpsFix lastPosition = {};
    uint32_t lastPositionAt = 0;
    bool firstFixQueued = false;
    bool crashQueued = false;
    TickType_t lastMonitor = xTaskGetTickCount() - pdMS_TO_TICKS(kMonitorPeriodMs);

    for (;;) {
        TelemetrySnapshot snapshot = {};
        const bool received = xQueueReceive(
            telemetryQueue, &snapshot, pdMS_TO_TICKS(100)) == pdPASS;
        LightSnapshot light = {};
        const bool haveLight = lightQueue && xQueuePeek(lightQueue, &light, 0) == pdPASS;
        VehicleClock::poll();
        // Đọc GPS giữa các lần nhận mẫu điều khiển.
        if (gpsReady) {
            const esp_err_t gpsErr = gpsTracker.readFix(&gpsFix);
            VehicleClock::offerGps(gpsTracker.utcSeconds());
            if (gpsErr != ESP_OK && gpsErr != ESP_ERR_NOT_FOUND) {
                gpsFix = {};
            }
        }

        if (!received) continue;
        const GpsDiagnostics gpsDiagnostics = gpsTracker.diagnostics();
        StorageSnapshot storage = {};
        const bool storageFresh = storageStatusQueue != nullptr &&
            xQueuePeek(storageStatusQueue, &storage, 0) == pdPASS &&
            static_cast<TickType_t>(xTaskGetTickCount() - storage.sampledAt) <= pdMS_TO_TICKS(2500);
        const bool powerValid = storageFresh && storage.powerValid;
        BatteryTelemetry battery;
        battery.wholePackCurrent = BATTERY_CURRENT_MEASURES_WHOLE_PACK != 0;
        if (powerValid && storage.battery.socValid) {
            battery.socPercent = storage.battery.socPercent;
            battery.coulombCounting = storage.battery.method == BatterySocMethod::CoulombCount;
        }
        if (storage.battery.sohValid) battery.sohPercent = storage.battery.sohPercent;
        battery.countingValid = powerValid && storage.battery.countingValid;
        if (battery.countingValid) battery.dischargedMah = storage.battery.dischargedMah;

        TelemetryRecord record = {};
        record.uptimeMilliseconds = snapshot.uptimeMilliseconds;
        record.tiltDegrees = snapshot.rollValid ? snapshot.tiltDegrees : std::numeric_limits<float>::quiet_NaN();
        record.crashDetected = snapshot.crashEvent;
        record.throttlePercent = static_cast<uint32_t>(snapshot.filteredThrottlePercent + 0.5F);
        record.busVoltageVolts = powerValid ? storage.power.busVoltageVolts : std::numeric_limits<float>::quiet_NaN();
        record.currentMilliamps = powerValid ? storage.power.currentMilliamps : std::numeric_limits<float>::quiet_NaN();
        record.gps = gpsFix;

        const uint32_t observedMs = static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS);
        const uint32_t fixAgeMs = gpsFix.valid ? gpsTracker.fixAgeMs() : UINT32_MAX;
        if (fixAgeMs != UINT32_MAX) {
            lastPosition = gpsFix;
            lastPositionAt = observedMs - fixAgeMs;
        }
        JournalRecord journal = journalControl(snapshot, {.uptimeMs = snapshot.uptimeMilliseconds});
        // Mẫu định kỳ dùng thời điểm thu thập, sự kiện giữ thời điểm từ tác vụ điều khiển.
        journal.uptimeMs=observedMs;
        journal.utcSeconds=VehicleClock::now();
        if(powerValid) {
            journal.flags|=J_POWER; journal.voltage=record.busVoltageVolts; journal.currentMa=record.currentMilliamps;
            journal.sourceAgeMs=static_cast<uint16_t>(std::min<uint32_t>(
                (xTaskGetTickCount()-storage.sampledAt)*portTICK_PERIOD_MS,UINT16_MAX-1U));
        }
        if (lastPosition.valid) {
            journal.flags |= J_POSITION;
            journal.latitude = lastPosition.latitudeDegrees;
            journal.longitude = lastPosition.longitudeDegrees;
            journal.gpsAgeMs = observedMs - lastPositionAt;
            journal.satellites = static_cast<uint8_t>(std::min<uint32_t>(lastPosition.satellitesUsed, 255U));
            if (gpsFix.valid && journal.gpsAgeMs < 5000) {
                journal.flags |= J_GPS;
                journal.speedMps = gpsFix.speedMetersPerSecond;
            }
        }
        const bool lightFresh = haveLight && (xTaskGetTickCount() - light.sampledAt) <= pdMS_TO_TICKS(500);
        if (lightFresh && light.outputValid) journal.flags |= J_LIGHT;
        if (lightFresh && light.faultBlink) journal.flags |= J_BLINK;
        journal.lux = lightFresh && light.ambientLux >= 0 ? light.ambientLux : NAN;
        journal.lightDuty = static_cast<uint8_t>(light.duty);
        if(!firstFixQueued && (journal.flags&J_GPS)) {
            JournalRecord event=journal; event.kind=JournalKind::FirstFix;
            firstFixQueued=queueJournalEvent(event);
        }

        // Đưa cảnh báo ngã vào hàng đợi MQTT một lần.
        if (snapshot.crashEvent && !crashQueued && crashQueue != nullptr) {
            crashQueued = xQueueSend(crashQueue, &gpsFix, 0) == pdPASS;
        }
        const bool eepromWriteOk = storageFresh && storage.writeOk;
        if (storageQueue != nullptr) xQueueOverwrite(storageQueue, &journal);
        if (networkQueue != nullptr) {
            LightingTelemetry lighting = {};
            lighting.outputValid = lightFresh && light.outputValid;
            lighting.ambientLux = lightFresh ? light.ambientLux : -1.0F;
            lighting.dutyPercent = light.duty;
            lighting.faultBlink = light.faultBlink;
            lighting.servoReady = snapshot.servoReady;
            lighting.servoTracking = snapshot.servoTracking;
            lighting.rollValid = snapshot.rollValid;
            lighting.rollDegrees = snapshot.rollDegrees;
            lighting.servoDegrees = snapshot.servoDegrees;
            lighting.servoTargetDegrees = snapshot.servoTargetDegrees;
            const NetworkSnapshot frame = {snapshot, record, gpsDiagnostics, powerValid, eepromWriteOk, lighting, battery};
            xQueueOverwrite(networkQueue, &frame);
        }

        const TickType_t monitorNow = xTaskGetTickCount();
        if (static_cast<TickType_t>(monitorNow - lastMonitor) < pdMS_TO_TICKS(kMonitorPeriodMs)) continue;
        lastMonitor = monitorNow;
        const char *phase = phaseName(snapshot.state);
        const char *eepromStatus = !loggerReady ? "MISSING" : eepromWriteOk ? "OK" : "WRITE_ERROR";

        char realtime[32] = "CHUA DONG BO";
        const uint32_t utcNow = VehicleClock::now();
        if (utcNow != 0) {
            const time_t vietnamTime = static_cast<time_t>(utcNow) + 7 * 3600;
            tm calendar{};
            if (gmtime_r(&vietnamTime, &calendar) != nullptr)
                strftime(realtime, sizeof(realtime), "%Y-%m-%d %H:%M:%S", &calendar);
        }
        MONITOR_LOGI("====== VEHICLE | %s (VN) | %.1f s | %s ======",
                 realtime, static_cast<double>(record.uptimeMilliseconds / 1000.0F), phase);
        if (snapshot.state == ControlState::Fault)
            MONITOR_LOGW("LOCK REASON: %s | MPU reads paused; fix cause and RESET", snapshot.faultReason);
        MONITOR_LOGI("MOTOR   throttle=%lu%% | PWM=%.1f%% | relay=%s",
                 static_cast<unsigned long>(snapshot.throttlePercent),
                 static_cast<double>(snapshot.dutyPermille / 10.0F),
                 snapshot.relayOn ? "ON" : "OFF");
        if (mpuReady && snapshot.rollValid && snapshot.state != ControlState::Fault) {
            MONITOR_LOGI("MPU6050 OK | tilt=%.0f deg", static_cast<double>(record.tiltDegrees));
        } else {
            MONITOR_LOGI("MPU6050 %s", !mpuReady ? "MISSING" :
                     snapshot.state == ControlState::Fault ? "PAUSED_FAULT" : "RECOVERING");
        }
        if (std::isfinite(light.ambientLux) && light.ambientLux >= 0.0F) {
            MONITOR_LOGI("BH1750  OK | lux=%.0f", static_cast<double>(light.ambientLux));
        } else {
            MONITOR_LOGI("BH1750  UNAVAILABLE");
        }
        MONITOR_LOGI("LIGHT   %s | duty=%lu%%",
                 snapshot.state == ControlState::Fault ? "BLINK" :
                 (light.duty > 0U ? "ON" : "OFF"),
                 static_cast<unsigned long>(light.duty));
        MONITOR_LOGI("EEPROM  %s", eepromStatus);
        if (powerValid) {
            MONITOR_LOGI("INA219  OK | %.2f V | %.0f mA",
                     static_cast<double>(record.busVoltageVolts),
                     static_cast<double>(record.currentMilliamps));
        } else if (powerReady) {
            MONITOR_LOGW("INA219  DATA_UNAVAILABLE | read failed, pending or stale");
        } else {
            MONITOR_LOGI("INA219  MISSING");
        }

        char socText[16] = "--";
        char sohText[16] = "--";
        if (battery.socPercent >= 0.0F)
            std::snprintf(socText, sizeof(socText), "%.1f%%", static_cast<double>(battery.socPercent));
        if (battery.sohPercent >= 0.0F)
            std::snprintf(sohText, sizeof(sohText), "%.1f%%", static_cast<double>(battery.sohPercent));
        MONITOR_LOGI("BATTERY SOC=%s (%s) | SOH=%s", socText,
                 battery.socPercent < 0.0F ? "UNAVAILABLE" :
                 battery.coulombCounting ? "COULOMB_EST" : "VOLTAGE_EST", sohText);

        MONITOR_LOGI("SERVO %s | roll=%.0f | cmd=%.0f deg",
                 !snapshot.servoReady ? "UNAVAILABLE" : snapshot.servoTracking ? "TRACKING" : "CENTERING",
                 static_cast<double>(snapshot.rollValid ? snapshot.rollDegrees :
                     std::numeric_limits<float>::quiet_NaN()),
                 static_cast<double>(snapshot.servoDegrees));
        ESP_LOGD(TAG, "SERVO roll_valid=%s | target=%.0f deg | pulse_cmd=%.1f us",
                 snapshot.rollValid ? "YES" : "NO",
                 static_cast<double>(snapshot.servoTargetDegrees),
                 static_cast<double>(SERVO_MIN_PULSE_US + snapshot.servoDegrees / 180.0F *
                     (SERVO_MAX_PULSE_US - SERVO_MIN_PULSE_US)));

        ESP_LOGD(TAG, "GPS UART status=%s | RX=%lu B | NMEA_OK=%lu | rejected=%lu | rx_age=%ld ms | nmea_age=%ld ms",
                 gpsStatusName(gpsDiagnostics.status),
                 static_cast<unsigned long>(gpsDiagnostics.receivedBytes),
                 static_cast<unsigned long>(gpsDiagnostics.validSentences),
                 static_cast<unsigned long>(gpsDiagnostics.rejectedSentences),
                 static_cast<long>(gpsDiagnostics.rxAgeMs),
                 static_cast<long>(gpsDiagnostics.nmeaAgeMs));
        if (record.gps.valid) {
            MONITOR_LOGI("GPS     FIX | sat=%lu | lat=%.6f | lon=%.6f",
                     static_cast<unsigned long>(record.gps.satellitesUsed),
                     record.gps.latitudeDegrees,
                     record.gps.longitudeDegrees);
        } else {
            MONITOR_LOGI("GPS     %s | sat=%lu", gpsStatusName(gpsDiagnostics.status),
                     static_cast<unsigned long>(record.gps.satellitesUsed));
        }
        if (record.gps.valid && std::isfinite(record.gps.speedMetersPerSecond)) {
            MONITOR_LOGI("SPEED   %.1f km/h | GPS", static_cast<double>(record.gps.speedMetersPerSecond * 3.6F));
        } else {
            MONITOR_LOGI("SPEED   -- | GPS no fix");
        }

        std::printf("\n");
    }
}

// Giới hạn bước tăng hoặc giảm PWM trong một chu kỳ điều khiển.
uint32_t rampDuty(uint32_t current, uint32_t target)
{
    target = std::min<uint32_t>(target, 1000U);
    if (target > current) return current + std::min<uint32_t>(target - current, 10U);
    return current - std::min<uint32_t>(current - target, 20U);
}

// Chạy máy trạng thái motor, kiểm tra MPU6050 và cập nhật servo.
void controlTask(void *)
{
    const TickType_t relaySettle = pdMS_TO_TICKS(100);

    ControlState state = ControlState::Locked;

    bool relayOn = false;
    uint32_t duty = 0;
    float filteredThrottle = 0.0F;
    MpuHealth mpuHealth;
    const char *faultReason = "";

    TickType_t relaySince = 0;

    // Chốt lỗi, đưa PWM về 0 và yêu cầu ngắt relay; cần reset để thoát lỗi.
    auto triggerSafetyFault = [&](const char *operation, esp_err_t cause) {
        if (state == ControlState::Fault) {
            return;
        }
        state = ControlState::Fault;
        faultReason = operation;
        safetyFault.store(true);
        duty = 0;
        filteredThrottle = 0.0F;
        relayOn = false;

        const esp_err_t pwmErr = motor.setMotorDutyPercent(0);
        const esp_err_t relayErr = motor.setMotorPowerEnabled(false);

        ESP_LOGE(TAG, "SAFETY FAULT [%s]: %s | Stop PWM=%s, Relay=%s | RESET required!",
                 operation, esp_err_to_name(cause),
                 esp_err_to_name(pwmErr), esp_err_to_name(relayErr));
    };

    // Chuyển lỗi từ thao tác điều khiển thành lỗi an toàn đã chốt.
    auto requireOk = [&](esp_err_t result, const char *operation) {
        if (result != ESP_OK) {
            triggerSafetyFault(operation, result);
        }
    };

    
    requireOk(motor.initialize(), "motor init");
    requireOk(motor.setMotorDutyPercent(0), "initial PWM zero");
    requireOk(motor.setMotorPowerEnabled(false), "initial relay OFF");

    const esp_err_t servoInitErr = headlightServo.initialize();
    if (servoInitErr != ESP_OK) {
        ESP_LOGW(TAG, "Adaptive servo unavailable: %s", esp_err_to_name(servoInitErr));
    }

    esp_err_t err = headlight.initialize();
    const bool headlightReady = (err == ESP_OK);
    if (!headlightReady) {
        ESP_LOGW(TAG, "Headlight init failed: %s", esp_err_to_name(err));
    }

    err = crashDetector.initialize();
    mpuReady = err == ESP_OK && crashDetector.isAvailable();
    if (!mpuReady) {
        const esp_err_t missingCause = err == ESP_OK ? ESP_ERR_NOT_FOUND : err;
        ESP_LOGW(TAG, "MPU6050 unavailable: %s", esp_err_to_name(missingCause));
        triggerSafetyFault("MPU6050 required but unavailable", missingCause);
    }

    err = powerMonitor.initialize();
    powerReady = err == ESP_OK;
    if (!powerReady) {
        ESP_LOGW(TAG, "INA219 unavailable: %s", esp_err_to_name(err));
    }

    err = gpsTracker.initialize();
    gpsReady = err == ESP_OK;
    if (!gpsReady) {
        ESP_LOGW(TAG, "NEO-6M unavailable: %s", esp_err_to_name(err));
    }

    err = dataLogger.initialize();
    loggerReady = err == ESP_OK;
    if (!loggerReady) {
        ESP_LOGW(TAG, "AT24C512N unavailable: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG,"EEPROM restored | next session=%lu | last seq=%lu | pre=%s",
                 static_cast<unsigned long>(dataLogger.session()),static_cast<unsigned long>(dataLogger.sequence()),
                 dataLogger.frozen()?"FROZEN":"RECORDING");
    }

    // Các tác vụ có thể đọc cờ khởi tạo ngay khi được tạo.
    networkQueue = xQueueCreate(1, sizeof(NetworkSnapshot));
    crashQueue = xQueueCreate(1, sizeof(GpsFix));
    if (networkQueue == nullptr || crashQueue == nullptr ||
        xTaskCreate(networkTask, "vehicle_network", 8192, nullptr, 2, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Network task unavailable; local control/logging continue");
        if (networkQueue != nullptr) vQueueDelete(networkQueue);
        if (crashQueue != nullptr) vQueueDelete(crashQueue);
        networkQueue = nullptr;
        crashQueue = nullptr;
    }

    if (headlightReady) {
        lightQueue = xQueueCreate(1, sizeof(LightSnapshot));
        if (lightQueue == nullptr ||
            xTaskCreate(headlightTask, "vehicle_light", 4096, nullptr, 4, nullptr) != pdPASS) {
            if (lightQueue != nullptr) vQueueDelete(lightQueue);
            lightQueue = nullptr;
            triggerSafetyFault("headlight task allocation", ESP_ERR_NO_MEM);
        }
    }

    storageQueue = xQueueCreate(1, sizeof(JournalRecord));
    journalEventQueue = xQueueCreate(16, sizeof(JournalRecord));
    storageStatusQueue = xQueueCreate(1, sizeof(StorageSnapshot));
    if (storageQueue == nullptr || storageStatusQueue == nullptr || journalEventQueue == nullptr ||
        xTaskCreate(storageTask, "vehicle_storage", 6144, nullptr, 2, nullptr) != pdPASS) {
        if (storageQueue != nullptr) vQueueDelete(storageQueue);
        if (storageStatusQueue != nullptr) vQueueDelete(storageStatusQueue);
        if (journalEventQueue != nullptr) vQueueDelete(journalEventQueue);
        journalEventQueue = nullptr;
        storageQueue = nullptr;
        storageStatusQueue = nullptr;
        ESP_LOGE(TAG, "Storage task unavailable; live telemetry continues without power readings/logging");
    } else if(xTaskCreate(journalConsoleTask,"journal_console",3072,nullptr,1,nullptr)!=pdPASS) {
        ESP_LOGW(TAG,"EEPROM console unavailable; recording continues");
    }

    telemetryQueue = xQueueCreate(1, sizeof(TelemetrySnapshot));
    if (telemetryQueue == nullptr) {
        ESP_LOGE(TAG, "Could not create telemetry queue; local control continues");
    } else if (xTaskCreate(telemetryTask, "vehicle_telemetry", 6144, nullptr, 3, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Could not create telemetry task; local control continues");
        vQueueDelete(telemetryQueue);
        telemetryQueue = nullptr;
    }

    ESP_LOGI(TAG, "CONTROL START: phase=%s; throttle <=2%% to arm immediately; start >=5%%.", phaseName(state));

    TickType_t lastWake = xTaskGetTickCount();
    TickType_t lastTelemetry = lastWake;
    TickType_t lastServoUpdate = lastWake;
    bool crashEventLatched = false;
    ControlState lastReportedState = ControlState::Locked;

    for (;;) {
        const TickType_t now = xTaskGetTickCount();
        float tiltDegrees = 0.0F;
        bool crashDetected = false;

        // Tạm dừng đọc MPU sau khi khóa do sự cố.
        err = (!mpuReady || state == ControlState::Fault)
            ? ESP_ERR_INVALID_STATE :
            crashDetector.update(&tiltDegrees, &crashDetected);
        const bool tiltValid = err == ESP_OK && crashDetector.isAvailable();
        bool rollValid = tiltValid;
        const float rollDegrees = rollValid ? crashDetector.rollDegrees() : 0.0F;
        if (mpuReady && state != ControlState::Fault) {
            const auto health = mpuHealth.update(rollValid,
                static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS));
            if (health != MpuHealth::State::Healthy) {
                if (state != ControlState::SensorWait) {
                    requireOk(motor.setMotorDutyPercent(0), "MPU hold PWM");
                    requireOk(motor.setMotorPowerEnabled(false), "MPU hold relay");
                    duty = 0;
                    relayOn = false;
                    filteredThrottle = 0;
                    if (state != ControlState::Fault) state = ControlState::SensorWait;
                    ESP_LOGW(TAG, "MPU RECOVERING: motor stopped; require stable samples within 200 ms");
                }
                if (health == MpuHealth::State::Fault)
                    triggerSafetyFault("MPU6050 recovery deadline exceeded", ESP_ERR_TIMEOUT);
                // Servo chờ MPU phục hồi ổn định rồi mới bù góc.
                rollValid = false;
            } else if (state == ControlState::SensorWait) {
                state = ControlState::Locked;
                ESP_LOGI(TAG, "MPU RECOVERED: return throttle <=2%% to re-arm immediately");
            }
        }
        if (err == ESP_OK && crashDetected) {
            crashEventLatched = true;
            triggerSafetyFault("Crash detected (Tilt >= 60 deg)", ESP_ERR_INVALID_STATE);
        }

        int raw = 0;
        uint32_t throttle = 0;
        err = motor.readThrottlePercent(&throttle, &raw);
        if (err != ESP_OK) {
            triggerSafetyFault("throttle ADC", err);
            throttle = 0;
        } else if (kInvertThrottleDirection) {
            throttle = (throttle <= 100U) ? (100U - throttle) : 0U;
            const int bounded = std::clamp<int>(raw, THROTTLE_ADC_MIN, THROTTLE_ADC_MAX);
            raw = THROTTLE_ADC_MAX - (bounded - THROTTLE_ADC_MIN);
        }

        if (state != ControlState::Fault && state != ControlState::SensorWait) {
            if (throttle <= kZeroThrottle) {
                // Về mức ga thấp thì ngắt PWM ngay.
                filteredThrottle = 0.0F;
                if (relayOn || duty != 0) {
                    requireOk(motor.setMotorDutyPercent(0), "stop PWM");
                    duty = 0;
                    requireOk(motor.setMotorPowerEnabled(false), "stop relay");
                    relayOn = false;
                    if (state != ControlState::Fault) {
                        state = ControlState::Ready;
                        ESP_LOGI(TAG, "STOP: throttle <=2%% | PWM=0%% | relay command=OFF");
                    }
                }
                if (state == ControlState::Locked) {
                    state = ControlState::Ready;
                    ESP_LOGI(TAG, "ARMED: zero throttle detected; throttle may now start motor.");
                }
            } else {
                const int boundedRaw = std::clamp<int>(raw, THROTTLE_ADC_MIN, THROTTLE_ADC_MAX);
                const float target = (boundedRaw - THROTTLE_ADC_MIN) * 1000.0F /
                                     (THROTTLE_ADC_MAX - THROTTLE_ADC_MIN);
                filteredThrottle += 0.2F * (target - filteredThrottle);

                if (state == ControlState::Ready && throttle >= kStartThrottle &&
                    filteredThrottle >= kStartThrottle * 10.0F) {
                    requireOk(motor.setMotorPowerEnabled(true), "relay ON");
                    if (state != ControlState::Fault) {
                        relayOn = true;
                        relaySince = now;
                        state = ControlState::RelaySettling;
                    }
                }
                if (state == ControlState::RelaySettling &&
                    static_cast<TickType_t>(now - relaySince) >= relaySettle) {
                    state = ControlState::Running;
                }
                if (state == ControlState::Running) {
                    const uint32_t nextDuty = rampDuty(duty, static_cast<uint32_t>(filteredThrottle + 0.5F));
                    if (nextDuty != duty) {
                        requireOk(motor.setMotorDutyPermille(nextDuty), "running PWM");
                        if (state != ControlState::Fault) duty = nextDuty;
                    }
                }
            }
        }

        // Thử lại lệnh tắt PWM và relay ở mỗi vòng khi đã khóa do sự cố.
        if (state == ControlState::Fault) {
            motor.setMotorDutyPercent(0);
            motor.setMotorPowerEnabled(false);
            duty = 0;
            relayOn = false;
            filteredThrottle = 0;
            rollValid = false;
        }

        // Servo dùng lại mẫu MPU của vòng điều khiển.
        const TickType_t servoNow = xTaskGetTickCount();
        if (headlightServo.isReady()) {
            const esp_err_t servoErr = headlightServo.update(
                rollDegrees, rollValid, safetyFault.load(),
                static_cast<uint32_t>(static_cast<TickType_t>(servoNow - lastServoUpdate) * portTICK_PERIOD_MS));
            if (servoErr != ESP_OK) ESP_LOGW(TAG, "Servo PWM stopped after error: %s", esp_err_to_name(servoErr));
        }
        lastServoUpdate = servoNow;

        // Gửi mẫu mỗi 200 ms hoặc ngay khi trạng thái điều khiển đổi.
        if (state != lastReportedState ||
            static_cast<TickType_t>(now - lastTelemetry) >= pdMS_TO_TICKS(kTelemetryPeriodMs)) {
            TelemetrySnapshot snapshot = {};
            snapshot.uptimeMilliseconds = static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS);
            snapshot.tiltDegrees = tiltDegrees;
            snapshot.throttleRaw = raw;
            snapshot.throttlePercent = throttle;
            snapshot.filteredThrottlePercent = filteredThrottle / 10.0F;
            snapshot.dutyPermille = duty;
            snapshot.relayOn = relayOn;
            snapshot.state = state;
            snapshot.crashEvent = crashEventLatched;
            snapshot.rollDegrees = rollDegrees;
            snapshot.rollValid = rollValid;
            snapshot.tiltValid = tiltValid;
            snapshot.servoDegrees = headlightServo.angleDegrees();
            snapshot.servoTargetDegrees = headlightServo.targetDegrees();
            snapshot.servoReady = headlightServo.isReady();
            snapshot.servoTracking = headlightServo.tracking();
            snapshot.faultReason = faultReason;
            if (telemetryQueue) xQueueOverwrite(telemetryQueue, &snapshot);
            if (state != lastReportedState) {
                JournalRecord context;
                if (storageQueue) xQueuePeek(storageQueue, &context, 0);
                JournalRecord event = journalControl(snapshot, context);
                event.kind = state == ControlState::Running ? JournalKind::Start :
                    state == ControlState::SensorWait ? JournalKind::MpuLost :
                    state == ControlState::Fault ? (crashEventLatched ? JournalKind::Crash : JournalKind::Fault) :
                    lastReportedState == ControlState::SensorWait ? JournalKind::Recovered : JournalKind::StateChange;
                queueJournalEvent(event);
            }
            lastTelemetry = now;
            lastReportedState = state;
        }

        // Bỏ chu kỳ đã lỡ để tránh đọc I2C dồn dập sau timeout.
        const TickType_t period = pdMS_TO_TICKS(kControlPeriodMs);
        if (static_cast<TickType_t>(xTaskGetTickCount() - lastWake) >= period)
            lastWake = xTaskGetTickCount();
        vTaskDelayUntil(&lastWake, period);
    }
}

} // namespace

// Khởi tạo NVS, hàng đợi lệnh pin và tác vụ điều khiển chính.
extern "C" void app_main(void)
{
    const auto nvsErr = nvs_flash_init();
    if (nvsErr != ESP_OK)
        ESP_LOGW(TAG, "NVS initialization failed: %s; stored battery state unavailable", esp_err_to_name(nvsErr));
    batteryCommandQueue = xQueueCreate(8, sizeof(BatteryCommand));
#if CONFIG_FREERTOS_UNICORE
    constexpr BaseType_t controlCore = 0;
#else
    constexpr BaseType_t controlCore = 1;
#endif
    if (xTaskCreatePinnedToCore(controlTask, "vehicle_control", 6144, nullptr, 5, nullptr, controlCore) != pdPASS) {
        ESP_LOGE(TAG, "Could not create vehicle control task!");
    }
}
