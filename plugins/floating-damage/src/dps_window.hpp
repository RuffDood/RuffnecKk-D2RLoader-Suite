#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>

namespace FloatingDamage {

// The life that monsters lost in the last seconds, for the DPS counter. Every
// loss counts once, hits and damage over time alike. UI thread only.
class DpsWindow {
public:
    void Add(int amount) {
        if (amount <= 0) return;
        samples_.push_back({amount, 0.0f});
        life_ += amount;
    }

    void Advance(float dt, float windowSeconds) {
        for (auto& sample : samples_) sample.age += (std::max)(0.0f, dt);
        while (!samples_.empty() && samples_.front().age > windowSeconds) {
            life_ -= samples_.front().amount;
            samples_.pop_front();
        }
    }

    std::int64_t Life() const noexcept { return life_; }
    std::int64_t PerSecond(float windowSeconds) const noexcept {
        return static_cast<std::int64_t>(
            static_cast<double>(life_) / windowSeconds + 0.5);
    }
    bool Empty() const noexcept { return samples_.empty(); }
    void Clear() noexcept {
        samples_.clear();
        life_ = 0;
    }

private:
    struct Sample {
        int amount;
        float age;
    };
    std::deque<Sample> samples_;
    std::int64_t life_{};
};

} // namespace FloatingDamage
