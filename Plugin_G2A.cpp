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
//
// Команды консоли мы НЕ регистрируем через zcon->AddEvalFunc (с ней переставали работать
// другие команды). Вместо этого следим за строкой ввода консоли (zcon->instr): когда
// после Enter она очистилась, а текст был нашей командой — выполняем её. Движок
// при этом может показать «команда неизвестна» — это нормально.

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

// Период автоповтора для K и F8 (мс)
static const unsigned long MINI_REPEAT_MS = 200;

// NPC, у которых мы сняли бессмертие (чтобы можно было вернуть)
static zCArray<oCNpc*> g_strippedNpcs;

// Сообщения в отладочное окно Union (SystemPack.ini: [CORE] ShowDebugWindow = true)
static void MiniLog(const char* text) {
    cmd << "[zMiniPlugs] " << text << endl;
}

// Короткое сообщение на экране в центре
static void MiniPrint(const char* text) {
    if (screen) screen->PrintTimedCXY(text, 2500.0f, Null);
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
// Мёртвый = HP <= 0. HP = 1, очистка очереди событий, BS_LIE, анимация Fallen (если был Dead)
// или FallenB (если был DeadB), нейтральное лицо.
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
    target->ClearEM();                    // старые сообщения (всё что осталось от смерти)
    target->SetBodyState(MINI_BS_LIE);    // иначе игра считает его BS_DEAD

    if (ac && model)
        model->StartAni(deadB ? ac->s_fallenb : ac->s_fallen, 0);

    // После смерти остаётся «испуганное» лицо — возвращаем нейтральное
    target->StartFaceAni("S_NEUTRAL", 1.0f, -1.0f);

    return true;
}

// ---- cheat control: отложенное нажатие O ----
// MarvinHelper блокирует персонажа, пока открыта консоль, поэтому: прячем консоль,
// ждём несколько кадров и только тогда нажимаем O.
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

// Клавиша с автоповтором при удержании (K, F8). Возвращает true, если клавиша активна.
static bool PressRepeating(int key, unsigned long& lastTick) {
    if (zKeyToggled(key)) {
        PressMarvinKey(key);
        lastTick = GetTickCount();
        return true;
    }
    if (zKeyPressed(key)) {
        unsigned long now = GetTickCount();
        if (now - lastTick >= MINI_REPEAT_MS) {
            PressMarvinKey(key);
            lastTick = now;
        }
        return true;
    }
    return false;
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
        // С Alt работают только комбинации; обычные клавиши ниже не обрабатываются.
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

    // K и F8 — с автоповтором при удержании
    static unsigned long lastK  = 0;
    static unsigned long lastF8 = 0;
    PressRepeating(KEY_K,  lastK);
    PressRepeating(KEY_F8, lastF8);

    // Остальные клавиши — одиночное нажатие (T — инстанция цели)
    static const int keys[] = { KEY_F4, KEY_F5, KEY_F6, KEY_F9, KEY_G, KEY_O, KEY_T };
    for (int i = 0; i < 7; i++)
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

// Выполняет нашу команду (cmdBuf — уже нормализованная строка). true, если команда наша.
static bool RunMiniCommand(const char* cmdBuf) {
    if (!g_consoleAdds) return false;

    if (strcmp(cmdBuf, "cheat control") == 0) {
        g_controlPending = true;
        g_controlWait = 0;
        MiniPrint("cheat control");
        MiniLog("cheat control");
        return true;
    }

    if (strcmp(cmdBuf, "cheat window") == 0) {
        PressMarvinKey(KEY_F3);
        MiniPrint("cheat window");
        MiniLog("cheat window");
        return true;
    }

    if (strcmp(cmdBuf, "cheat resurrect") == 0) {
        MiniPrint(ResurrectFocus() ? "cheat resurrect: done" : "cheat resurrect: no target");
        MiniLog("cheat resurrect");
        return true;
    }

    if (strcmp(cmdBuf, "cheat marvin") == 0) {
        g_marvinKeysOn = !g_marvinKeysOn;
        MiniPrint(g_marvinKeysOn ? "cheat marvin: ON" : "cheat marvin: OFF");
        MiniLog("cheat marvin");
        return true;
    }

    return false;
}

// Слежение за строкой ввода консоли: команда считается введённой, когда был нажат Enter
// и строка очистилась.
static char g_prevInstr[128] = "";
static char g_pendingCmd[128] = "";
static int  g_pendingAge = 0;

static void PollConsoleInput() {
    if (!zcon) return;

    char cur[128];
    NormalizeCommand(zcon->instr.ToChar(), cur, sizeof(cur));

    bool enter = zinput && (zKeyToggled(KEY_RETURN) || zKeyToggled(KEY_NUMPADENTER));

    if (enter) {
        if (cur[0])
            { strncpy_s(g_pendingCmd, cur, _TRUNCATE); g_pendingAge = 0; }
        else if (g_prevInstr[0])
            { strncpy_s(g_pendingCmd, g_prevInstr, _TRUNCATE); g_pendingAge = 0; }
    }

    if (g_pendingCmd[0]) {
        if (!cur[0]) {
            RunMiniCommand(g_pendingCmd);
            g_pendingCmd[0] = 0;
        } else if (++g_pendingAge > 5) {
            g_pendingCmd[0] = 0;
        }
    }

    strncpy_s(g_prevInstr, cur, _TRUNCATE);
}

// Подсказки для автодополнения (один раз на объект консоли). Функции в консоль не добавляем.
static zCConsole* g_hintedConsole = Null;

static void EnsureConsoleHints() {
    if (!g_consoleAdds || !zcon || zcon == g_hintedConsole) return;
    g_hintedConsole = zcon;

    zcon->Register("cheat control",   "possess the focused NPC (key O)");
    zcon->Register("cheat window",    "toggle window mode (key F3)");
    zcon->Register("cheat resurrect", "raise the dead NPC in focus (or the dead hero)");
    zcon->Register("cheat marvin",    "toggle marvin hotkeys without marvin mode");
    MiniLog("console hints registered");
}

// ================= Опции =================
// Если ключа нет в ini, меню показывало «выкл», пока плагин считал опцию включённой.
// Записываем значение по умолчанию, чтобы меню и плагин совпадали.
static bool ReadOptionWithDefault(const char* name, int defaultValue) {
    if (!zoptions->EntryExists("zMiniPlugs", name))
        zoptions->WriteInt("zMiniPlugs", name, defaultValue, 0);
    return zoptions->ReadInt("zMiniPlugs", name, defaultValue) != 0;
}

// Опции перечитываются раз в несколько кадров, поэтому переключение в меню
// применяется в той же сессии без перезапуска.
static void PollOptions() {
    static int counter = 0;
    if (!zoptions || ++counter < 30) return;
    counter = 0;

    bool immortalOff = zoptions->ReadInt("zMiniPlugs", "ImmortalOff", 1) != 0;
    if (immortalOff != g_immortalOff) {
        g_immortalOff = immortalOff;
        if (!g_immortalOff)
            RestoreImmortalFlag();
    }

    bool consoleAdds = zoptions->ReadInt("zMiniPlugs", "ConsoleAdds", 1) != 0;
    if (consoleAdds != g_consoleAdds) {
        g_consoleAdds = consoleAdds;
        if (!g_consoleAdds) {
            g_marvinKeysOn = false;
            g_controlPending = false;
        }
    }
}

void Game_Entry() {}

void Game_Init() {
    if (!zoptions) return;

    g_immortalOff = ReadOptionWithDefault("ImmortalOff", 1);
    g_consoleAdds = ReadOptionWithDefault("ConsoleAdds", 1);

    cmd << "[zMiniPlugs] ImmortalOff = " << (g_immortalOff ? "on" : "off")
        << ", ConsoleAdds = " << (g_consoleAdds ? "on" : "off") << endl;
}
void Game_Exit() {}

void Game_PreLoop() {}

void Game_Loop() {
    PollOptions();
    EnsureConsoleHints();

    if (g_immortalOff)
        StripImmortalFlag();

    if (g_consoleAdds) {
        PollConsoleInput();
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
    EnsureConsoleHints();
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
