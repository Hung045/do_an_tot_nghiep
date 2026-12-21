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
#include "DataLogger.h"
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

// Compact periodic Monitor output; retain severity and monotonic timestamp.
#define MONITOR_LOGI(format, ...) \
    esp_log_write(ESP_LOG_INFO, TAG, "I (%lu) " format "\n", \
                  static_cast<unsigned long>(esp_log_timestamp()), ##__VA_ARGS__)
#define MONITOR_LOGW(format, ...) \
    esp_log_write(ESP_LOG_WARN, TAG, "W (%lu) " format "\n", \
                  static_cast<unsigned long>(esp_log_timestamp()), ##__VA_ARGS__)

#ifndef DEMO_THROTTLE_ADC_MIN
#define DEMO_THROTTLE_ADC_MIN 0
#endif
#ifndef DEMO_THROTTLE_ADC_MAX
#define DEMO_THROTTLE_ADC_MAX 4095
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

enum class ControlState { Locked, Ready, RelaySettling, Running, SensorWait, Fault };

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

struct NetworkSnapshot {
    TelemetrySnapshot motor;
    TelemetryRecord record;
    GpsDiagnostics gpsDiagnostics;
    bool powerValid;
    bool eepromWriteOk;
    LightingTelemetry lighting;
    BatteryTelemetry battery;
};

struct LightSnapshot {
    float ambientLux;
    uint32_t duty;
    bool outputValid;
    bool faultBlink;
    TickType_t sampledAt;
};

struct StorageSnapshot {
    PowerReading power;
    BatteryEstimate battery;
    bool powerValid;
    bool writeOk;
    TickType_t sampledAt;
};

// Khai báo toàn bộ các Module của cả nhóm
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
QueueHandle_t batteryCommands = nullptr;
enum BatteryCommand : uint8_t { BatteryStatus, BatteryFull, BatteryTestFull,
    BatteryTestEmpty, BatteryCancel, BatteryResume };
std::atomic<uint32_t> journalDropped{0};
std::atomic<bool> safetyFault{false};
bool crashDetectorReadyForTelemetry = false;
bool powerMonitorReadyForTelemetry = false;
bool gpsTrackerReadyForTelemetry = false;
bool dataLoggerReadyForTelemetry = false;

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

// Only this task calls the network APIs: a socket timeout cannot hold up
// logging, EEPROM, GPS or headlight updates. Queues contain value copies.
void networkTask(void *)
{
    const esp_err_t err = telemetry.initialize(CONFIG_DEMO_MQTT_BROKER_URI);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Network unavailable: %s; local tasks continue", esp_err_to_name(err));
    }
    for (;;) {
        NetworkSnapshot frame = {};
        const bool received = xQueueReceive(networkQueue, &frame, pdMS_TO_TICKS(100)) == pdPASS;

        // A crash has its own queue, so overwriting live samples cannot lose it.
        // Remove it only after MQTT accepts it into its bounded QoS 1 outbox.
        GpsFix eventFix = {};
        if (xQueuePeek(crashQueue, &eventFix, 0) == pdPASS &&
            telemetry.publishEvent(VehicleEvent::CrashDetected, eventFix) == ESP_OK) {
            xQueueReceive(crashQueue, &eventFix, 0);
        }
        if (!received) continue;

        // Event enqueueing can also wait on the MQTT mutex. Refresh afterwards.
        NetworkSnapshot newer = {};
        if (xQueueReceive(networkQueue, &newer, 0) == pdPASS) frame = newer;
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
        // Do not send the second half of an old frame after a blocked write.
        if (sampleAgeMs() <= 1500U) {
            systemErr = telemetry.publishTelemetry(
                frame.record, crashDetectorReadyForTelemetry, gpsTrackerReadyForTelemetry,
                powerMonitorReadyForTelemetry, frame.powerValid,
                dataLoggerReadyForTelemetry, frame.gpsDiagnostics,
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

void headlightTask(void *)
{
    esp_err_t previousError = ESP_OK;
    for (;;) {
        LightSnapshot reading = {};
        reading.ambientLux = -1.0F;
        reading.faultBlink = safetyFault.load();
        const esp_err_t lightErr = headlight.updateAutoHeadlight(
            reading.faultBlink, &reading.ambientLux, &reading.duty);
        reading.outputValid = lightErr == ESP_OK;
        reading.sampledAt = xTaskGetTickCount();
        if (lightErr != ESP_OK && lightErr != previousError) {
            ESP_LOGW(TAG, "Headlight PWM error: %s", esp_err_to_name(lightErr));
        }
        previousError = lightErr;
        xQueueOverwrite(lightQueue, &reading);
        // Always yield even when the shared I2C bus is slow.
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

uint8_t journalFault(const TelemetrySnapshot &s)
{
    if (s.crashEvent) return 5;
    if (s.state == ControlState::SensorWait) return 2;
    if (!s.faultReason || !*s.faultReason) return 0;
    if (std::strstr(s.faultReason, "unavailable")) return 1;
    if (std::strstr(s.faultReason, "MPU6050")) return 2;
    if (std::strstr(s.faultReason, "ADC")) return 3;
    if (std::strstr(s.faultReason, "allocation")) return 6;
    return 4;
}

JournalRecord journalControl(const TelemetrySnapshot &s, JournalRecord r)
{
    const uint32_t delta = s.uptimeMilliseconds - r.uptimeMs;
    // Context is an earlier telemetry snapshot; never label future context as past.
    if (delta < 0x80000000U) {
        if ((r.flags & J_POSITION) && r.gpsAgeMs != UINT32_MAX)
            r.gpsAgeMs = static_cast<uint32_t>(std::min<uint64_t>(uint64_t(r.gpsAgeMs)+delta, UINT32_MAX-1ULL));
        if (r.sourceAgeMs != UINT16_MAX)
            r.sourceAgeMs = static_cast<uint16_t>(std::min<uint32_t>(uint32_t(r.sourceAgeMs)+delta, UINT16_MAX-1U));
    } else {
        r.flags &= ~(J_POSITION | J_GPS | J_POWER | J_LIGHT);
        r.gpsAgeMs=UINT32_MAX; r.sourceAgeMs=UINT16_MAX;
    }
    if (r.gpsAgeMs >= 5000) {r.flags &= ~J_GPS; r.speedMps=NAN;}
    if (r.sourceAgeMs > 2500) {r.flags &= ~J_POWER; r.voltage=r.currentMa=NAN;}
    r.uptimeMs=s.uptimeMilliseconds;
    r.utcSeconds=VehicleClock::now();
    r.flags &= ~(J_MPU|J_RELAY|J_CRASH|J_SERVO|J_TRACKING);
    if(s.tiltValid) r.flags|=J_MPU;
    if(s.relayOn) r.flags|=J_RELAY;
    if(s.crashEvent) r.flags|=J_CRASH;
    if(s.servoReady) r.flags|=J_SERVO;
    if(s.servoTracking) r.flags|=J_TRACKING;
    r.tilt=s.tiltValid ? s.tiltDegrees : NAN;
    r.roll=s.tiltValid ? s.rollDegrees : NAN;
    r.servo=s.servoReady ? s.servoDegrees : NAN;
    r.throttle=static_cast<uint8_t>(std::min<uint32_t>(s.throttlePercent,100U));
    r.pwmPermille=static_cast<uint16_t>(s.dutyPermille);
    r.state=static_cast<uint8_t>(s.state); r.fault=journalFault(s);
    return r;
}

bool queueJournalEvent(const JournalRecord &r)
{
    if (journalEventQueue && xQueueSend(journalEventQueue,&r,0)==pdPASS) return true;
    journalDropped.fetch_add(1);
    return false;
}

// Only reads console input; EEPROM access stays in storageTask.
void journalConsoleTask(void *)
{
    char line[32] = {}; unsigned used=0; bool overflow=false;
    ESP_LOGI(TAG,"EEPROM commands: eeprom dump | eeprom arm (release protected history)");
    ESP_LOGI(TAG,"Battery commands: battery status | full | test_full | test_empty | cancel | resume (prefix each with battery)");
    for(;;) {
        const int c=std::getchar();
        if(c==EOF) {std::clearerr(stdin); vTaskDelay(pdMS_TO_TICKS(50)); continue;}
        if(c=='\r' || c=='\n') {
            line[used]=0;
            if(!overflow && std::strcmp(line,"eeprom dump")==0) journalCommands.fetch_or(1);
            if(!overflow && std::strcmp(line,"eeprom arm")==0) journalCommands.fetch_or(2);
            const char *batteryNames[]={"battery status","battery full","battery test_full",
                "battery test_empty","battery cancel","battery resume"};
            for(uint8_t i=0;!overflow && i<6;++i) {
                if(std::strcmp(line,batteryNames[i])==0 &&
                   (!batteryCommands || xQueueSend(batteryCommands,&i,0)!=pdPASS))
                    ESP_LOGW(TAG,"Battery command queue unavailable/full; retry");
            }
            used=0; overflow=false;
        } else if(c==8 || c==127) {if(used) --used;}
        else if(used<sizeof(line)-1) line[used++]=static_cast<char>(c);
        else overflow=true;
    }
}

// Tác vụ lưu trữ và pin: đọc INA219 định kỳ, cập nhật SOC/SOH, xử lý lệnh
// hiệu chuẩn và lưu trạng thái pin vào NVS. Tác vụ cũng quản lý nhật ký EEPROM;
// chạy riêng để các thao tác I2C chậm không chặn vòng điều khiển motor.
void storageTask(void *)
{
    BatteryConfig batteryConfig;
    batteryConfig.emptyVolts = DEMO_BATTERY_EMPTY_MILLIVOLTS / 1000.0F;
    batteryConfig.fullVolts = DEMO_BATTERY_FULL_MILLIVOLTS / 1000.0F;
    batteryConfig.designCapacityMah = DEMO_BATTERY_DESIGN_CAPACITY_MAH;
    batteryConfig.measuredCapacityMah = DEMO_BATTERY_MEASURED_CAPACITY_MAH;
    batteryConfig.measuresWholePack = DEMO_BATTERY_CURRENT_MEASURES_WHOLE_PACK != 0;
    batteryConfig.initialSocPercent = DEMO_BATTERY_INITIAL_SOC_PERCENT;
    batteryConfig.currentOffsetMa = DEMO_BATTERY_CURRENT_OFFSET_MA;
    batteryConfig.dischargeSign = DEMO_BATTERY_DISCHARGE_SIGN;
    batteryConfig.maxGapMs = DEMO_BATTERY_MAX_SAMPLE_GAP_MS;
    batteryConfig.voltageFilterMs = 5000;
    nvs_handle_t batteryNvs=0;
    bool batteryNvsReady=nvs_open("battery",NVS_READWRITE,&batteryNvs)==ESP_OK;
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
             DEMO_BATTERY_SERIES_CELLS, static_cast<double>(batteryConfig.designCapacityMah),
             batteryConfig.measuresWholePack ? "PACK" : "MOTOR",
             static_cast<double>(batteryConfig.measuredCapacityMah));
    StorageSnapshot status = {};
    JournalRecord pending;
    pending.kind=JournalKind::Boot;
    pending.resetReason=static_cast<uint8_t>(esp_reset_reason());
    bool hasPending=true, eventHealthy=true, writeHealthy=false;
    TickType_t lastPower=xTaskGetTickCount()-pdMS_TO_TICKS(kStoragePeriodMs);
    TickType_t lastEepromSample=xTaskGetTickCount()-pdMS_TO_TICKS(kEepromSamplePeriodMs);
    TickType_t lastEventTry=lastPower;
    TickType_t lastBatterySave=lastPower;
    bool batteryDirty=false, lastTestFailed=false, batteryAwaitSample=false;
    uint32_t persistedSoc=savedSoc;
    uint16_t dumpSlot=FlightRecorder::kSlots;
    uint32_t dumpMaxSequence=0, dumped=0, dumpSkipped=0, droppedSeen=0;
    ESP_LOGI(TAG,"EEPROM session=%lu | pre-incident history=%s",static_cast<unsigned long>(dataLogger.session()),
             dataLogger.frozen()?"FROZEN":"RECORDING");
    for (;;) {
        const TickType_t now=xTaskGetTickCount();
        if(!hasPending && journalEventQueue)
            hasPending=xQueueReceive(journalEventQueue,&pending,0)==pdPASS;
        if(hasPending && static_cast<TickType_t>(now-lastEventTry)>=pdMS_TO_TICKS(250)) {
            lastEventTry=now;
            const auto eventErr=dataLoggerReadyForTelemetry ? dataLogger.appendEvent(pending) : ESP_ERR_INVALID_STATE;
            eventHealthy=eventErr==ESP_OK;
            writeHealthy=eventHealthy;
            if(eventHealthy) {
                ESP_LOGI(TAG,"EEPROM EVENT %s | t=%lu ms | session=%lu | pre=%s",FlightRecorder::kindName(pending.kind),
                         static_cast<unsigned long>(pending.uptimeMs),static_cast<unsigned long>(dataLogger.session()),
                         dataLogger.frozen()?"FROZEN":"RECORDING");
                hasPending=false;
            }
        }
        if(static_cast<TickType_t>(now-lastPower)>=pdMS_TO_TICKS(kStoragePeriodMs)) {
            lastPower=now;
            JournalRecord record;
            const bool haveRecord=xQueuePeek(storageQueue,&record,0)==pdPASS &&
                static_cast<uint32_t>(xTaskGetTickCount()*portTICK_PERIOD_MS)-record.uptimeMs<=1500U;
            const esp_err_t err = powerMonitorReadyForTelemetry
                ? powerMonitor.read(&status.power) : ESP_ERR_INVALID_STATE;
            status.powerValid = err == ESP_OK && std::isfinite(status.power.busVoltageVolts) &&
                                std::isfinite(status.power.currentMilliamps);
            status.sampledAt = xTaskGetTickCount();
            // Integrate each sensor observation once, never cached telemetry frames.
            status.battery = batteryEstimator.update(status.power.busVoltageVolts,
                status.power.rawCurrentMilliamps, status.powerValid,
                static_cast<uint32_t>(status.sampledAt * portTICK_PERIOD_MS));
            batteryAwaitSample=false;
            if(batteryEstimator.capacityTestFailed() && !lastTestFailed)
                ESP_LOGW(TAG,"BATTERY capacity test INVALID: missing data, long gap or charging; repeat from full; old SOH retained");
            lastTestFailed=batteryEstimator.capacityTestFailed();
            // Keep INA219/SOC integration at 1 Hz, but write periodic EEPROM
            // samples every 5 s to extend retention without slowing battery estimation.
            if(static_cast<TickType_t>(now-lastEepromSample)>=pdMS_TO_TICKS(kEepromSamplePeriodMs)) {
                lastEepromSample=now;
                // Use the coherent telemetry context as captured, not later sensor data
                // relabelled with an earlier event/control timestamp. Drain critical
                // events before adding a later periodic sample to the ring.
                const bool eventsWaiting=hasPending ||
                    (journalEventQueue && uxQueueMessagesWaiting(journalEventQueue)>0);
                if(haveRecord && dataLoggerReadyForTelemetry && eventHealthy && !eventsWaiting)
                    writeHealthy=dataLogger.appendSample(record)==ESP_OK;
            }
            status.writeOk=writeHealthy;
            xQueueOverwrite(storageStatusQueue, &status);
        }
        uint8_t batteryCommand=0;
        const bool handledBatteryCommand=batteryCommands && xQueueReceive(batteryCommands,&batteryCommand,0)==pdPASS;
        if(handledBatteryCommand) {
            bool accepted=true;
            const bool fresh=status.powerValid && (xTaskGetTickCount()-status.sampledAt)<=pdMS_TO_TICKS(1500) &&
                std::isfinite(status.power.busVoltageVolts) &&
                status.power.busVoltageVolts>=batteryConfig.emptyVolts*0.5F;
            switch(batteryCommand) {
            case BatteryFull: accepted=fresh && batteryEstimator.setSoc(100); break;
            case BatteryTestFull: accepted=fresh && batteryEstimator.beginCapacityTest(); break;
            case BatteryTestEmpty: accepted=fresh && batteryEstimator.finishCapacityTest(); break;
            case BatteryCancel: batteryEstimator.cancelCapacityTest(); break;
            case BatteryResume: accepted=fresh && savedSoc<=10000 && batteryEstimator.setSoc(savedSoc/100.0F); break;
            default: break;
            }
            if(batteryCommand!=BatteryStatus) {
                ESP_LOGI(TAG,"BATTERY command=%u %s",batteryCommand,accepted?"OK":"REJECTED: check PACK scope, fresh sensor, calibration state and saved SOC");
                if(accepted) {batteryDirty=true; batteryAwaitSample=true;}
            }
            ESP_LOGI(TAG,"BATTERY scope=%s | capacity=%.0f/%.0f mAh | test=%s | discharge=%.2f mAh",
                batteryConfig.measuresWholePack?"PACK":"MOTOR",static_cast<double>(batteryEstimator.measuredCapacityMah()),
                static_cast<double>(batteryConfig.designCapacityMah),batteryEstimator.capacityTestActive()?"ACTIVE":
                batteryEstimator.capacityTestFailed()?"INVALID":"IDLE",static_cast<double>(batteryEstimator.testDischargedMah()));
        }
        const uint32_t checkpointSoc=status.battery.method==BatterySocMethod::CoulombCount && status.battery.socValid
            ? static_cast<uint32_t>(std::lround(status.battery.socPercent*100.0F)) : UINT32_MAX;
        // Save at most once per minute, except explicit calibration or invalidation.
        // Do not publish a pre-command SOC checkpoint; wait for the next sensor sample.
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
        if(commands&2) {
            const auto err=dataLoggerReadyForTelemetry ? dataLogger.armHistory() : ESP_ERR_INVALID_STATE;
            ESP_LOGI(TAG,"EEPROM arm protected history: %s",esp_err_to_name(err));
        }
        if((commands&1) && dataLoggerReadyForTelemetry) {
            dumpSlot=0; dumped=dumpSkipped=0; dumpMaxSequence=dataLogger.sequence();
            ESP_LOGI(TAG,"EEPROM DUMP BEGIN | order=physical slots; sort by session/seq | bound=%lu",
                     static_cast<unsigned long>(dumpMaxSequence));
            FlightRecorder::printCsvHeader();
        }
        if(dumpSlot<FlightRecorder::kSlots) {
            JournalRecord r; const auto err=dataLogger.readSlot(dumpSlot,&r);
            if(err==ESP_OK && (r.kind==JournalKind::Legacy || static_cast<int32_t>(r.sequence-dumpMaxSequence)<=0)) {
                FlightRecorder::printCsv(dumpSlot,r); ++dumped;
            } else ++dumpSkipped;
            if(++dumpSlot==FlightRecorder::kSlots)
                ESP_LOGI(TAG,"EEPROM DUMP END | rows=%lu | empty/bad/newer/read-error=%lu",
                         static_cast<unsigned long>(dumped),static_cast<unsigned long>(dumpSkipped));
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void telemetryTask(void *)
{
    PowerReading powerReading = {};
    GpsFix gpsFix = {};
    GpsFix lastPosition = {};
    uint32_t lastPositionAt=0;
    bool havePosition=false, firstFixQueued=false;
    bool crashQueued = false;
    float ambientLux = -1.0F;
    uint32_t lightDuty = 0;
    TickType_t lastMonitor = xTaskGetTickCount() - pdMS_TO_TICKS(kMonitorPeriodMs);

    for (;;) {
        TelemetrySnapshot snapshot = {};
        const BaseType_t received = xQueueReceive(
            telemetryQueue, &snapshot, pdMS_TO_TICKS(100));
        LightSnapshot light = {};
        if (lightQueue != nullptr && xQueuePeek(lightQueue, &light, 0) == pdPASS) {
            ambientLux = light.ambientLux;
            lightDuty = light.duty;
        }
        VehicleClock::poll();
        // Drain UART between snapshots (normally every 100 ms).
        if (gpsTrackerReadyForTelemetry) {
            const esp_err_t gpsErr = gpsTracker.readFix(&gpsFix);
            VehicleClock::offerGps(gpsTracker.utcSeconds());
            if (gpsErr != ESP_OK && gpsErr != ESP_ERR_NOT_FOUND) {
                gpsFix = {};
            }
        }

        if (received != pdPASS) continue;
        const GpsDiagnostics gpsDiagnostics = gpsTracker.diagnostics();
        StorageSnapshot storage = {};
        const bool storageFresh = storageStatusQueue != nullptr &&
            xQueuePeek(storageStatusQueue, &storage, 0) == pdPASS &&
            static_cast<TickType_t>(xTaskGetTickCount() - storage.sampledAt) <= pdMS_TO_TICKS(2500);
        powerReading = storage.power;
        const bool powerValid = storageFresh && storage.powerValid;
        BatteryTelemetry battery;
        battery.wholePackCurrent = DEMO_BATTERY_CURRENT_MEASURES_WHOLE_PACK != 0;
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
        // Live telemetry uses NaN; the journal encodes explicit unknown sentinels.
        record.busVoltageVolts = powerValid ? powerReading.busVoltageVolts : std::numeric_limits<float>::quiet_NaN();
        record.currentMilliamps = powerValid ? powerReading.currentMilliamps : std::numeric_limits<float>::quiet_NaN();
        record.gps = gpsFix;

        const uint32_t observedMs=static_cast<uint32_t>(xTaskGetTickCount()*portTICK_PERIOD_MS);
        if(gpsFix.valid) {
            const uint32_t age=gpsTracker.fixAgeMs();
            if(age!=UINT32_MAX) {lastPosition=gpsFix; lastPositionAt=observedMs-age; havePosition=true;}
        }
        JournalRecord journal;
        journal.uptimeMs=snapshot.uptimeMilliseconds;
        journal=journalControl(snapshot,journal);
        // Timestamp the assembled observation; event records retain their control timestamp.
        journal.uptimeMs=observedMs;
        journal.utcSeconds=VehicleClock::now();
        if(powerValid) {
            journal.flags|=J_POWER; journal.voltage=record.busVoltageVolts; journal.currentMa=record.currentMilliamps;
            journal.sourceAgeMs=static_cast<uint16_t>(std::min<uint32_t>(
                (xTaskGetTickCount()-storage.sampledAt)*portTICK_PERIOD_MS,UINT16_MAX-1U));
        }
        if(havePosition) {
            journal.flags|=J_POSITION; journal.latitude=lastPosition.latitudeDegrees; journal.longitude=lastPosition.longitudeDegrees;
            journal.gpsAgeMs=observedMs-lastPositionAt;
            journal.satellites=static_cast<uint8_t>(std::min<uint32_t>(lastPosition.satellitesInView,255U));
            if(gpsFix.valid && journal.gpsAgeMs<5000) {journal.flags|=J_GPS; journal.speedMps=gpsFix.speedMetersPerSecond;}
        }
        const bool journalLightFresh=lightQueue && (xTaskGetTickCount()-light.sampledAt)<=pdMS_TO_TICKS(500);
        if(journalLightFresh && light.outputValid) journal.flags|=J_LIGHT;
        if(journalLightFresh && light.faultBlink) journal.flags|=J_BLINK;
        journal.lux=journalLightFresh && ambientLux>=0 ? ambientLux : NAN;
        journal.lightDuty=static_cast<uint8_t>(lightDuty);
        if(!firstFixQueued && (journal.flags&J_GPS)) {
            JournalRecord event=journal; event.kind=JournalKind::FirstFix;
            firstFixQueued=queueJournalEvent(event);
        }

        // The crash bit remains latched in every control snapshot until reset.
        if (snapshot.crashEvent && !crashQueued && crashQueue != nullptr) {
            crashQueued = xQueueSend(crashQueue, &gpsFix, 0) == pdPASS;
        }
        const bool eepromWriteOk = storageFresh && storage.writeOk;
        if (storageQueue != nullptr) xQueueOverwrite(storageQueue, &journal);
        if (networkQueue != nullptr) {
            LightingTelemetry lighting = {};
            const bool lightFresh = lightQueue != nullptr &&
                static_cast<TickType_t>(xTaskGetTickCount() - light.sampledAt) <= pdMS_TO_TICKS(500);
            lighting.outputValid = lightFresh && light.outputValid;
            lighting.ambientLux = lightFresh ? ambientLux : -1.0F;
            lighting.dutyPercent = lightDuty;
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
        const char *eepromStatus = !dataLoggerReadyForTelemetry ? "MISSING"
                                                                : (eepromWriteOk ? "OK" : "WRITE_ERROR");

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
        if (crashDetectorReadyForTelemetry && snapshot.rollValid && snapshot.state != ControlState::Fault) {
            MONITOR_LOGI("MPU6050 OK | tilt=%.0f deg", static_cast<double>(record.tiltDegrees));
        } else {
            MONITOR_LOGI("MPU6050 %s", !crashDetectorReadyForTelemetry ? "MISSING" :
                     snapshot.state == ControlState::Fault ? "PAUSED_FAULT" : "RECOVERING");
        }
        if (std::isfinite(ambientLux) && ambientLux >= 0.0F) {
            MONITOR_LOGI("BH1750  OK | lux=%.0f", static_cast<double>(ambientLux));
        } else {
            MONITOR_LOGI("BH1750  UNAVAILABLE");
        }
        MONITOR_LOGI("LIGHT   %s | duty=%lu%%",
                 snapshot.state == ControlState::Fault ? "BLINK" :
                 (lightDuty > 0U ? "ON" : "OFF"),
                 static_cast<unsigned long>(lightDuty));
        MONITOR_LOGI("EEPROM  %s", eepromStatus);
        if (powerValid) {
            MONITOR_LOGI("INA219  OK | %.2f V | %.0f mA",
                     static_cast<double>(record.busVoltageVolts),
                     static_cast<double>(record.currentMilliamps));
        } else if (powerMonitorReadyForTelemetry) {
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
                 static_cast<double>(DEMO_SERVO_MIN_PULSE_US + snapshot.servoDegrees / 180.0F *
                     (DEMO_SERVO_MAX_PULSE_US - DEMO_SERVO_MIN_PULSE_US)));

        ESP_LOGD(TAG, "GPS UART status=%s | RX=%lu B | NMEA_OK=%lu | rejected=%lu | rx_age=%ld ms | nmea_age=%ld ms",
                 gpsStatusName(gpsDiagnostics.status),
                 static_cast<unsigned long>(gpsDiagnostics.receivedBytes),
                 static_cast<unsigned long>(gpsDiagnostics.validSentences),
                 static_cast<unsigned long>(gpsDiagnostics.rejectedSentences),
                 static_cast<long>(gpsDiagnostics.rxAgeMs),
                 static_cast<long>(gpsDiagnostics.nmeaAgeMs));
        if (record.gps.valid) {
            MONITOR_LOGI("GPS     FIX | sat=%lu | lat=%.6f | lon=%.6f",
                     static_cast<unsigned long>(record.gps.satellitesInView),
                     record.gps.latitudeDegrees,
                     record.gps.longitudeDegrees);
        } else {
            MONITOR_LOGI("GPS     %s | sat=%lu", gpsStatusName(gpsDiagnostics.status),
                     static_cast<unsigned long>(record.gps.satellitesInView));
        }
        if (record.gps.valid && std::isfinite(record.gps.speedMetersPerSecond)) {
            MONITOR_LOGI("SPEED   %.1f km/h | GPS", static_cast<double>(record.gps.speedMetersPerSecond * 3.6F));
        } else {
            MONITOR_LOGI("SPEED   -- | GPS no fix");
        }

        std::printf("\n");
    }
}

// Giới hạn tốc độ thay đổi PWM từ current đến target; đơn vị là phần nghìn
// (1000 tương ứng 100%). Kết quả là duty cho một chu kỳ điều khiển tiếp theo.
uint32_t rampDuty(uint32_t current, uint32_t target)
{
    // Duty is in permille: increase by at most 1% or decrease by 2% per cycle.
    target = std::min<uint32_t>(target, 1000U);
    if (target > current) return current + std::min<uint32_t>(target - current, 10U);
    return current - std::min<uint32_t>(current - target, 20U);
}

// Tác vụ điều khiển chính: đọc tay ga, lọc và điều chỉnh PWM, điều khiển relay
// theo trạng thái khởi động. Khi phát hiện lỗi an toàn, yêu cầu dừng motor;
// tác vụ cũng phối hợp với các thành phần cảm biến và gửi trạng thái giám sát.
void controlTask(void *)
{
    const TickType_t relaySettle = pdMS_TO_TICKS(100);

    ControlState state = ControlState::Locked;

    bool relayOn = false;
    uint32_t duty = 0;
    float filteredThrottle = 0.0F;
    float lastTiltDegrees = 0.0F;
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
    const bool crashDetectorReady = (err == ESP_OK) && crashDetector.isAvailable();
    if (!crashDetectorReady) {
        const esp_err_t missingCause = err == ESP_OK ? ESP_ERR_NOT_FOUND : err;
        ESP_LOGW(TAG, "MPU6050 unavailable: %s", esp_err_to_name(missingCause));
        triggerSafetyFault("MPU6050 required but unavailable", missingCause);
    }

    err = powerMonitor.initialize();
    const bool powerMonitorReady = (err == ESP_OK);
    if (!powerMonitorReady) {
        ESP_LOGW(TAG, "INA219 unavailable: %s", esp_err_to_name(err));
    }

    err = gpsTracker.initialize();
    const bool gpsTrackerReady = (err == ESP_OK);
    if (!gpsTrackerReady) {
        ESP_LOGW(TAG, "NEO-6M unavailable: %s", esp_err_to_name(err));
    }

    err = dataLogger.initialize();
    const bool dataLoggerReady = (err == ESP_OK);
    if (!dataLoggerReady) {
        ESP_LOGW(TAG, "AT24C512N unavailable: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG,"EEPROM restored | next session=%lu | last seq=%lu | pre=%s",
                 static_cast<unsigned long>(dataLogger.session()),static_cast<unsigned long>(dataLogger.sequence()),
                 dataLogger.frozen()?"FROZEN":"RECORDING");
    }

    crashDetectorReadyForTelemetry = crashDetectorReady;
    powerMonitorReadyForTelemetry = powerMonitorReady;
    gpsTrackerReadyForTelemetry = gpsTrackerReady;
    dataLoggerReadyForTelemetry = dataLoggerReady;

    // Publish all initialization flags before starting their consumer tasks.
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
    TickType_t lastLog = lastWake;
    TickType_t lastServoUpdate = lastWake;
    bool crashEventLatched = false;
    ControlState lastReportedState = ControlState::Locked;

    for (;;) {
        const TickType_t now = xTaskGetTickCount();
        float tiltDegrees = lastTiltDegrees;
        bool crashDetected = false;

        // A latched fault pauses MPU traffic until reset instead of hammering a failed bus.
        err = (!crashDetectorReady || state == ControlState::Fault)
            ? ESP_ERR_INVALID_STATE :
            crashDetector.update(&tiltDegrees, &crashDetected);
        const bool tiltValid = err == ESP_OK && crashDetector.isAvailable();
        bool rollValid = tiltValid;
        const float rollDegrees = rollValid ? crashDetector.rollDegrees() : 0.0F;
        if (crashDetectorReady && state != ControlState::Fault) {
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
                // Even a single good sample is not enough to resume servo tracking.
                rollValid = false;
            } else if (state == ControlState::SensorWait) {
                state = ControlState::Locked;
                ESP_LOGI(TAG, "MPU RECOVERED: return throttle <=2%% to re-arm immediately");
            }
        }
        if (err == ESP_OK) {
            lastTiltDegrees = tiltDegrees;
            if (crashDetected) {
                if (!crashEventLatched) {
                    crashEventLatched = true;
                }
                triggerSafetyFault("Crash detected (Tilt >= 60 deg)", ESP_ERR_INVALID_STATE);
            }
        }

        int raw = 0;
        uint32_t throttle = 0;
        err = motor.readThrottlePercent(&throttle, &raw);
        if (err != ESP_OK) {
            triggerSafetyFault("throttle ADC", err);
            throttle = 0;
        } else if (kInvertThrottleDirection) {
            throttle = (throttle <= 100U) ? (100U - throttle) : 0U;
            int bounded = raw < DEMO_THROTTLE_ADC_MIN ? DEMO_THROTTLE_ADC_MIN :
                          raw > DEMO_THROTTLE_ADC_MAX ? DEMO_THROTTLE_ADC_MAX : raw;
            raw = DEMO_THROTTLE_ADC_MAX - (bounded - DEMO_THROTTLE_ADC_MIN);
        }

        if (state != ControlState::Fault && state != ControlState::SensorWait) {
            if (throttle <= kZeroThrottle) {
                // Stop on the first valid low-throttle sample, bypassing the ramp.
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
                const int boundedRaw = raw < DEMO_THROTTLE_ADC_MIN ? DEMO_THROTTLE_ADC_MIN :
                                       raw > DEMO_THROTTLE_ADC_MAX ? DEMO_THROTTLE_ADC_MAX : raw;
                const float target = (boundedRaw - DEMO_THROTTLE_ADC_MIN) * 1000.0F /
                                     (DEMO_THROTTLE_ADC_MAX - DEMO_THROTTLE_ADC_MIN);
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

        // Retry safe outputs if an earlier stop API failed. Never re-enable here.
        if (state == ControlState::Fault) {
            motor.setMotorDutyPercent(0);
            motor.setMotorPowerEnabled(false);
            duty = 0;
            relayOn = false;
            filteredThrottle = 0;
            rollValid = false;
        }

        // Servo shares the control task's MPU sample, never reads I2C1 or waits on MQTT.
        const TickType_t servoNow = xTaskGetTickCount();
        if (headlightServo.isReady()) {
            const esp_err_t servoErr = headlightServo.update(
                rollDegrees, rollValid, safetyFault.load(),
                static_cast<uint32_t>(static_cast<TickType_t>(servoNow - lastServoUpdate) * portTICK_PERIOD_MS));
            if (servoErr != ESP_OK) ESP_LOGW(TAG, "Servo PWM stopped after error: %s", esp_err_to_name(servoErr));
        }
        lastServoUpdate = servoNow;

        // Live state every 200 ms, or immediately on a control-state transition.
        if (state != lastReportedState ||
            static_cast<TickType_t>(now - lastLog) >= pdMS_TO_TICKS(kTelemetryPeriodMs)) {
            {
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
                if(telemetryQueue) xQueueOverwrite(telemetryQueue, &snapshot);
                if(state!=lastReportedState) {
                    JournalRecord context;
                    if(storageQueue) xQueuePeek(storageQueue,&context,0);
                    JournalRecord event=journalControl(snapshot,context);
                    event.kind=state==ControlState::Running ? JournalKind::Start :
                        state==ControlState::SensorWait ? JournalKind::MpuLost :
                        state==ControlState::Fault ? (crashEventLatched ? JournalKind::Crash : JournalKind::Fault) :
                        lastReportedState==ControlState::SensorWait ? JournalKind::Recovered : JournalKind::StateChange;
                    queueJournalEvent(event);
                }
            }
            lastLog = now;
            lastReportedState = state;
        }

        // Skip missed periods; do not issue burst I2C reads to catch up after a timeout.
        const TickType_t period = pdMS_TO_TICKS(kControlPeriodMs);
        if (static_cast<TickType_t>(xTaskGetTickCount() - lastWake) >= period)
            lastWake = xTaskGetTickCount();
        vTaskDelayUntil(&lastWake, period);
    }
}

} // namespace

extern "C" void app_main(void)
{
    const auto nvsErr=nvs_flash_init();
    if(nvsErr!=ESP_OK) ESP_LOGW(TAG,"NVS initialization failed: %s; stored battery state unavailable",esp_err_to_name(nvsErr));
    batteryCommands=xQueueCreate(8,sizeof(uint8_t));
#if CONFIG_FREERTOS_UNICORE
    constexpr BaseType_t controlCore = 0;
#else
    constexpr BaseType_t controlCore = 1;
#endif
    if (xTaskCreatePinnedToCore(controlTask, "vehicle_control", 6144, nullptr, 5, nullptr, controlCore) != pdPASS) {
        ESP_LOGE(TAG, "Could not create vehicle control task!");
    }
}
