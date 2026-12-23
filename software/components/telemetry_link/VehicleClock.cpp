#include "VehicleClock.h"
#include <atomic>
#include <ctime>
#include <sys/time.h>
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_log.h"

namespace {
std::atomic<bool> synchronized{false};
std::atomic<int32_t> lastNtp{-1};
std::atomic<int32_t> ntpStartedAt{-1};
int32_t lastWaitLog=-1; // Chỉ dùng trong telemetryTask.
int64_t lastGps=-1; // Chỉ dùng trong telemetryTask.
bool started=false; // Chỉ dùng trong vòng sự kiện mạng.
// Chấp nhận giờ UTC từ năm 2024 đến hết năm 2099.
bool isValidUtc(time_t utc) { return utc >= 1704067200LL && utc < 4102444800LL; }

// Xác nhận giờ từ NTP và in giờ Việt Nam ra Monitor.
void onNtp(timeval *tv) {
    if(!isValidUtc(tv->tv_sec)) {
        ESP_LOGW("VehicleClock","NTP returned an out-of-range time; not accepted");
        return;
    }
    lastNtp.store(static_cast<int32_t>(esp_timer_get_time()/1000000));
    synchronized.store(true);
    ESP_LOGI("VehicleClock","UTC synchronized via NTP");
    time_t vietnam=tv->tv_sec+7*3600;
    tm local{}; gmtime_r(&vietnam,&local);
    char stamp[24]; strftime(stamp,sizeof(stamp),"%Y-%m-%d %H:%M:%S",&local);
    ESP_LOGI("VehicleClock","Vietnam time: %s (UTC+7)",stamp);
}
}

// Cấu hình ba máy chủ NTP hoặc khởi động lại sau khi Wi-Fi có IP mới.
void VehicleClock::startNtp() {
    if(started) {
        const auto err=esp_netif_sntp_start();
        if(err!=ESP_OK) ESP_LOGW("VehicleClock","NTP restart after IP failed: %s",esp_err_to_name(err));
        else ESP_LOGI("VehicleClock","NTP restarted after obtaining IP");
        return;
    }
    esp_sntp_config_t config=ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(3,
        ESP_SNTP_SERVER_LIST("pool.ntp.org", "time.cloudflare.com", "time.google.com"));
    config.sync_cb=onNtp;
    const auto err=esp_netif_sntp_init(&config);
    if (err != ESP_OK) {
        ESP_LOGW("VehicleClock","NTP init failed: %s",esp_err_to_name(err));
        return;
    }
    started = true;
    ntpStartedAt.store(static_cast<int32_t>(esp_timer_get_time()/1000000));
    ESP_LOGI("VehicleClock","NTP started: pool.ntp.org; backups: time.cloudflare.com, time.google.com");
}

// Báo chờ NTP theo chu kỳ mà không làm dừng tác vụ giám sát.
void VehicleClock::poll() {
    const int32_t start=ntpStartedAt.load();
    if(start<0 || lastNtp.load()>=0) return;
    const int32_t tick=static_cast<int32_t>(esp_timer_get_time()/1000000);
    if(tick-start<30 || (lastWaitLog>=0 && tick-lastWaitLog<30)) return;
    lastWaitLog=tick;
    ESP_LOGW("VehicleClock","NTP waiting %ld s: no accepted time yet; clock=%s. Check Internet/DNS and UDP 123; SNTP retries automatically",
             static_cast<long>(tick-start),synchronized.load()?"GPS available":"NOT_SYNCED");
}

// Cập nhật đồng hồ bằng GPS khi NTP chưa cung cấp giờ đủ mới.
void VehicleClock::offerGps(uint32_t utc) {
    if(!isValidUtc(utc)) return;
    const int64_t tick=esp_timer_get_time(), ntp=lastNtp.load();
    // Ưu tiên NTP trong một giờ, sau đó GPS có thể cập nhật tối đa mỗi phút.
    if(ntp>=0 && tick/1000000-ntp<3600) return;
    if(lastGps>=0 && tick-lastGps<60000000LL) return;
    timeval tv{static_cast<time_t>(utc),0};
    if(settimeofday(&tv,nullptr)==0) {
        lastGps=tick;
        if(!synchronized.exchange(true)) ESP_LOGI("VehicleClock","UTC synchronized via GPS");
    }
}

// Đọc giờ UTC đã đồng bộ cho Monitor và nhật ký.
uint32_t VehicleClock::now() {
    if(!synchronized.load()) return 0;
    const time_t utc=std::time(nullptr);
    return isValidUtc(utc) ? static_cast<uint32_t>(utc) : 0;
}
