#pragma once
#include <cstdint>
#include <array>
#include <optional>
#include <string>

#include "core/events.h"
#include "core/input/action_type.h"
#include "core/input/input.h"
#include "utils/types.h"

class Action {
public:
	using Keys = Input::Keys;

private:
	ActionType type;
	Keys keysRequired;
	Keys keysRestricted;

public:
	Action(ActionType type, const Keys& keysRequired, const Keys& keysRestricted = {})
		: type(type), keysRequired(keysRequired), keysRestricted(keysRestricted) {	}

	ActionType GetType() const { return type; }
	const Keys& GetRequiredKeys() const { return keysRequired; }
	const Keys& GetRestrictedKeys() const { return keysRestricted; }
	const char* GetName() const { return ActionTypeName[static_cast<int8_t>(type)]; }

	static bool IsModifier(int key) {
		return key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU;
	}

	bool IsPressed(const Input& input) const {
		if (keysRequired.empty() && keysRestricted.empty()) return false;
		for (int key : keysRequired) {
			if (!input.IsPressed(key)) return false;
		}
		for (int key : keysRestricted) {
			if (input.IsPressed(key)) return false;
		}
		return true;
	}

	bool IsJustPressed(const Input& input) const {
		if (keysRequired.empty() && keysRestricted.empty()) return false;
		bool anyJustPressed = false;
		for (int key : keysRequired) {
			if (!input.IsPressed(key)) return false;
			if (input.IsJustPressed(key)) anyJustPressed = true;
		}
		for (int key : keysRestricted) {
			if (input.IsPressed(key)) return false;
		}
		return anyJustPressed;
	}

private:
	static inline const char* ActionTypeName[] = {
		#define X(name) #name,
		ACTION_TYPES
		#undef X
		"Count"
	};
};

class ActionManager {
	std::array<std::optional<Action>, static_cast<size_t>(ActionType::Count)> actions{};

	Input& input;

public:
	ActionManager(Input& input) : input(input) {}
    void PublishGamepad(uint64_t layout) { input.BindGamepad(layout); }

	bool IsPressed(ActionType actionType) const {
		const auto& action = actions[static_cast<size_t>(actionType)];
		return action.has_value() && action->IsPressed(input);
	}

	bool IsJustPressed(ActionType actionType) const {
		const auto& action = actions[static_cast<size_t>(actionType)];
		return action.has_value() && action->IsJustPressed(input);
	}

	void BindAction(const Action& action) {
		actions[static_cast<size_t>(action.GetType())] = action;
	}

	void PublishCommands(const char* rollIssue, const char* cycleIssue, const char* markIssue) {
		using enum ActionType;
		input.BindCommands(*GetAction(ToggleFreeze), *GetAction(CycleFreezeTarget),
			*GetAction(ResetSettings), *GetAction(ResetRoll), rollIssue, cycleIssue,
			&*GetAction(MarkVisibility), markIssue, &*GetAction(ToggleMenu), &*GetAction(Toggle));
	}

	const std::optional<Action>& GetAction(ActionType type) const {
		return actions[static_cast<size_t>(type)];
	}
};
