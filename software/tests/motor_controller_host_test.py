"""Test the real motor controller with simulated ESP-IDF drivers.

Run: python tests/motor_controller_host_test.py [path-to-native-g++]
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HEADERS = {
    "esp_err.h": """#pragma once
using esp_err_t = int;
constexpr int ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_INVALID_ARG = 1, ESP_ERR_INVALID_STATE = 2;
""",
    "BoardConfig.h": """#pragma once
#define DEMO_PWM_RESOLUTION_BITS 10
#define DEMO_PWM_FREQUENCY_HZ 5000
#define DEMO_THROTTLE_ADC_MIN 100
#define DEMO_THROTTLE_ADC_MAX 3100
#define DEMO_THROTTLE_ADC_CHANNEL 5
#define DEMO_RELAY_GPIO 26
#define DEMO_MOTOR_PWM_GPIO 32
#define DEMO_RELAY_ACTIVE_LEVEL 0
""",
    "driver/gpio.h": """#pragma once
#include <cstdint>
constexpr int GPIO_MODE_OUTPUT = 1;
int gpio_set_level(int, uint32_t);
int gpio_set_direction(int, int);
""",
    "driver/ledc.h": """#pragma once
#include <cstdint>
using ledc_timer_bit_t = int;
constexpr int LEDC_LOW_SPEED_MODE=0, LEDC_TIMER_0=0, LEDC_CHANNEL_0=0,
    LEDC_AUTO_CLK=0, LEDC_INTR_DISABLE=0;
struct ledc_timer_config_t { int speed_mode, duty_resolution, timer_num; uint32_t freq_hz; int clk_cfg; };
struct ledc_channel_config_t { int gpio_num, speed_mode, channel, intr_type, timer_sel; uint32_t duty, hpoint; };
int ledc_timer_config(const ledc_timer_config_t*);
int ledc_channel_config(const ledc_channel_config_t*);
int ledc_set_duty(int, int, uint32_t);
int ledc_update_duty(int, int);
""",
    "esp_adc/adc_oneshot.h": """#pragma once
using adc_oneshot_unit_handle_t = void*;
constexpr int ADC_UNIT_1=1, ADC_ULP_MODE_DISABLE=0, ADC_ATTEN_DB_12=12, ADC_BITWIDTH_DEFAULT=0;
struct adc_oneshot_unit_init_cfg_t { int unit_id, ulp_mode; };
struct adc_oneshot_chan_cfg_t { int atten, bitwidth; };
int adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t*, adc_oneshot_unit_handle_t*);
int adc_oneshot_config_channel(adc_oneshot_unit_handle_t, int, const adc_oneshot_chan_cfg_t*);
int adc_oneshot_read(adc_oneshot_unit_handle_t, int, int*);
""",
}
HARNESS = r'''
#include "MotorController.h"
#include "BoardConfig.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include <cassert>
#include <cstdio>
#include <vector>

enum Step { LEVEL=1, DIRECTION, ADC_NEW, ADC_CONFIG, TIMER, CHANNEL, READ, SET_DUTY, UPDATE };
static std::vector<int> steps;
static int failStep=0, sample=0;
static uint32_t level=99, duty=9999;
static int result(int step) { steps.push_back(step); return failStep==step ? ESP_FAIL : ESP_OK; }
int gpio_set_level(int pin, uint32_t value) {
    assert(pin==DEMO_RELAY_GPIO); level=value; return result(LEVEL);
}
int gpio_set_direction(int pin, int mode) {
    assert(pin==DEMO_RELAY_GPIO && mode==GPIO_MODE_OUTPUT); return result(DIRECTION);
}
int adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *cfg, adc_oneshot_unit_handle_t *handle) {
    assert(cfg->unit_id==ADC_UNIT_1 && cfg->ulp_mode==ADC_ULP_MODE_DISABLE);
    int err=result(ADC_NEW); if (err==ESP_OK) *handle=reinterpret_cast<void*>(1); return err;
}
int adc_oneshot_config_channel(adc_oneshot_unit_handle_t handle, int channel, const adc_oneshot_chan_cfg_t *cfg) {
    assert(handle && channel==DEMO_THROTTLE_ADC_CHANNEL && cfg->atten==ADC_ATTEN_DB_12);
    return result(ADC_CONFIG);
}
int adc_oneshot_read(adc_oneshot_unit_handle_t handle, int channel, int *out) {
    assert(handle && channel==DEMO_THROTTLE_ADC_CHANNEL);
    int err=result(READ); if (err==ESP_OK) *out=sample; return err;
}
int ledc_timer_config(const ledc_timer_config_t *cfg) {
    assert(cfg->speed_mode==LEDC_LOW_SPEED_MODE && cfg->timer_num==LEDC_TIMER_0);
    assert(cfg->duty_resolution==10 && cfg->freq_hz==5000); return result(TIMER);
}
int ledc_channel_config(const ledc_channel_config_t *cfg) {
    assert(cfg->gpio_num==DEMO_MOTOR_PWM_GPIO && cfg->channel==LEDC_CHANNEL_0);
    assert(cfg->timer_sel==LEDC_TIMER_0 && cfg->duty==0); return result(CHANNEL);
}
int ledc_set_duty(int mode, int channel, uint32_t value) {
    assert(mode==LEDC_LOW_SPEED_MODE && channel==LEDC_CHANNEL_0); duty=value; return result(SET_DUTY);
}
int ledc_update_duty(int mode, int channel) {
    assert(mode==LEDC_LOW_SPEED_MODE && channel==LEDC_CHANNEL_0); return result(UPDATE);
}
int main() {
    MotorController uninitialized;
    uint32_t percent=77;
    assert(uninitialized.readThrottlePercent(nullptr)==ESP_ERR_INVALID_ARG);
    assert(uninitialized.readThrottlePercent(&percent)==ESP_ERR_INVALID_STATE);
    assert(steps.empty());

    for (int failure=LEVEL; failure<=CHANNEL; ++failure) {
        MotorController motor; steps.clear(); failStep=failure;
        assert(motor.initialize()==ESP_FAIL);
        assert(steps.size()==static_cast<size_t>(failure) && steps.back()==failure);
        assert(steps.front()==LEVEL && level==1); // relay off before GPIO becomes output
    }
    failStep=0; steps.clear(); MotorController motor;
    assert(motor.initialize()==ESP_OK);
    assert((steps==std::vector<int>{LEVEL,DIRECTION,ADC_NEW,ADC_CONFIG,TIMER,CHANNEL}));
    assert(motor.setMotorPowerEnabled(true)==ESP_OK && level==0);
    assert(motor.setMotorPowerEnabled(false)==ESP_OK && level==1);
    failStep=LEVEL; assert(motor.setMotorPowerEnabled(false)==ESP_FAIL); failStep=0;

    struct Case { int input; uint32_t expected; };
    for (const Case c : {Case{-1,0}, {100,0}, {1600,50}, {3099,99}, {3100,100}, {4095,100}}) {
        sample=c.input; int raw=-10; percent=123;
        assert(motor.readThrottlePercent(&percent,&raw)==ESP_OK && percent==c.expected && raw==c.input);
    }
    sample=1600; assert(motor.readThrottlePercent(&percent)==ESP_OK && percent==50);
    failStep=READ; percent=77; int raw=88;
    assert(motor.readThrottlePercent(&percent,&raw)==ESP_FAIL && percent==77 && raw==88);
    failStep=0;

    for (const auto c : {Case{0,0}, {50,511}, {100,1023}}) {
        steps.clear(); assert(motor.setMotorDutyPercent(c.input)==ESP_OK && duty==c.expected);
        assert((steps==std::vector<int>{SET_DUTY,UPDATE}));
    }
    for (const auto c : {Case{0,0}, {1,1}, {500,512}, {1000,1023}}) {
        steps.clear(); assert(motor.setMotorDutyPermille(c.input)==ESP_OK && duty==c.expected);
        assert((steps==std::vector<int>{SET_DUTY,UPDATE}));
    }
    steps.clear(); assert(motor.setMotorDutyPercent(101)==ESP_ERR_INVALID_ARG);
    assert(motor.setMotorDutyPermille(1001)==ESP_ERR_INVALID_ARG && steps.empty());
    failStep=SET_DUTY; assert(motor.setMotorDutyPercent(20)==ESP_FAIL);
    assert((steps==std::vector<int>{SET_DUTY}));
    steps.clear(); assert(motor.setMotorDutyPermille(200)==ESP_FAIL);
    assert((steps==std::vector<int>{SET_DUTY}));
    failStep=UPDATE; steps.clear(); assert(motor.setMotorDutyPercent(20)==ESP_FAIL);
    steps.clear(); assert(motor.setMotorDutyPermille(200)==ESP_FAIL);
    assert((steps==std::vector<int>{SET_DUTY,UPDATE}));
    std::puts("PASS: motor ADC, PWM, relay and error handling");
}
'''


def main():
    compiler = sys.argv[1] if len(sys.argv) > 1 else shutil.which("g++")
    if not compiler:
        raise SystemExit("Native g++ not found; pass its path as an argument")
    with tempfile.TemporaryDirectory() as tmp:
        tmpdir = Path(tmp)
        for name, contents in HEADERS.items():
            path = tmpdir / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(contents, encoding="utf-8")
        harness = tmpdir / "motor_test.cpp"
        harness.write_text(HARNESS, encoding="utf-8")
        executable = tmpdir / "motor_test.exe"
        subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        "-I", str(tmpdir), "-I", str(ROOT / "components/motor_controller/include"),
                        str(ROOT / "components/motor_controller/MotorController.cpp"),
                        str(harness), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    main()
