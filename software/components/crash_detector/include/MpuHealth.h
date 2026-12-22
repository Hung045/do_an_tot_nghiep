#pragma once
#include <cstdint>

// Theo dõi lỗi và phục hồi MPU để vòng điều khiển giữ motor dừng khi cần.
class MpuHealth {
public:
    // Các trạng thái MPU gồm hoạt động, chờ phục hồi và lỗi chốt.
    enum class State { Healthy, Recovering, Fault };
    // Cập nhật trạng thái theo mẫu mới và thời gian kể từ khi đọc lỗi.
    State update(bool valid, uint32_t nowMs)
    {
        if (state_ == State::Fault) return state_;
        if (state_ == State::Healthy) {
            if (valid) return state_;
            state_ = State::Recovering;
            failedAt_ = nowMs;
        }
        if (static_cast<uint32_t>(nowMs - failedAt_) >= 200U) {
            state_ = State::Fault;
            return state_;
        }
        if (!valid) {
            goodSamples_ = 0;
        } else {
            if (goodSamples_ == 0) goodSince_ = nowMs;
            if (goodSamples_ < 3) ++goodSamples_;
            if (goodSamples_ >= 3 && static_cast<uint32_t>(nowMs - goodSince_) >= 40U)
                state_ = State::Healthy;
        }
        return state_;
    }
private:
    State state_ = State::Healthy;
    uint32_t failedAt_ = 0;
    uint32_t goodSince_ = 0;
    unsigned goodSamples_ = 0;
};
