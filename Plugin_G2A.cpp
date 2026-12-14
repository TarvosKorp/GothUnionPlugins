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

// ---- состояние «cheat marvin» / «cheat control» ----
static bool g_marvinKeysOn   = false;
static bool g_controlPending = false;
static int  g_controlWait    = 0;

// Бит NPC_FLAG_IMMORTAL (в Constants.d: 1 << 1, т.е. flags = 2)
static const int MINI_NPC_FLAG_IMMORTAL = 1 << 1;

// BS_LIE из oNpc.h (упавший / лежащий)
static const int MINI_BS_LIE = 12;

// NPC, у которых мы сняли бессмертие (чтобы можно было вернуть)
static zCArray<oCNpc*> g_strippedNpcs;

// Сообщения в отладочное окно Union (SystemPack.ini: [CORE] ShowDebugWindow = true)
static void MiniLog(const char* text) {
    cmd << "[zMiniPlugs] " << text << endl;
}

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
// Мёртвый = HP <= 0. Делаем HP = 1, BS_LIE и анимацию Fallen (если был Dead)
// или FallenB (если был DeadB).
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

    oCAniCtrl_Human* ac = target->anictrl;
    zCModel* model = target->GetModel();

    // Какая анимация смерти активна (читаем ДО изменения состояния)
    bool deadB = false;
    if (ac)
        deadB = ac->IsStateAniActive(ac->s_dead2) != 0;

    target->attribute[0] = 1;             // NPC_ATR_HITPOINTS
    target->SetBodyState(MINI_BS_LIE);    // иначе игра считает его BS_DEAD

    if (ac && model)
        model->StartAni(deadB ? ac->s_fallenb : ac->s_fallen, 0);

    return true;
}

// ---- cheat control: отложенное нажатие O ----
// Если вселяться при открытой консоли, персонаж остаётся заблокированным
// (консоль блокирует героя), и после возврата этот NPC не реагирует. Поэтому:
// прячем консоль, ждём несколько кадров и только тогда нажимаем O.
static void ProcessPendingControl() {
    if (!g_controlPending) return;

    if (zcon && zcon->IsVisible()) {
        zcon->Hide();
        g_controlWait = 0;
        return;
    }

    if (++g_controlWait < 3) return;

    g_controlPending = false;
    PressMarvinKey(KEY_O);
}

// ================= Опрос клавиш (cheat marvin) =================
static void RunConsole(const char* cmdText) {
    if (zcon) zcon->Eval(cmdText);
}

static void ProcessMarvinKeys() {
    if (!ogame || !zinput) return;

    // При открытой консоли буквы — это ввод текста.
    if (zcon && zcon->IsVisible()) return;

    // Если настоящий marvin-mode уже включён, штатные клавиши движок обработает сам,
    // мы делаем только своё.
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

    // J — со своей поправкой (без фокуса прячет информацию)
    if (zKeyToggled(KEY_J)) {
        PressJ();
        return;
    }

    if (engineHandles) return;

    static const int keys[] = { KEY_F4, KEY_F5, KEY_F6, KEY_F8, KEY_F9, KEY_G, KEY_K, KEY_O };
    for (int i = 0; i < 8; i++)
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
static int __cdecl MiniConsoleEval(const zSTRING& in, zSTRING& msg) {
    if (!g_consoleAdds) return 0;

    char cmdBuf[128];
    NormalizeCommand(in.ToChar(), cmdBuf, sizeof(cmdBuf));

    if (strcmp(cmdBuf, "cheat control") == 0) {
        g_controlPending = true;
        g_controlWait = 0;
        msg = "cheat control: possessing after the console closes";
        MiniLog("cheat control");
        return 1;
    }

    if (strcmp(cmdBuf, "cheat window") == 0) {
        PressMarvinKey(KEY_F3);
        msg = "cheat window: F3";
        MiniLog("cheat window");
        return 1;
    }

    if (strcmp(cmdBuf, "cheat resurrect") == 0) {
        msg = ResurrectFocus() ? "cheat resurrect: done" : "cheat resurrect: no target";
        MiniLog("cheat resurrect");
        return 1;
    }

    if (strcmp(cmdBuf, "cheat marvin") == 0) {
        g_marvinKeysOn = !g_marvinKeysOn;
        msg = g_marvinKeysOn ? "cheat marvin: ON" : "cheat marvin: OFF";
        MiniLog("cheat marvin");
        return 1;
    }

    return 0;
}

// Регистрация обработчика в консоли — только если ConsoleAdds включён.
// Если опция выключена, плагин консоль не трогает вообще.
static void EnsureConsoleHook() {
    if (!g_consoleAdds || !zcon) return;

    for (int i = 0; i < zcon->evalcount; i++)
        if (zcon->evalfunc[i] == MiniConsoleEval) return;

    if (zcon->evalcount >= zCON_MAX_EVAL) {
        MiniLog("console hook skipped: eval list is full");
        return;
    }

    zcon->AddEvalFunc(MiniConsoleEval);
    cmd << "[zMiniPlugs] console hook added, evalcount = " << zcon->evalcount << endl;

    zcon->Register("cheat control",   "possess the focused NPC (key O)");
    zcon->Register("cheat window",    "toggle window mode (key F3)");
    zcon->Register("cheat resurrect", "raise the dead NPC in focus (or the dead hero)");
    zcon->Register("cheat marvin",    "toggle marvin hotkeys without marvin mode");
}

// ================= Опции =================
int Change_ImmortalOff(zCOptionEntry& entry) {
    g_immortalOff = entry.varValueTemp.ToInt32() != 0;
    if (!g_immortalOff)
        RestoreImmortalFlag();
    return True;
}

int Change_ConsoleAdds(zCOptionEntry& entry) {
    g_consoleAdds = entry.varValueTemp.ToInt32() != 0;
    if (!g_consoleAdds) {
        g_marvinKeysOn = false;
        g_controlPending = false;
    }
    return True;
}

// Если ключа нет в ini, меню показывало «выкл», пока плагин считал опцию включённой.
// Записываем значение по умолчанию, чтобы меню и плагин совпадали.
static bool ReadOptionWithDefault(const char* name, int defaultValue) {
    if (!zoptions->EntryExists("zMiniPlugs", name))
        zoptions->WriteInt("zMiniPlugs", name, defaultValue, 0);
    return zoptions->ReadInt("zMiniPlugs", name, defaultValue) != 0;
}

void Game_Entry() {}

void Game_Init() {
    if (!zoptions) return;

    zoptions->InsertChangeHandler("zMiniPlugs", "ImmortalOff", Change_ImmortalOff);
    zoptions->InsertChangeHandler("zMiniPlugs", "ConsoleAdds", Change_ConsoleAdds);

    g_immortalOff = ReadOptionWithDefault("ImmortalOff", 1);
    g_consoleAdds = ReadOptionWithDefault("ConsoleAdds", 1);

    cmd << "[zMiniPlugs] ImmortalOff = " << (g_immortalOff ? "on" : "off")
        << ", ConsoleAdds = " << (g_consoleAdds ? "on" : "off") << endl;
}
void Game_Exit() {}

void Game_PreLoop() {}

void Game_Loop() {
    EnsureConsoleHook();

    if (g_immortalOff)
        StripImmortalFlag();

    if (g_consoleAdds) {
        ProcessPendingControl();
        if (g_marvinKeysOn)
            ProcessMarvinKeys();
    }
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
    g_controlPending = false;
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
