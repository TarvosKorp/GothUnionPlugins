// zMiniPlugs — набор мини-плагинов на Union SDK (Gothic II: Night of the Raven).
//
// Опции (секция [zMiniPlugs] в Gothic.ini):
//   ImmortalOff — пока включён, NPC не бессмертны (бит NPC_FLAG_IMMORTAL снимается).
//                 При выключении флаг возвращается тем NPC, у которых мы его сняли.
//   ConsoleAdds — команды консоли и горячие клавиши:
//                 cheat control   — как клавиша O в marvin-mode (вселиться в NPC в фокусе)
//                 cheat window    — как F3 в marvin-mode (переключение оконного режима)
//                 cheat resurrect — воскресить мёртвого NPC в фокусе (или мёртвого ГГ)
//                 cheat marvin    — переключатель части клавиш marvin-mode без самого marvin-mode
//
// Принцип «marvin без marvin»: на мгновение выставляем ogame->game_testmode = 1,
// вызываем штатный oCGame::HandleEvent(клавиша) и возвращаем game_testmode на место.

namespace GOTHIC_ENGINE {

// ---- состояние опций ----
static bool g_immortalOff = true;
static bool g_consoleAdds = true;

// ---- состояние «cheat marvin» ----
static bool g_marvinKeysOn  = false;
static bool g_freeCam       = false;
static int  g_freeCamPrevMode = 0;

// Бит NPC_FLAG_IMMORTAL (в Constants.d: 1 << 1, т.е. flags = 2)
static const int MINI_NPC_FLAG_IMMORTAL = 1 << 1;

// NPC, у которых мы сняли бессмертие (чтобы можно было вернуть)
static zCArray<oCNpc*> g_strippedNpcs;

// ================= ImmortalOff =================
static void StripImmortalFlag() {
    if (!ogame) return;
    oCWorld* world = ogame->GetGameWorld();
    if (!world) return;

    auto node = world->voblist_npcs;
    while (node) {
        oCNpc* npc = node->data;
        if (npc && (npc->variousFlags & MINI_NPC_FLAG_IMMORTAL)) {
            npc->variousFlags &= ~MINI_NPC_FLAG_IMMORTAL;
            if (!g_strippedNpcs.IsInList(npc))
                g_strippedNpcs.InsertEnd(npc);
        }
        node = node->next;
    }
}

// Возвращает бессмертие тем NPC, у которых мы его сняли (и которые всё ещё в мире).
static void RestoreImmortalFlag() {
    if (ogame && g_strippedNpcs.GetNum() > 0) {
        oCWorld* world = ogame->GetGameWorld();
        if (world) {
            auto node = world->voblist_npcs;
            while (node) {
                oCNpc* npc = node->data;
                if (npc && g_strippedNpcs.IsInList(npc))
                    npc->variousFlags |= MINI_NPC_FLAG_IMMORTAL;
                node = node->next;
            }
        }
    }
    g_strippedNpcs.DeleteList();
}

// ================= Нажатие клавиши marvin-mode =================
static void PressMarvinKey(int key) {
    if (!ogame) return;
    int oldMode = ogame->game_testmode;
    ogame->game_testmode = 1;
    ogame->HandleEvent(key);
    ogame->game_testmode = oldMode;
}

// ---- свободная камера (F6) ----
// Движение свободной камеры движок разрешает только при game_testmode != 0,
// поэтому пока камера свободна, держим game_testmode = 1 каждый кадр.
static void EnterFreeCam() {
    if (!ogame || g_freeCam) return;
    g_freeCamPrevMode = ogame->game_testmode;
    g_freeCam = true;
}

static void LeaveFreeCam() {
    if (!g_freeCam) return;
    g_freeCam = false;
    if (ogame) ogame->game_testmode = g_freeCamPrevMode;
}

static void EnforceFreeCam() {
    if (g_freeCam && ogame)
        ogame->game_testmode = 1;
}

static void DisableMarvinKeys() {
    g_marvinKeysOn = false;
    if (g_freeCam) {
        LeaveFreeCam();
        PressMarvinKey(KEY_F4);
    }
}

// ---- J: распорядок дня. Без фокуса — спрятать информацию. ----
static void PressJ() {
    if (!ogame) return;
    oCNpc* focus = player ? player->GetFocusNpc() : Null;
    if (!focus) {
        ogame->showRoutineNpc = Null;
        return;
    }
    PressMarvinKey(KEY_J);
}

// ---- cheat resurrect ----
// Мёртвый = HP <= 0. Делаем HP = 1 и запускаем анимацию s_fallen.
static bool ResurrectFocus() {
    if (!player) return false;

    oCNpc* target = Null;
    if (player->attribute[0] <= 0) {
        target = player;
    } else {
        oCNpc* focus = player->GetFocusNpc();
        if (focus && focus->attribute[0] <= 0)
            target = focus;
    }
    if (!target) return false;

    target->attribute[0] = 1; // NPC_ATR_HITPOINTS

    oCAniCtrl_Human* ac = target->anictrl;
    zCModel* model = target->GetModel();
    if (ac && model)
        model->StartAni(ac->s_fallen, 0);

    return true;
}

// ================= Опрос клавиш (cheat marvin) =================
static void RunConsole(const char* cmd) {
    if (zcon) zcon->Eval(cmd);
}

static void ProcessMarvinKeys() {
    if (!ogame || !zinput) return;

    // При открытой консоли буквы — это ввод текста.
    if (zcon && zcon->IsVisible()) return;

    // Если game_testmode уже включён (настоящий marvin или свободная камера),
    // штатные клавиши движок обработает сам, мы делаем только своё.
    bool engineHandles = ogame->game_testmode != 0;

    bool alt = zKeyPressed(KEY_LMENU) || zKeyPressed(KEY_RMENU);

    if (alt) {
        // Свои комбинации
        if (zKeyToggled(KEY_B)) { RunConsole("edit abilities"); return; }
        if (zKeyToggled(KEY_F)) { RunConsole("edit focus");     return; }
        if (zKeyToggled(KEY_R)) { ResurrectFocus();             return; }
        if (zKeyToggled(KEY_K)) { RunConsole("kill");           return; }
        if (zKeyToggled(KEY_T)) { RunConsole("toggle desktop"); return; }

        // Штатные Alt+E, Alt+O, Alt+P, Alt+U
        if (!engineHandles) {
            static const int altKeys[] = { KEY_E, KEY_O, KEY_P, KEY_U };
            for (int i = 0; i < 4; i++)
                if (zKeyToggled(altKeys[i]))
                    PressMarvinKey(altKeys[i]);
        }
        return;
    }

    // Обычные клавиши — со своими поправками для F4, F6, J
    if (zKeyToggled(KEY_F4)) {
        LeaveFreeCam();
        PressMarvinKey(KEY_F4);
        return;
    }
    if (zKeyToggled(KEY_F6)) {
        PressMarvinKey(KEY_F6);
        EnterFreeCam();
        return;
    }
    if (zKeyToggled(KEY_J)) {
        PressJ();
        return;
    }

    if (engineHandles) return;

    static const int keys[] = { KEY_F5, KEY_F8, KEY_F9, KEY_G, KEY_K, KEY_O };
    for (int i = 0; i < 6; i++)
        if (zKeyToggled(keys[i]))
            PressMarvinKey(keys[i]);
}

// ================= Консольные команды =================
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
    if (!g_consoleAdds) return 0;

    char cmd[128];
    NormalizeCommand(in.ToChar(), cmd, sizeof(cmd));

    if (strcmp(cmd, "cheat control") == 0) {
        PressMarvinKey(KEY_O);
        msg = "cheat control: O";
        return 1;
    }

    if (strcmp(cmd, "cheat window") == 0) {
        PressMarvinKey(KEY_F3);
        msg = "cheat window: F3";
        return 1;
    }

    if (strcmp(cmd, "cheat resurrect") == 0) {
        msg = ResurrectFocus() ? "cheat resurrect: done" : "cheat resurrect: no target";
        return 1;
    }

    if (strcmp(cmd, "cheat marvin") == 0) {
        if (g_marvinKeysOn) {
            DisableMarvinKeys();
            msg = "cheat marvin: OFF";
        } else {
            g_marvinKeysOn = true;
            msg = "cheat marvin: ON";
        }
        return 1;
    }

    return 0;
}

static void EnsureConsoleHook() {
    if (!zcon) return;

    for (int i = 0; i < zcon->evalcount; i++)
        if (zcon->evalfunc[i] == MiniConsoleEval) return;

    if (zcon->evalcount >= zCON_MAX_EVAL) return;

    zcon->AddEvalFunc(MiniConsoleEval);

    if (g_consoleAdds) {
        zcon->Register("cheat control",   "possess the focused NPC (key O)");
        zcon->Register("cheat window",    "toggle window mode (key F3)");
        zcon->Register("cheat resurrect", "raise the dead NPC in focus (or the dead hero)");
        zcon->Register("cheat marvin",    "toggle marvin hotkeys without marvin mode");
    }
}

// ================= Опции =================
int Change_ImmortalOff(zCOptionEntry& entry) {
    g_immortalOff = entry.varValueTemp.ToInt32() != 0;
    if (!g_immortalOff)
        RestoreImmortalFlag();
    return 0;
}

int Change_ConsoleAdds(zCOptionEntry& entry) {
    g_consoleAdds = entry.varValueTemp.ToInt32() != 0;
    if (!g_consoleAdds)
        DisableMarvinKeys();
    return 0;
}

void Game_Entry() {}

void Game_Init() {
    if (!zoptions) return;

    zoptions->InsertChangeHandler("zMiniPlugs", "ImmortalOff", Change_ImmortalOff);
    zoptions->InsertChangeHandler("zMiniPlugs", "ConsoleAdds", Change_ConsoleAdds);

    g_immortalOff = zoptions->ReadInt("zMiniPlugs", "ImmortalOff", 1) != 0;
    g_consoleAdds = zoptions->ReadInt("zMiniPlugs", "ConsoleAdds", 1) != 0;
}
void Game_Exit() {}

void Game_PreLoop() {
    EnforceFreeCam();
}

void Game_Loop() {
    EnsureConsoleHook();
    EnforceFreeCam();

    if (g_immortalOff)
        StripImmortalFlag();

    if (g_consoleAdds && g_marvinKeysOn)
        ProcessMarvinKeys();
}

void Game_PostLoop() {}
void Game_MenuLoop() {}

TSaveLoadGameInfo& SaveLoadGameInfo = UnionCore::SaveLoadGameInfo;

// Перед сохранением возвращаем флаги, чтобы в сейв не попали снятые бессмертия; после — снимаем снова.
void Game_SaveBegin() {
    if (g_immortalOff)
        RestoreImmortalFlag();
}
void Game_SaveEnd() {
    if (g_immortalOff)
        StripImmortalFlag();
}

void LoadBegin() {
    // Мир будет заменён: старые указатели больше недействительны.
    g_strippedNpcs.DeleteList();
    g_freeCam = false;
}
void LoadEnd() {
    EnsureConsoleHook();
    if (g_immortalOff)
        StripImmortalFlag();
}

void Game_LoadBegin_NewGame() { LoadBegin(); }
void Game_LoadEnd_NewGame() { LoadEnd(); }

void Game_LoadBegin_SaveGame() { LoadBegin(); }
void Game_LoadEnd_SaveGame() { LoadEnd(); }

// При смене локации старый мир сохраняется на диск: вернём флаги до этого.
void Game_LoadBegin_ChangeLevel() {
    if (g_immortalOff)
        RestoreImmortalFlag();
    LoadBegin();
}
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
