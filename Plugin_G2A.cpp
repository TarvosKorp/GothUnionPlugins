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
static const unsigned long MINI_REPEAT_MS = 50;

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

// ---- Отложенный возврат NPC к распорядку дня ----
// Сначала NPC сам плавно встаёт (s_fallen / s_fallenb -> T_FALLEN_2_STAND), как при обычном
// пробуждении. Сброс AI-состояния (ZS_DEAD) и запуск распорядка делаем ТОЛЬКО после
// подъёма: если сбросить его сразу, движок резко поднимает NPC без анимации.
struct MiniDelayedRtn {
    oCNpc* npc;
    int    age;
};

static const int MINI_RTN_MIN_FRAMES = 20;   // не раньше чем через столько кадров
static const int MINI_RTN_TIMEOUT    = 600;  // предел ожидания подъёма
static const int MINI_MAX_DELAYED    = 16;
static MiniDelayedRtn g_delayedRtns[MINI_MAX_DELAYED];
static int g_delayedCount = 0;

static void QueueDelayedRtn(oCNpc* npc) {
    for (int i = 0; i < g_delayedCount; i++) {
        if (g_delayedRtns[i].npc == npc) {
            g_delayedRtns[i].age = 0;
            return;
        }
    }
    if (g_delayedCount >= MINI_MAX_DELAYED) return;
    g_delayedRtns[g_delayedCount].npc = npc;
    g_delayedRtns[g_delayedCount].age = 0;
    g_delayedCount++;
}

static void RemoveDelayed(int index) {
    g_delayedRtns[index] = g_delayedRtns[g_delayedCount - 1];
    g_delayedCount--;
}

static void ProcessDelayedRtns() {
    for (int i = 0; i < g_delayedCount; ) {
        oCNpc* npc = g_delayedRtns[i].npc;

        // NPC снова убит (или исчез) — ничего не делаем
        if (!npc || npc->attribute[0] <= 0) {
            RemoveDelayed(i);
            continue;
        }

        g_delayedRtns[i].age++;
        int age = g_delayedRtns[i].age;

        // Ждём, пока NPC встанет на ноги
        oCAniCtrl_Human* ac = npc->anictrl;
        bool risen = ac && !ac->IsFallen() && ac->IsStanding();

        if (age < MINI_RTN_MIN_FRAMES || (!risen && age < MINI_RTN_TIMEOUT)) {
            i++;
            continue;
        }

        RemoveDelayed(i);
        npc->state.ClearAIState();
        npc->state.StartRtnState(1);
    }
}

// ---- cheat resurrect ----
// Для NPC: HP = 1, BS_LIE, анимация Fallen/FallenB — NPC сам плавно встаёт, после чего сбрасывается
// AI-состояние и запускается распорядок. Для ГГ всё делается сразу.
// Также возвращается нормальное выравнивание по поверхности: у мёртвого тело наклоняется по склону
// (режим zMV_DO_SURFACE_ALIGN), и этот режим сам не возвращается.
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

    // 1. Выравнивание по поверхности: возвращаем штатный режим для живого персонажа
    // и сбрасываем текущий наклон
    if (ac)
        ac->zMV_DO_SURFACE_ALIGN = ac->defaultSurfaceAlign;
    target->ResetXZRotationsWorld();
    target->SetPhysicsEnabled(1);
    if (ac)
        ac->SetPhysicsEnabled(1);

    // 2. Здоровье, события, телосложение BS_LIE
    target->attribute[0] = 1;           // NPC_ATR_HITPOINTS
    target->ClearEM();
    target->SetBodyState(MINI_BS_LIE);

    // 3. Лежачая фаза (s_fallen / s_fallenb), из которой персонаж плавно встаёт
    if (ac && model)
        model->StartAni(deadB ? ac->s_fallenb : ac->s_fallen, 0);

    // 4. ГГ — возвращаем управление сразу; NPC — сброс AI после подъёма
    if (target == player) {
        target->state.ClearAIState();
        target->SetMovLock(0);
    } else {
        QueueDelayedRtn(target);
    }

    // После смерти остаётся «испуганное» лицо — возвращаем нейтральное
    target->StartFaceAni("S_NEUTRAL", 1.0f, -1.0f);

    return true;
}

// ---- cheat control: отложенное нажатие O ----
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
// Выполнение консольной команды через прямой вызов консоли с активным game_testmode
static void RunConsole(const char* cmdText) {
    if (!zcon || !ogame) return;

    int oldMode = ogame->game_testmode;
    ogame->game_testmode = 1;

    // Если консоль закрыта, временно открываем её для корректного создания окон edit / desktop
    bool wasVisible = zcon->IsVisible() != 0;
    if (!wasVisible)
        zcon->Show();

    zcon->Evaluate(zSTRING(cmdText));

    // Для kill и toggle desktop консоль закрываем сразу (иначе ГГ остаётся заблокированным),
    // а для edit движок сам управляет окном
    if (!wasVisible && (strcmp(cmdText, "kill") == 0 || strcmp(cmdText, "toggle desktop") == 0))
        zcon->Hide();

    ogame->game_testmode = oldMode;
}

// ---- Alt+F: edit focus (отложенный запуск) ----
// Вручную команда работает потому, что консоль уже открыта несколько кадров. Повторяем это:
// открываем консоль, ждём 3 кадра, возвращаем фокус (если потерян) и только тогда выполняем команду.
static bool   g_editFocusPending = false;
static int    g_editFocusWait    = 0;
static zCVob* g_editFocusVob     = Null;

static void StartEditFocus() {
    if (!player || !zcon) return;

    zCVob* vob = player->GetFocusVob();
    if (!vob) {
        MiniPrint("edit focus: no focus");
        MiniLog("edit focus: no focus vob");
        return;
    }

    g_editFocusVob = vob;
    g_editFocusWait = 0;
    g_editFocusPending = true;

    if (!zcon->IsVisible())
        zcon->Show();
}

static void ProcessPendingEditFocus() {
    if (!g_editFocusPending) return;
    if (++g_editFocusWait < 3) return;

    g_editFocusPending = false;
    if (!player || !zcon || !ogame) return;

    if (!player->GetFocusVob() && g_editFocusVob)
        player->SetFocusVob(g_editFocusVob);

    int oldMode = ogame->game_testmode;
    ogame->game_testmode = 1;
    int result = zcon->Evaluate(zSTRING("edit focus"));
    ogame->game_testmode = oldMode;

    cmd << "[zMiniPlugs] edit focus -> " << result << endl;
    g_editFocusVob = Null;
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

    bool engineHandles = ogame->game_testmode != 0;
    bool alt = zKeyPressed(KEY_LMENU) || zKeyPressed(KEY_RMENU);

    if (alt) {
        // С Alt работают только комбинации; обычные клавиши ниже не обрабатываются.
        if (zKeyToggled(KEY_B)) { RunConsole("edit abilities"); return; }
        if (zKeyToggled(KEY_F)) { StartEditFocus();             return; }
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

// Хук на zCConsole::Evaluate: перехватываем свои команды без принудительного закрытия консоли,
// оставляя штатное поведение консоли (очистку строки и вывод подтверждения).
int __fastcall Hook_zCConsole_Evaluate(zCConsole* _this, void* _edx, const zSTRING& in);
CInvoke<int(__fastcall*)(zCConsole*, void*, const zSTRING&)> Ivk_zCConsole_Evaluate(
    ZenDef(0x006D9240, 0x007119D0, 0x007200B0, 0x00784860),
    Hook_zCConsole_Evaluate,
    IVK_AUTO
);

int __fastcall Hook_zCConsole_Evaluate(zCConsole* _this, void* _edx, const zSTRING& in) {
    if (g_consoleAdds) {
        char cmdBuf[128];
        NormalizeCommand(in.ToChar(), cmdBuf, sizeof(cmdBuf));
        if (RunMiniCommand(cmdBuf)) {
            if (_this)
                _this->instr.Clear();
            return 1;
        }
    }
    return Ivk_zCConsole_Evaluate(_this, _edx, in);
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
static bool ReadOptionWithDefault(const char* name, int defaultValue) {
    if (!zoptions->EntryExists("zMiniPlugs", name))
        zoptions->WriteInt("zMiniPlugs", name, defaultValue, 0);
    return zoptions->ReadInt("zMiniPlugs", name, defaultValue) != 0;
}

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
            g_editFocusPending = false;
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
    ProcessDelayedRtns();

    if (g_immortalOff)
        StripImmortalFlag();

    if (g_consoleAdds) {
        ProcessPendingControl();
        ProcessPendingEditFocus();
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
    g_strippedNpcs.DeleteList();
    g_controlPending = false;
    g_editFocusPending = false;
    g_editFocusVob = Null;
    g_delayedCount = 0;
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
