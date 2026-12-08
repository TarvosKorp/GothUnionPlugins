#include <cstdio>
#include <cstring>

namespace GOTHIC_ENGINE {

static bool g_unBonusTrainEnabled = true;
static bool g_showStatsWhenTraining = false;
static bool g_trainerMaxAgainstEffective = false;
static bool g_showRealStatsInCharMenu = true;
static bool g_consoleCommandsRegistered = false;

static void ReadOptions() {
    if (!zoptions) return;
    g_unBonusTrainEnabled = zoptions->ReadInt("zUnBonusTrain", "Enabled", 1) != 0;
    g_showStatsWhenTraining = zoptions->ReadInt("zUnBonusTrain", "ShowStatsWhenTraining", 0) != 0;
    g_trainerMaxAgainstEffective = zoptions->ReadInt("zUnBonusTrain", "TrainerMaxAgainstEffective", 0) != 0;
    g_showRealStatsInCharMenu = zoptions->ReadInt("zUnBonusTrain", "ShowRealStatsInCharMenu", 1) != 0;
}

int Change_UnBonusTrainEnabled(zCOptionEntry& entry) {
    g_unBonusTrainEnabled = entry.varValueTemp.ToInt32() != 0;
    return 0;
}
int Change_ShowStatsWhenTraining(zCOptionEntry& entry) {
    g_showStatsWhenTraining = entry.varValueTemp.ToInt32() != 0;
    return 0;
}
int Change_TrainerMaxAgainstEffective(zCOptionEntry& entry) {
    g_trainerMaxAgainstEffective = entry.varValueTemp.ToInt32() != 0;
    return 0;
}
int Change_ShowRealStatsInCharMenu(zCOptionEntry& entry) {
    g_showRealStatsInCharMenu = entry.varValueTemp.ToInt32() != 0;
    return 0;
}

int __cdecl External_UnBonusTrain_IsEnabled() {
    Gothic::Parsers::Game->SetReturn(g_unBonusTrainEnabled ? 1 : 0);
    return 0;
}
int __cdecl External_UnBonusTrain_ShowStatsWhenTraining() {
    Gothic::Parsers::Game->SetReturn(g_showStatsWhenTraining ? 1 : 0);
    return 0;
}
int __cdecl External_UnBonusTrain_TrainerMaxAgainstEffective() {
    Gothic::Parsers::Game->SetReturn(g_trainerMaxAgainstEffective ? 1 : 0);
    return 0;
}

static int __cdecl UnBonusTrainConsoleEval(zSTRING const& command, zSTRING& message) {
    char operation[40] = {};
    char field[40] = {};
    int value = 0;
    const int parsed = std::sscanf(command.ToChar(), "BIT %39s %39s %d", operation, field, &value);
    if (parsed < 1) return 0;

    oCNpc* hero = Gothic::Entities::Player;
    if (_stricmp(operation, "getcharactervalues") == 0) {
        if (!hero) {
            message = "BIT: player is not available";
            return 1;
        }
        message =
            zSTRING("Str: ") + zSTRING(hero->aiscriptvars[81]) + " / " + zSTRING(hero->attribute[NPC_ATR_STRENGTH]) +
            "   Dex: " + zSTRING(hero->aiscriptvars[82]) + " / " + zSTRING(hero->attribute[NPC_ATR_DEXTERITY]) +
            "   Mana: " + zSTRING(hero->aiscriptvars[83]) + " / " + zSTRING(hero->attribute[NPC_ATR_MANAMAX]) +
            "\n1H: " + zSTRING(hero->aiscriptvars[84]) + "% / " + zSTRING(hero->hitChance[NPC_HITCHANCE_1H]) +
            "   2H: " + zSTRING(hero->aiscriptvars[85]) + "% / " + zSTRING(hero->hitChance[NPC_HITCHANCE_2H]) +
            "\nBow: " + zSTRING(hero->aiscriptvars[86]) + "% / " + zSTRING(hero->hitChance[NPC_HITCHANCE_BOW]) +
            "   Crossbow: " + zSTRING(hero->aiscriptvars[87]) + "% / " + zSTRING(hero->hitChance[NPC_HITCHANCE_CROSSBOW]);
        return 1;
    }

    if (_stricmp(operation, "setrealcharactervalue") == 0) {
        if (parsed < 3) {
            message = "Usage: BIT setrealcharactervalue (str|dex|mana|1h|2h|bow|xbow) <value>";
            return 1;
        }
        if (!hero) {
            message = "BIT: player is not available";
            return 1;
        }
        if (value < 0 || value > 1000) {
            message = "BIT: value must be between 0 and 1000";
            return 1;
        }
        if (_stricmp(field, "str") == 0) {
            hero->aiscriptvars[81] = value;
            message = zSTRING("Trained strength set to ") + zSTRING(value);
        } else if (_stricmp(field, "dex") == 0) {
            hero->aiscriptvars[82] = value;
            message = zSTRING("Trained dexterity set to ") + zSTRING(value);
        } else if (_stricmp(field, "mana") == 0) {
            hero->aiscriptvars[83] = value;
            message = zSTRING("Trained max mana set to ") + zSTRING(value);
        } else if (_stricmp(field, "1h") == 0) {
            hero->aiscriptvars[84] = value;
            message = zSTRING("Trained one-handed set to ") + zSTRING(value);
        } else if (_stricmp(field, "2h") == 0) {
            hero->aiscriptvars[85] = value;
            message = zSTRING("Trained two-handed set to ") + zSTRING(value);
        } else if (_stricmp(field, "bow") == 0) {
            hero->aiscriptvars[86] = value;
            message = zSTRING("Trained bow set to ") + zSTRING(value);
        } else if (_stricmp(field, "xbow") == 0) {
            hero->aiscriptvars[87] = value;
            message = zSTRING("Trained crossbow set to ") + zSTRING(value);
        } else {
            message = zSTRING("Unknown attribute or talent: ") + field;
        }
        return 1;
    }
    return 0;
}

static void EnsureConsoleCommands() {
    if (g_consoleCommandsRegistered) return;
    zCConsole* console = Gothic::Consoles::Main;
    if (!console) return;
    console->AddEvalFunc(UnBonusTrainConsoleEval);
    g_consoleCommandsRegistered = true;
}

static void SetStatusMenuText(const char* itemName, const zSTRING& value) {
    zSTRING name(itemName);
    zCMenuItem* item = zCMenuItem::GetByName(name);
    if (item) item->SetText(value, 0, 1);
}

static void UpdateCharacterMenu() {
    if (!g_unBonusTrainEnabled || !g_showRealStatsInCharMenu) return;
    zCMenu* activeMenu = zCMenu::GetActive();
    if (!activeMenu || activeMenu->GetName() != "MENU_STATUS") return;
    oCNpc* hero = Gothic::Entities::Player;
    if (!hero) return;

    zSTRING text;
    text = zSTRING(hero->aiscriptvars[81]) + " " + zSTRING(hero->attribute[NPC_ATR_STRENGTH]);
    SetStatusMenuText("MENU_ITEM_ATTRIBUTE_1", text);
    text = zSTRING(hero->aiscriptvars[82]) + " " + zSTRING(hero->attribute[NPC_ATR_DEXTERITY]);
    SetStatusMenuText("MENU_ITEM_ATTRIBUTE_2", text);
    text = zSTRING(hero->aiscriptvars[83]) + " " + zSTRING(hero->attribute[NPC_ATR_MANAMAX]);
    SetStatusMenuText("MENU_ITEM_ATTRIBUTE_3", text);

    const int t1 = hero->aiscriptvars[84] < 10 ? 10 : hero->aiscriptvars[84];
    const int t2 = hero->aiscriptvars[85] < 10 ? 10 : hero->aiscriptvars[85];
    const int tb = hero->aiscriptvars[86] < 10 ? 10 : hero->aiscriptvars[86];
    const int tx = hero->aiscriptvars[87] < 10 ? 10 : hero->aiscriptvars[87];

    text = zSTRING(t1) + "%/" + zSTRING(hero->hitChance[NPC_HITCHANCE_1H]) + "%";
    SetStatusMenuText("MENU_ITEM_TALENT_1", text);
    text = zSTRING(t2) + "%/" + zSTRING(hero->hitChance[NPC_HITCHANCE_2H]) + "%";
    SetStatusMenuText("MENU_ITEM_TALENT_2", text);
    text = zSTRING(tb) + "%/" + zSTRING(hero->hitChance[NPC_HITCHANCE_BOW]) + "%";
    SetStatusMenuText("MENU_ITEM_TALENT_3", text);
    text = zSTRING(tx) + "%/" + zSTRING(hero->hitChance[NPC_HITCHANCE_CROSSBOW]) + "%";
    SetStatusMenuText("MENU_ITEM_TALENT_4", text);
}

void Game_Entry() {}
void Game_Init() {
    if (zoptions) {
        zoptions->InsertChangeHandler("zUnBonusTrain", "Enabled", Change_UnBonusTrainEnabled);
        zoptions->InsertChangeHandler("zUnBonusTrain", "ShowStatsWhenTraining", Change_ShowStatsWhenTraining);
        zoptions->InsertChangeHandler("zUnBonusTrain", "TrainerMaxAgainstEffective", Change_TrainerMaxAgainstEffective);
        zoptions->InsertChangeHandler("zUnBonusTrain", "ShowRealStatsInCharMenu", Change_ShowRealStatsInCharMenu);
    }
    ReadOptions();
    EnsureConsoleCommands();
}
void Game_Exit() {}
void Game_PreLoop() {}
void Game_Loop() { EnsureConsoleCommands(); }
void Game_PostLoop() {}
void Game_MenuLoop() { UpdateCharacterMenu(); }

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;
void Game_SaveBegin() {}
void Game_SaveEnd() {}
void LoadBegin() {}
void LoadEnd() {}
void Game_LoadBegin_NewGame() { LoadBegin(); }
void Game_LoadEnd_NewGame() { LoadEnd(); }
void Game_LoadBegin_SaveGame() { LoadBegin(); }
void Game_LoadEnd_SaveGame() { LoadEnd(); }
void Game_LoadBegin_ChangeLevel() { LoadBegin(); }
void Game_LoadEnd_ChangeLevel() { LoadEnd(); }
void Game_LoadBegin_Trigger() {}
void Game_LoadEnd_Trigger() {}
void Game_Pause() {}
void Game_Unpause() {}

void Game_DefineExternals() {
    zCParser* gameParser = Gothic::Parsers::Game;
    if (!gameParser) return;
    gameParser->DefineExternal("zUnBonusTrain_IsEnabled",
        External_UnBonusTrain_IsEnabled, zPAR_TYPE_INT, zPAR_TYPE_VOID);
    gameParser->DefineExternal("zUnBonusTrain_ShowStatsWhenTraining",
        External_UnBonusTrain_ShowStatsWhenTraining, zPAR_TYPE_INT, zPAR_TYPE_VOID);
    gameParser->DefineExternal("zUnBonusTrain_TrainerMaxAgainstEffective",
        External_UnBonusTrain_TrainerMaxAgainstEffective, zPAR_TYPE_INT, zPAR_TYPE_VOID);
}
void Game_ApplyOptions() { ReadOptions(); }

#define AppDefault True
CApplication* lpApplication = !CHECK_THIS_ENGINE ? Null : CApplication::CreateRefApplication(
    Enabled(AppDefault) Game_Entry,
    Enabled(AppDefault) Game_Init,
    Enabled(AppDefault) Game_Exit,
    Enabled(AppDefault) Game_PreLoop,
    Enabled(AppDefault) Game_Loop,
    Enabled(AppDefault) Game_PostLoop,
    Enabled(AppDefault) Game_MenuLoop,
    Enabled(AppDefault) Game_SaveBegin,
    Enabled(AppDefault) Game_SaveEnd,
    Enabled(AppDefault) Game_LoadBegin_NewGame,
    Enabled(AppDefault) Game_LoadEnd_NewGame,
    Enabled(AppDefault) Game_LoadBegin_SaveGame,
    Enabled(AppDefault) Game_LoadEnd_SaveGame,
    Enabled(AppDefault) Game_LoadBegin_ChangeLevel,
    Enabled(AppDefault) Game_LoadEnd_ChangeLevel,
    Enabled(AppDefault) Game_LoadBegin_Trigger,
    Enabled(AppDefault) Game_LoadEnd_Trigger,
    Enabled(AppDefault) Game_Pause,
    Enabled(AppDefault) Game_Unpause,
    Enabled(AppDefault) Game_DefineExternals,
    Enabled(AppDefault) Game_ApplyOptions
);

} // namespace GOTHIC_ENGINE
