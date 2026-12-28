#pragma once
#include <atomic>
#include <mutex>
#include "core/config/con_var.h"
#include "core/game_data/game_data.h"
#include "core/settings_backup.h"

class GameStateManager {
	std::atomic<bool> isGameFrozen{false};
	std::atomic<bool> areEntitiesFrozen{false};
	std::atomic<bool> isPlayerFrozen{false};

	ConVar<bool> isZeroSpeedFreeze{ "hidden", "freeze_by_setting_zero_speed", false };

public:
	void FreezeGame(bool enabled);
	void FreezeEntities(bool enabled);
	void FreezePlayer(bool enabled);
	void RemoveVignette(bool enabled);
	void RemoveChromaticAberration(bool enabled);

	bool IsGameFrozen() const { return isGameFrozen; }
	bool AreEntitesFrozen() const { return areEntitiesFrozen; }
	bool IsPlayerFrozen() const { return isPlayerFrozen; }

private:
	void FreezeEntity(GameData::ChrIns* entity, bool enabled);

    std::mutex optionsMutex;
    SettingsBackup backup;
    void UpdateOptionsLocked();

public:
    void InitializeOptions(const std::filesystem::path& directory) { backup.Initialize(directory); }
    void PumpOptionRetry() { backup.Pump(); }
    void FinishOptionRetry() {
        std::lock_guard lock(optionsMutex);
        backup.Shutdown();
    }
    void ConfigureOptions(bool hideHud, bool disableAA, bool disableBlur);
    void UpdateOptions();
};
