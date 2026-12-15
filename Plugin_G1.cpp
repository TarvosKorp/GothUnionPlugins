// zMiniPlugs — набор мини-плагинов на Union SDK (Gothic 1, Classic).
// Порт с Plugin_G2A.cpp: те же опции, команды консоли и горячие клавиши.
// Отличия от G2A: адреса хуков (G1 Classic), блокировка экрана статуса при Alt+B
// и воскрешение NPC через штатное скриптовое состояние ZS_Unconscious.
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
// Горячие клавиши при включённом «cheat marvin»:
//   Alt+B — edit abilities,  Alt+F — edit focus,  Alt+K — kill,  Alt+T — toggle desktop,
//   Alt+R — воскресить,  J — распорядок дня,  K / F8 — с автоповтором,
//   F4, F5, F6, F9, G, O, T — как в marvin-mode.

namespace GOTHIC_ENGINE {

// ---- состояние опций ----
static bool g_immortalOff = true;
static bool g_consoleAdds = true;

// ---- состояние «cheat marvin» / «cheat control» ----
static bool g_marvinKeysOn   = false;
static bool g_controlPending = false;
static int  g_controlWait    = 0;

// Бит NPC_FLAG_IMMORTAL (1 << 1)
static const int MINI_NPC_FLAG_IMMORTAL = 1 << 1;

// BS_LIE (упавший / лежащий)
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

// ---- Блокировка экрана статуса ----
// В G1 клавиша B открывает экран характеристик, и игра не учитывает Alt. Пока удерживается Alt
// и включён «cheat marvin», открытие экрана статуса подавляется (Alt+B для edit abilities).
void __fastcall Hook_oCNpc_OpenScreen_Status(oCNpc* _this, void* _edx);
CInvoke<void(__fastcall*)(oCNpc*, void*)> Ivk_oCNpc_OpenScreen_Status(
    0x0069A400,
    Hook_oCNpc_OpenScreen_Status,
    IVK_AUTO
);

void __fastcall Hook_oCNpc_OpenScreen_Status(oCNpc* _this, void* _edx) {
    if (g_consoleAdds && g_marvinKeysOn &&
        (zKeyPressed(KEY_LMENU) || zKeyPressed(KEY_RMENU)))
        return;
    Ivk_oCNpc_OpenScreen_Status(_this, _edx);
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

// J: распорядок дня. Без фокуса — спрятать информацию.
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
// Режим scripted: NPC поднимает скрипт ZS_Unconscious. Мы ждём, пока закончится анимация подъёма, после чего
// выходим из состояния досрочно (без «ступора») и откатываем побочные эффекты скрипта: aiscriptvars NPC и опыт ГГ.
// Режим запасной (в скриптах нет ZS_Unconscious): подъём запускается событием EV_STANDUP, а если оно
// не помогло — анимация t_fallen_2_stand / t_fallenb_2_stand запускается вручную.
// В обоих режимах очередь событий (EM), AI-состояние и распорядок трогаются ТОЛЬКО после подъёма.
struct MiniDelayedRtn {
    oCNpc* npc;
    int    age;
    bool   deadB;         // лежал на спине (s_fallenb) или на животе (s_fallen)
    bool   scripted;      // подъём делает скрипт ZS_Unconscious
    bool   sawLying;      // уже видели NPC лежащим или встающим
    bool   standStarted;  // (запасной режим) событие подъёма уже отправлено
    int    standFrame;    // на каком кадре отправлено
    bool   fallbackDone;  // ручной запуск анимации уже был
    int    aiv[50];       // снимок aiscriptvars NPC до запуска скрипта
    unsigned long heroExp; // снимок опыта и LP ГГ
    unsigned long heroLp;
    int    heroLevel;
};

static const int MINI_STAND_START_FRAME = 2;    // (запасной режим) через сколько кадров запускать подъём
static const int MINI_STAND_FALLBACK    = 4;    // (запасной режим) через сколько кадров проверить, начался ли подъём
static const int MINI_RTN_MIN_FRAMES   = 20;   // не раньше чем через столько кадров
static const int MINI_RTN_TIMEOUT      = 300;  // предел ожидания подъёма (кадры)
static const int MINI_MAX_DELAYED      = 16;
static MiniDelayedRtn g_delayedRtns[MINI_MAX_DELAYED];
static int g_delayedCount = 0;

static void QueueDelayedRtn(oCNpc* npc, bool deadB, bool scripted) {
    int idx = -1;
    for (int i = 0; i < g_delayedCount; i++)
        if (g_delayedRtns[i].npc == npc) { idx = i; break; }

    if (idx < 0) {
        if (g_delayedCount >= MINI_MAX_DELAYED) return;
        idx = g_delayedCount++;
    }

    MiniDelayedRtn& r = g_delayedRtns[idx];
    r.npc = npc;
    r.age = 0;
    r.deadB = deadB;
    r.scripted = scripted;
    r.sawLying = false;
    r.standStarted = false;
    r.standFrame = 0;
    r.fallbackDone = false;
    memcpy(r.aiv, npc->aiscriptvars, sizeof(r.aiv));
    r.heroExp = player ? player->experience_points : 0;
    r.heroLp = player ? player->learn_points : 0;
    r.heroLevel = player ? player->level : 0;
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

        int age = ++g_delayedRtns[i].age;

        oCAniCtrl_Human* ac = npc->anictrl;
        zCModel* model = npc->GetModel();

        // Анимация подъёма; у некоторых монстров нет отдельной «B»-версии — берём обычную
        int standAni = 0;
        if (ac) {
            standAni = g_delayedRtns[i].deadB ? ac->t_fallenb_2_stand : ac->t_fallen_2_stand;
            if (standAni <= 0)
                standAni = ac->t_fallen_2_stand;
        }

        if (!g_delayedRtns[i].scripted) {
            // Запасной режим, шаг 1: штатное событие подъёма
            if (!g_delayedRtns[i].standStarted && age >= MINI_STAND_START_FRAME) {
                zCEventManager* em = npc->GetEM();
                if (em) {
                    oCMsgMovement* msg = new oCMsgMovement(oCMsgMovement::EV_STANDUP, 0);
                    em->OnMessage(msg, npc);
                }
                g_delayedRtns[i].standStarted = true;
                g_delayedRtns[i].standFrame = age;
            }

            // Шаг 2: если NPC всё ещё лежит и анимация не идёт — запускаем её вручную
            if (g_delayedRtns[i].standStarted && !g_delayedRtns[i].fallbackDone &&
                age >= g_delayedRtns[i].standFrame + MINI_STAND_FALLBACK) {
                g_delayedRtns[i].fallbackDone = true;
                if (ac && model && standAni > 0 && ac->IsFallen()) {
                    zCModelAni* a = model->GetAniFromAniID(standAni);
                    if (!(a && model->IsAniActive(a)))
                        model->StartAni(standAni, 0);
                }
            }
        }

        // Идёт ли ещё анимация подъёма
        bool animPlaying = false;
        if (model && standAni > 0) {
            zCModelAni* a = model->GetAniFromAniID(standAni);
            animPlaying = a && model->IsAniActive(a);
        }

        // Замечаем, что NPC действительно лежал / вставал, чтобы не выйти раньше времени
        if (animPlaying || (ac && ac->IsFallen()))
            g_delayedRtns[i].sawLying = true;

        bool risen = g_delayedRtns[i].sawLying && ac && !animPlaying && !ac->IsFallen();

        if (age < MINI_RTN_MIN_FRAMES || (!risen && age < MINI_RTN_TIMEOUT)) {
            i++;
            continue;
        }

        MiniDelayedRtn r = g_delayedRtns[i];
        RemoveDelayed(i);

        npc->ClearEM();
        npc->state.ClearAIState();

        // Откат побочных эффектов ZS_Unconscious (опыт за «избиение», флаги поражения)
        if (r.scripted) {
            memcpy(npc->aiscriptvars, r.aiv, sizeof(r.aiv));
            if (player && player->level == r.heroLevel) {
                player->experience_points = r.heroExp;
                player->learn_points = r.heroLp;
            }
        }

        npc->state.StartRtnState(1);
    }
}

// ---- cheat resurrect ----
// NPC: HP = 1, BS_LIE, анимация Fallen/FallenB, а дальше NPC переводится в штатное
// скриптовое состояние ZS_Unconscious: оно играет подъём, а мы досрочно из него выходим (см. выше).
// Чтобы скрипт не считал ГГ обидчиком, перед запуском обнуляем врага и параметры other/victim у состояния.
// ГГ: всё сразу. Также возвращается штатный режим выравнивания по поверхности
// (zMV_DO_SURFACE_ALIGN): у мёртвого тело наклоняется по склону, и этот режим сам не возвращается.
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
        deadB = ac->IsStateAniActive(ac->s_dead2) != 0 || ac->IsStateAniActive(ac->s_fallenb) != 0;

    // 1. Выравнивание по поверхности для живого + сброс текущего наклона
    if (ac)
        ac->zMV_DO_SURFACE_ALIGN = ac->defaultSurfaceAlign;
    target->ResetXZRotationsWorld();
    target->SetPhysicsEnabled(1);
    if (ac)
        ac->SetPhysicsEnabled(1);

    // 2. Здоровье, сброс событий и мёртвого AI-состояния, телосложение BS_LIE
    target->attribute[0] = 1;           // NPC_ATR_HITPOINTS
    target->ClearEM();
    target->state.ClearAIState();
    target->SetBodyState(MINI_BS_LIE);

    // 3. Лежачая фаза, из которой персонаж встаёт
    if (ac && model) {
        int fallenAni = deadB ? ac->s_fallenb : ac->s_fallen;
        if (fallenAni <= 0)
            fallenAni = ac->s_fallen;
        if (fallenAni > 0)
            model->StartAni(fallenAni, 0);
    }

    // 4. ГГ — возвращаем управление сразу; NPC — штатное состояние «без сознания»
    if (target == player) {
        target->SetMovLock(0);
    } else {
        int zsUnconscious = parser ? parser->GetIndex("ZS_UNCONSCIOUS") : 0;
        if (zsUnconscious > 0) {
            // Снимок побочных эффектов — до запуска скрипта
            QueueDelayedRtn(target, deadB, true);
            // Никто не «избил» NPC: обидчика нет, other/victim состояния — сам NPC
            target->enemy = Null;
            target->state.parOther = target;
            target->state.parVictim = target;
            target->state.StartAIState(zsUnconscious, 0, 0, 1.0f, 0);
        } else {
            QueueDelayedRtn(target, deadB, false);
        }
    }

    // Возвращаем нейтральное лицо
    target->StartFaceAni("S_NEUTRAL", 1.0f, -1.0f);

    return true;
}

// ---- cheat control: отложенное нажатие O (после закрытия консоли) ----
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
// Выполнение консольной команды с активным game_testmode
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

// Alt+F: edit focus — нужна цель в фокусе
static void EditFocus() {
    if (!player) return;

    if (!player->GetFocusVob()) {
        MiniPrint("edit focus: no focus");
        return;
    }
    RunConsole("edit focus");
}

// Клавиша с автоповтором при удержании (K, F8)
static void PressRepeating(int key, unsigned long& lastTick) {
    if (zKeyToggled(key)) {
        PressMarvinKey(key);
        lastTick = GetTickCount();
        return;
    }
    if (zKeyPressed(key)) {
        unsigned long now = GetTickCount();
        if (now - lastTick >= MINI_REPEAT_MS) {
            PressMarvinKey(key);
            lastTick = now;
        }
    }
}

static void ProcessMarvinKeys() {
    if (!ogame || !zinput) return;

    // F отслеживаем независимо от zKeyToggled (его может «съесть» другой плагин раньше нас):
    // берём и состояние игры, и сырое состояние клавиши Windows; фронт считаем каждый кадр.
    static bool prevF = false;
    bool nowF  = zKeyPressed(KEY_F) || (GetAsyncKeyState('F') & 0x8000) != 0;
    bool fEdge = nowF && !prevF;
    prevF = nowF;

    // При открытой консоли буквы — это ввод текста.
    if (zcon && zcon->IsVisible()) return;

    bool engineHandles = ogame->game_testmode != 0;
    bool alt = zKeyPressed(KEY_LMENU) || zKeyPressed(KEY_RMENU);

    if (alt) {
        // С Alt работают только комбинации; обычные клавиши ниже не обрабатываются.
        if (zKeyToggled(KEY_B))             { RunConsole("edit abilities"); return; }
        if (zKeyToggled(KEY_F) || fEdge)    { EditFocus();                   return; }
        if (zKeyToggled(KEY_R))             { ResurrectFocus();              return; }
        if (zKeyToggled(KEY_K))             { RunConsole("kill");            return; }
        if (zKeyToggled(KEY_T))             { RunConsole("toggle desktop");  return; }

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

// Хук на zCConsole::Evaluate: перехватываем свои команды, оставляя штатное поведение консоли
// (очистку строки и вывод подтверждения). Адрес — для Gothic 1 Classic (из ZenGin/Gothic_I_Classic/API/zConsole.h).
int __fastcall Hook_zCConsole_Evaluate(zCConsole* _this, void* _edx, const zSTRING& in);
CInvoke<int(__fastcall*)(zCConsole*, void*, const zSTRING&)> Ivk_zCConsole_Evaluate(
    0x006DB5D0,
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
