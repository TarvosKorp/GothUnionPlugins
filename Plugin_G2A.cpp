// zMiniPlugs — набор мини-плагинов на Union SDK (Gothic II: Night of the Raven).
//
// Подплагины (каждый включается отдельной опцией в секции [zMiniPlugs] Gothic.ini):
//   ImmortalOff — снимает NPC_FLAG_IMMORTAL со всех NPC
//   cControl    — консольная команда "control" (= клавиша O из marvin-mode)
//   cWindow     — консольная команда "window" (= клавиша F3 из marvin-mode)
//   cMarvin     — команды "cheat marvin" / "cheat off": часть клавиш marvin-mode
//                 (F4, F6, F8, F9, K, O) без включения самого marvin-mode.
//
// Принцип: вместо переписывания логики marvin-mode мы на мгновение выставляем
// ogame->game_testmode = 1, вызываем штатный oCGame::HandleEvent(клавиша)
// и сразу возвращаем game_testmode на место. Сам marvin-mode при этом не включается.

namespace GOTHIC_ENGINE {

// ---- состояние опций подплагинов ----
static bool g_immortalOff = true;
static bool g_cControl    = true;
static bool g_cWindow     = true;
static bool g_cMarvin     = true;

// Включены ли сейчас клавиши «cheat marvin»
static bool g_marvinKeysOn = false;

// Бит NPC_FLAG_IMMORTAL (в Constants.d: 1 << 1, т.е. flags = 2)
static const int MINI_NPC_FLAG_IMMORTAL = 1 << 1;

// ---- ImmortalOff ----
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

// ---- Нажатие клавиши marvin-mode без marvin-mode ----
static void PressMarvinKey(int key) {
    if (!ogame) return;
    int oldMode = ogame->game_testmode;
    ogame->game_testmode = 1;
    ogame->HandleEvent(key);
    ogame->game_testmode = oldMode;
}

// ---- cMarvin: опрос клавиш ----
static void ProcessMarvinKeys() {
    if (!ogame || !zinput) return;

    // Если настоящий marvin-mode уже включён, движок сам всё обработает.
    if (ogame->game_testmode) return;

    // При открытой консоли буквы K и O — это ввод текста.
    if (zcon && zcon->IsVisible()) return;

    static const int keys[] = { KEY_F4, KEY_F6, KEY_F8, KEY_F9, KEY_K, KEY_O };
    for (int i = 0; i < 6; i++) {
        if (zKeyToggled(keys[i]))
            PressMarvinKey(keys[i]);
    }
}

// ---- Консольные команды ----
// Нормализация ввода: нижний регистр, без лишних пробелов.
static void NormalizeCommand(const char* src, char* dst, int dstSize) {
    int n = 0;
    bool pendingSpace = false;
    for (const char* p = src; *p && n < dstSize - 2; ++p) {
        char c = (char)tolower((unsigned char)*p);
        if (c == ' ' || c == '\t') {
            pendingSpace = (n > 0);
            continue;
        }
        if (pendingSpace) {
            dst[n++] = ' ';
            pendingSpace = false;
        }
        dst[n++] = c;
    }
    dst[n] = 0;
}

// Возвращает 1, если команда обработана нами; 0 — пусть смотрит следующая функция.
static int MiniConsoleEval(const zSTRING& in, zSTRING& msg) {
    char cmd[128];
    NormalizeCommand(in.ToChar(), cmd, sizeof(cmd));

    if (g_cControl && strcmp(cmd, "control") == 0) {
        PressMarvinKey(KEY_O);
        msg = "control: O";
        return 1;
    }

    if (g_cWindow && strcmp(cmd, "window") == 0) {
        PressMarvinKey(KEY_F3);
        msg = "window: F3";
        return 1;
    }

    if (g_cMarvin && strcmp(cmd, "cheat marvin") == 0) {
        g_marvinKeysOn = true;
        msg = "marvin keys ON: F4 F6 F8 F9 K O";
        return 1;
    }

    if (g_cMarvin && strcmp(cmd, "cheat off") == 0) {
        g_marvinKeysOn = false;
        msg = "marvin keys OFF";
        return 1;
    }

    return 0;
}

// Регистрируем наш обработчик в консоли (один раз на консоль).
static void EnsureConsoleHook() {
    if (!zcon) return;

    for (int i = 0; i < zcon->evalcount; i++)
        if (zcon->evalfunc[i] == MiniConsoleEval) return;

    if (zcon->evalcount >= zCON_MAX_EVAL) return;

    zcon->AddEvalFunc(MiniConsoleEval);

    // Подсказки для автодополнения в консоли
    if (g_cControl) zcon->Register("control", "possess the focused NPC (key O)");
    if (g_cWindow)  zcon->Register("window", "toggle window mode (key F3)");
    if (g_cMarvin) {
        zcon->Register("cheat marvin", "enable marvin keys F4 F6 F8 F9 K O");
        zcon->Register("cheat off", "disable marvin keys");
    }
}

// ---- Опции ----
int Change_ImmortalOff(zCOptionEntry& entry) {
    g_immortalOff = entry.varValueTemp.ToInt32() != 0;
    return 0;
}
int Change_cControl(zCOptionEntry& entry) {
    g_cControl = entry.varValueTemp.ToInt32() != 0;
    return 0;
}
int Change_cWindow(zCOptionEntry& entry) {
    g_cWindow = entry.varValueTemp.ToInt32() != 0;
    return 0;
}
int Change_cMarvin(zCOptionEntry& entry) {
    g_cMarvin = entry.varValueTemp.ToInt32() != 0;
    if (!g_cMarvin) g_marvinKeysOn = false;
    return 0;
}

void Game_Entry() {}

void Game_Init() {
    if (!zoptions) return;

    zoptions->InsertChangeHandler("zMiniPlugs", "ImmortalOff", Change_ImmortalOff);
    zoptions->InsertChangeHandler("zMiniPlugs", "cControl",    Change_cControl);
    zoptions->InsertChangeHandler("zMiniPlugs", "cWindow",     Change_cWindow);
    zoptions->InsertChangeHandler("zMiniPlugs", "cMarvin",     Change_cMarvin);

    g_immortalOff = zoptions->ReadInt("zMiniPlugs", "ImmortalOff", 1) != 0;
    g_cControl    = zoptions->ReadInt("zMiniPlugs", "cControl",    1) != 0;
    g_cWindow     = zoptions->ReadInt("zMiniPlugs", "cWindow",     1) != 0;
    g_cMarvin     = zoptions->ReadInt("zMiniPlugs", "cMarvin",     1) != 0;
}
void Game_Exit() {}

void Game_PreLoop() {}

void Game_Loop() {
    EnsureConsoleHook();

    if (g_immortalOff)
        StripImmortalFlag();

    if (g_cMarvin && g_marvinKeysOn)
        ProcessMarvinKeys();
}

void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

void Game_SaveBegin() {}
void Game_SaveEnd() {}

void LoadBegin() {}
void LoadEnd() {
    EnsureConsoleHook();
    if (g_immortalOff)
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
