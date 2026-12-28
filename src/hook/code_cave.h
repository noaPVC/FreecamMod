#pragma once
#include "core/config/con_var.h"
#include "core/features/scene_sample.h"

class CodeCave {
protected:
    uintptr_t hookAddress = 0;
    uint8_t* originalBytes = nullptr;
    size_t caveSize = 0;

public:
    virtual ~CodeCave() { Unhook(); }

    virtual void SaveOriginalBytes(uintptr_t hkAddress) = 0;
    virtual uintptr_t GetDestinationAddress() = 0;
    bool Hook(uintptr_t hkAddress);
    void Unhook();
};

class DaytimeUpdateCave : public CodeCave {
    bool* isDayTimeFrozen = nullptr;
    bool* isCycleWeatherTime = nullptr;
    int* cycleSpeed = nullptr;

    ConVar<bool> isFreecamOnly{ "features_work_only_in_freecam", "cycle_weather_time", true };

public:
    bool IsFreecamOnly() const { return isFreecamOnly; }
    Flight::Day ObserveDay() const {
        return isCycleWeatherTime && cycleSpeed
            ? Flight::Day{true, IsCycleWeatherTime(), std::atomic_ref(*cycleSpeed).load()}
            : Flight::Day{};
    }
    void SetCycleSpeed(int speed) {
        if (cycleSpeed) std::atomic_ref(*cycleSpeed).store(speed);
    }

    void ToggleCycleWeatherTime(const char* source);

    bool IsCycleWeatherTime() const { return isCycleWeatherTime && std::atomic_ref(*isCycleWeatherTime).load(); }
    void DisableCycleWeatherTime() {
        if (isCycleWeatherTime && std::atomic_ref(*isCycleWeatherTime).exchange(false))
            LOG_INFO("lighting.cycle source=freecam_off requested=0");
    }

    void SaveOriginalBytes(uintptr_t hkAddress) override;
    uintptr_t GetDestinationAddress() override;
};
