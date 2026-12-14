// zMiniPlugs — набор мини-плагинов на Union SDK (Gothic II: Night of the Raven).
// Сейчас внутри: снятие флага NPC_FLAG_IMMORTAL со всех NPC.
// Остальные биты oCNpc::variousFlags (FRIEND, GHOST, PROTECTED...) не трогаем.

namespace GOTHIC_ENGINE {

static bool g_miniPluginsEnabled = true;

// Бит NPC_FLAG_IMMORTAL (в Constants.d: 1 << 1, т.е. flags = 2)
static const int MINI_NPC_FLAG_IMMORTAL = 1 << 1;

// Проходит по всем NPC текущего мира и сбрасывает бит бессмертия.
static void StripImmortalFlag() {
    if (!ogame) return;
    oCWorld* world = ogame->GetGameWorld();
    if (!world) return;

    auto node = world->voblist_npcs;
    while (node) {
        oCNpc* npc = node->data;
        if (npc && (npc->variousFlags & MINI_NPC_FLAG_IMMORTAL))
            npc->variousFlags &= ~MINI_NPC_FLAG_IMMORTAL;
        node = node->next;
    }
}

void Game_Entry() {}

int Change_MiniPluginsEnabled(zCOptionEntry& entry) {
    g_miniPluginsEnabled = entry.varValueTemp.ToInt32() != 0;
    return 0;
}

void Game_Init() {
    if (!zoptions) return;
    zoptions->InsertChangeHandler("zMiniPlugs", "Enabled", Change_MiniPluginsEnabled);
    g_miniPluginsEnabled = zoptions->ReadInt("zMiniPlugs", "Enabled", 1) != 0;
}
void Game_Exit() {}

void Game_PreLoop() {}

void Game_Loop() {
    // Каждый кадр: скрипты и движок могут выставить флаг заново,
    // а новые NPC появляются при смене локации.
    if (g_miniPluginsEnabled)
        StripImmortalFlag();
}

void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}

void LoadBegin() {}
void LoadEnd() {
    if (g_miniPluginsEnabled)
        StripImmortalFlag();
}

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

void Game_DefineExternals() {}
void Game_ApplyOptions() {}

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
