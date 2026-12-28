#include "config.h"
#include "build_info.h"

#include <cctype>
#include <stdio.h>
#include <string_view>

#include "core/config/con_var.h"
#include "utils/math.h"

bool Config::Initialize(HMODULE hModule, ActionManager& actionMgr) {
    if (!ValidateKeybindOrder()) return false;
    if (!findDllPath(hModule)) return false;

    modDirectoryPath = dllPath / modDirectoryName;
    configFilePath = modDirectoryPath / configFileName;

    std::filesystem::create_directories(modDirectoryPath);

    Logger::InitFile(modDirectoryPath, MOD_VERSION);

    file = mINI::INIFile(configFilePath);
    if (!file) {
        LOG_ERROR("Failed to initialize INI file");
        return false;
	}

    this->actionMgr = &actionMgr;
    if (!this->actionMgr) {
        LOG_ERROR("ActionManager pointer is null");
        return false;
	}

    return true;
}

namespace {
Pad::Layout ReadPad(mINI::INIStructure& ini) {
    Pad::Layout result;
    auto& section = ini["gamepad"];
    for (size_t i = 0; i < result.values.size(); ++i) {
        const auto key = Pad::actions[i].name;
        if (section.has(key)) result.Parse(i, section[key]);
        else section[key] = Pad::buttons[result.values[i]].token;
    }
    return result;
}
}

void Config::PublishPad(Pad::Layout next, const char* source, bool force) {
    if (!force && next == pad) return;
    pad = next;
    unsigned disabled = 0;
    for (size_t i=0; i<pad.values.size(); ++i) if (const auto* issue = pad.Issue(i)) {
        LOG_WARN("gamepad.binding source=%s action=%s outcome=disabled issue=%s",source,Pad::actions[i].name,issue);
        ++disabled;
    }
    actionMgr->PublishGamepad(pad.Pack());
    LOG_INFO("gamepad.layout source=%s actions=%zu conflicts=%u",source,pad.values.size(),disabled);
}

bool Config::AssignButton(size_t action, size_t button) {
    std::lock_guard lock(iniMutex);
    auto next = pad;
    if (!file || !next.Assign(action,button)) {
        LOG_WARN("gamepad.edit source=menu outcome=rejected reason=invalid_or_conflict");
        return false;
    }
    if (next == pad) return true;
    mINI::INIStructure fresh;
    if (!file->read(fresh) || ReadPad(fresh) != pad) {
        LOG_WARN("gamepad.edit source=menu outcome=rejected reason=reload_required");
        return false;
    }
    unsigned changed = 0;
    for (size_t i=0; i<pad.values.size(); ++i) if (pad.values[i] != next.values[i]) {
        fresh["gamepad"][Pad::actions[i].name] = Pad::buttons[next.values[i]].token;
        ++changed;
    }
    if (!file->write(fresh,true)) {
        LOG_ERROR("gamepad.edit source=menu outcome=failed stage=write");
        return false;
    }
    ini = std::move(fresh);
    PublishPad(next,"menu",true);
    LOG_INFO("gamepad.edit source=menu outcome=saved action=%s changed=%u",Pad::actions[action].name,changed);
    return true;
}

void Config::Reload(const char* source) {
    std::unique_lock lock(iniMutex);
    std::filesystem::create_directories(modDirectoryPath);

    ini.clear();
    bool fileExists = file->read(ini);

    for (auto* conVar : IConVar::allConVars) {
        UpdateConVar(conVar);
	}

    const bool hadLockKey = ini.has("keybinds") && ini["keybinds"].has("toggle_movement_lock");
    const bool hadRollKey = ini.has("keybinds") && ini["keybinds"].has("reset_roll");
    const bool hadCycleKey = ini.has("keybinds") && ini["keybinds"].has("cycle_freeze_target");
    const bool hadMarkKey = ini.has("keybinds") && ini["keybinds"].has("mark_visibility");
    const bool firstLoad = !actionMgr->GetAction(ResetRoll);
    PublishPad(ReadPad(ini),source,firstLoad);
    for (const Keybind& keybind : keybinds) {
        actionMgr->BindAction(ReadKeybind(keybind));
    }

    // A legacy profile may already use L. Preserve its bindings and leave the menu usable.
    const auto& shortcut = *actionMgr->GetAction(ToggleMovementLock);
    const auto& keys = shortcut.GetRequiredKeys();
    const char* conflict = nullptr;
    if (keys.size() != 1 || !shortcut.GetRestrictedKeys().empty() || keys[0] <= 0 || keys[0] >= 256) {
        conflict = "expected one key";
    } else if (keys[0] >= '0' && keys[0] <= '9') {
        conflict = "camera state slots";
    } else {
        for (const auto& binding : keybinds) {
            const auto type = binding.defaultAction.GetType();
            if (type == ToggleMovementLock || type == ResetRoll || type == CycleFreezeTarget || type == MarkVisibility) continue;
            const auto& used = actionMgr->GetAction(type)->GetRequiredKeys();
            if (std::find(used.begin(), used.end(), keys[0]) != used.end()) {
                conflict = binding.name;
                break;
            }
        }
    }
    const int key = conflict ? 0 : keys[0];
    const bool changed = lockConflict.exchange(conflict) != conflict || lastLockKey != key;
    lastLockKey = key;
    if (conflict) {
        if (changed) LOG_WARN("lock.binding enabled=0 conflict=%s", conflict);
        actionMgr->BindAction(Action{ ToggleMovementLock, {} });
    } else if (changed || !hadLockKey) {
        LOG_INFO("lock.binding enabled=1 origin=%s", hadLockKey ? "config" : "default");
    }

    const char* issue = FindShortcutConflict(ResetRoll);
    if (rollConflict.exchange(issue) != issue || firstLoad || !hadRollKey) {
        if (issue) LOG_WARN("roll.binding source=config outcome=disabled reason=%s", issue);
        else LOG_INFO("roll.binding source=config outcome=enabled origin=%s", hadRollKey ? "config" : "default");
    }
    const char* cycleIssue = FindShortcutConflict(CycleFreezeTarget);
    if (cycleConflict.exchange(cycleIssue) != cycleIssue || firstLoad || !hadCycleKey) {
        if (cycleIssue) LOG_WARN("freeze.binding source=config outcome=disabled reason=%s", cycleIssue);
        else LOG_INFO("freeze.binding source=config outcome=enabled origin=%s", hadCycleKey ? "config" : "default");
    }
    const char* markIssue = FindShortcutConflict(MarkVisibility);
    if (markConflict.exchange(markIssue) != markIssue || firstLoad || !hadMarkKey) {
        if (markIssue) LOG_WARN("trace.binding source=config outcome=disabled reason=%s", markIssue);
        else LOG_INFO("trace.binding source=config outcome=enabled origin=%s", hadMarkKey ? "config" : "default");
    }
    actionMgr->PublishCommands(issue, cycleIssue, markIssue);

    if (fileExists) {
        if (!file->write(ini, true)) LOG_WARN("Failed to write to config file");
    }
    else {
        if (!file->generate(ini, true)) LOG_WARN("Failed to generate config file");
    }

    lock.unlock();
    for (auto& callback : onReloadCallbacks) callback(source);
}

const char* Config::FindShortcutConflict(ActionType shortcut) const {
    const auto& chord = *actionMgr->GetAction(shortcut);
    const auto& required = chord.GetRequiredKeys();
    int trigger = 0;
    for (int key : required)
        if (!Action::IsModifier(key)) trigger = key;
    if (!trigger) return "invalid_chord";
    if (trigger >= '0' && trigger <= '9') return "camera_slots";

    const auto excludes = [](const Action& a, const Action& b) {
        const auto& keys = b.GetRequiredKeys();
        for (int key : a.GetRestrictedKeys())
            if (std::find(keys.begin(), keys.end(), key) != keys.end()) return true;
        return false;
    };
    for (const auto& binding : keybinds) {
        const auto type = binding.defaultAction.GetType();
        if (type == shortcut || type == MarkVisibility) continue;
        const auto& other = *actionMgr->GetAction(type);
        const auto& keys = other.GetRequiredKeys();
        const bool sameTrigger = std::find(keys.begin(), keys.end(), trigger) != keys.end();
        const bool modifierAction = keys.size() == 1 && Action::IsModifier(keys[0]) &&
            std::find(required.begin(), required.end(), keys[0]) != required.end() &&
            type != ScrollZoomModifier && type != ScrollCameraSpeedModifier && type != ScrollSpeedhackModifier;
        if (!sameTrigger && !modifierAction) continue;
        // A more specific cycle chord takes precedence over a legacy plain toggle.
        if (sameTrigger && shortcut == CycleFreezeTarget && type == ToggleFreeze && keys.size() == 1 && required.size() > 1)
            continue;
        if (!excludes(chord, other) && !excludes(other, chord)) return binding.name;
    }
    return nullptr;
}

void Config::UpdateConVar(IConVar* conVar) {
    const char* section = conVar->GetSection();
    const char* name = conVar->GetName();

    if (conVar->ConsumeWasChangedByUI()) {
        ini[section][name] = conVar->GetValueString().c_str();
        return;
    }

    if (ini.has(section)) {
        auto& collection = ini[section];

        if (collection.has(name)) {
            conVar->SetValueFromString(collection[name]);
            return;
        }
    }

	conVar->SetValueFromString(conVar->GetDefaultValueString());

    if (std::string_view(section) != "hidden") ini[section][name] = conVar->GetDefaultValueString().c_str();
}

Action Config::ReadKeybind(const Keybind& keybind) {
	static const char* keybindSection = "keybinds";
	const char* keybindName = keybind.name;
    const Action defaultAction = keybind.defaultAction;

    if (ini.has(keybindSection)) {
        auto& collection = ini[keybindSection];

        if (collection.has(keybindName)) {
            Action::Keys required;
            Action::Keys restricted;

            std::string keyBindStr = collection[keybindName];
            const auto type = defaultAction.GetType();
            const bool strict = type == ResetRoll || type == CycleFreezeTarget || type == MarkVisibility;
            if (strict && (keyBindStr.empty() || keyBindStr.back() == '+')) return Action{ type, {} };
            if (defaultAction.GetType() == ToggleMovementLock && keyBindStr.find('+') != std::string::npos)
                return Action{ ToggleMovementLock, {} };
            std::stringstream ss(keyBindStr);
            std::string token;

            while (std::getline(ss, token, '+')) {

                token.erase(
                    std::remove_if(token.begin(), token.end(), ::isspace),
                    token.end());

                bool isRestricted = false;

                if (!token.empty() && token[0] == '!') {
                    isRestricted = true;
                    token.erase(0, 1);
                }

                int key = ParseKey(token, strict);
                if (strict) {
                    if (key <= 0 || key >= 256 || (key >= VK_LSHIFT && key <= VK_RMENU) ||
                        (isRestricted && !Action::IsModifier(key)) ||
                        std::find(required.begin(), required.end(), key) != required.end() ||
                        std::find(restricted.begin(), restricted.end(), key) != restricted.end())
                        return Action{ type, {} };
                    auto& keys = isRestricted ? restricted : required;
                    if (!keys.try_push_back(key)) return Action{ type, {} };
                    continue;
                }

                if (key != -1) {
                    if (isRestricted) {
                        if (!restricted.try_push_back(key))
                            LOG_WARN("Too many restricted keys for action \"%s\"", defaultAction.GetName());
                    }
                    else {
                        if (!required.try_push_back(key))
                            LOG_WARN("Too many required keys for action \"%s\"", defaultAction.GetName());
                    }
                }
            }

            if (strict && std::count_if(required.begin(), required.end(),
                [](int key) { return !Action::IsModifier(key); }) != 1)
                return Action{ type, {} };
            return Action(defaultAction.GetType(), required, restricted);
        }
    }

    std::vector<std::string> allTokens;

    for (auto key : defaultAction.GetRequiredKeys())
        allTokens.push_back(KeyToString(key));

    for (auto key : defaultAction.GetRestrictedKeys())
        allTokens.push_back("!" + KeyToString(key));

    std::string finalStr;
    for (size_t i = 0; i < allTokens.size(); ++i) {
        finalStr += allTokens[i];
        if (i != allTokens.size() - 1)
            finalStr += " + ";
    }

    ini[keybindSection][keybindName] = finalStr;

    return defaultAction;
}

bool Config::findDllPath(HMODULE hModule) {
    char path[MAX_PATH];
    if (!GetModuleFileNameA(hModule, path, sizeof(path))) {
        LOG_ERROR("Failed to get module file name");
        return false;
    }

    std::filesystem::path p(path);
    dllPath = p.parent_path();
    return true;
}

int Config::ParseKey(std::string key, bool strict) {
    std::transform(key.begin(), key.end(), key.begin(), ::toupper);

    for (const auto& k : keyMap)
        if (key == k.name) return k.vk;

    if (key.size() == 1 && (!strict || std::isalnum(static_cast<unsigned char>(key[0]))))
        return key[0];

    try {
        size_t used = 0;
        const int value = std::stoi(key, &used, key.rfind("0X", 0) == 0 ? 16 : 10);
        return strict && used != key.size() ? -1 : value;
    }
    catch (...) {
        return -1;
    }
}

std::string Config::KeyToString(int key) {
    for (const auto& k : keyMap)
        if (key == k.vk) return k.name;

    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))
        return std::string(1, (char)key);

    std::stringstream ss;
    ss << "0x" << std::hex << std::uppercase << key;
    return ss.str();
}

bool Config::GetKeybindString(const Keybind& keybind, std::string* string) {
    std::lock_guard lock(iniMutex);
    static const char* keybindSection = "keybinds";
    const char* keybindName = keybind.name;

    if (!ini.has(keybindSection)) return false;
    auto& collection = ini[keybindSection];

    if (!collection.has(keybindName)) return false;
    *string = collection[keybindName];

    return true;
}
