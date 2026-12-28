#include "core/features/game_state_manager.h"
#include "core/game_data_manager.h"
#include "utils/debug.h"

void GameStateManager::FreezeGame(bool enabled) {
	if (isGameFrozen != enabled) {
		GameDataManager::PauseGame(enabled);
		isGameFrozen = enabled;
	}
}


void GameStateManager::FreezeEntities(bool enabled) {
	if (areEntitiesFrozen == enabled) return;

	GameData::WorldChrMan* world = GameDataManager::WorldChrMan.Get();
	if (!world) return;

	GameData::Players* players = world->players;
	if (!players) return;

	if (!players->IsPlayerAlone()) {
		LOG_INFO("Freezing entities in online is disabled");
		return;
	}

	areEntitiesFrozen = enabled;

	GameData::ChrIns* player = players->player0;
	const size_t length = world->GetEntityListLength();

	LOG_INFO("Set FreezeEntity = %d to %zu entities", enabled, length);

	for (size_t i = 0; i < length; ++i) {
		GameData::ChrIns* entity = world->begin[i];
		if (entity && entity != player) {
			FreezeEntity(entity, enabled);
		}
	}
}

void GameStateManager::FreezePlayer(bool enabled) {
	if (isPlayerFrozen == enabled) return;
	isPlayerFrozen = enabled;

	if (GameData::ChrIns* player = GameDataManager::GetPlayer()) {
		FreezeEntity(player, enabled);
	}
}

void GameStateManager::RemoveVignette(bool enabled) {
	GameDataManager::RemoveVignette(enabled);
}

void GameStateManager::RemoveChromaticAberration(bool enabled) {
	GameDataManager::RemoveChromaticAberration(enabled);
}

void GameStateManager::FreezeEntity(GameData::ChrIns* entity, bool enabled) {
	if (!entity) return;

	if (isZeroSpeedFreeze) {
		entity->chrModules->chrBehavior->animationSpeed = !enabled;
	}
	else {
		entity->flags2.noUpdate = enabled;
	}
	entity->flags1.noHit = enabled;
	entity->chrModules->chrData->flags.noDamage = enabled;
	entity->chrModules->chrData->flags.noDead = enabled;
}

void GameStateManager::ConfigureOptions(bool hideHud, bool disableAA, bool disableBlur) {
    std::lock_guard lock(optionsMutex);
    backup.Request(hideHud, disableAA, disableBlur);
    UpdateOptionsLocked();
}

void GameStateManager::UpdateOptions() {
    std::unique_lock lock(optionsMutex, std::try_to_lock);
    if (lock) UpdateOptionsLocked();
}

void GameStateManager::UpdateOptionsLocked() {
    if (!backup.HasWork()) return;
    auto* options = GameDataManager::GameDataMan.address ? GameDataManager::GetOptionData() : nullptr;
    auto* window = GameDataManager::Window.address ? GameDataManager::Window.Get() : nullptr;
    backup.Update(options, window);
}
