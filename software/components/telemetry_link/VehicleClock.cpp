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
int64_t lastGps=-1; // Only accessed by telemetryTask.
bool started=false; // Only accessed by the network event loop.
bool valid(time_t utc) {return utc>=1704067200LL && utc<4102444800LL;}
void onNtp(timeval *tv) {
    if(!valid(tv->tv_sec)) return;
    lastNtp.store(static_cast<int32_t>(esp_timer_get_time()/1000000));
    synchronized.store(true);
    ESP_LOGI("VehicleClock","UTC synchronized via NTP");
}
}
void VehicleClock::startNtp() {
    if(started) return;
    esp_sntp_config_t config=ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    config.sync_cb=onNtp;
    const auto err=esp_netif_sntp_init(&config);
    started=err==ESP_OK;
    if(!started) ESP_LOGW("VehicleClock","NTP init failed: %s",esp_err_to_name(err));
}
void VehicleClock::offerGps(uint32_t utc) {
    if(!valid(utc)) return;
    const int64_t tick=esp_timer_get_time(), ntp=lastNtp.load();
    // Prefer NTP for one hour after a successful update; otherwise GPS refreshes
    // at most once per minute. Without either source the system clock holds over.
    if(ntp>=0 && tick/1000000-ntp<3600) return;
    if(lastGps>=0 && tick-lastGps<60000000LL) return;
    timeval tv{static_cast<time_t>(utc),0};
    if(settimeofday(&tv,nullptr)==0) {
        lastGps=tick;
        if(!synchronized.exchange(true)) ESP_LOGI("VehicleClock","UTC synchronized via GPS");
    }
}
uint32_t VehicleClock::now() {
    if(!synchronized.load()) return 0;
    const time_t utc=std::time(nullptr);
    return valid(utc) ? static_cast<uint32_t>(utc) : 0;
}
