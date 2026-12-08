META
{
  Parser = Menu;
  After = zUnionMenu.d;
  Namespace = zUnBonusTrain
};

const string SECTION = "zUnBonusTrain";

const int MENU_TEXT_X       = 450;
const int MENU_TEXT_DX      = 8000;
const int MENU_TEXT_DY      = 750;
const int MENU_CHOICE_X     = 6200;
const int MENU_CHOICE_DX    = 1500;
const int MENU_CHOICE_DY    = 350;
const int MENU_CHOICE_YPLUS = 120;
const int MENU_TITLE_Y      = 450;
const int MENU_START_Y      = 1400;
const int MENU_DY           = 550;

instance MENUITEM_UNION_AUTO_ALTERNATIVE_MENU(C_MENU_ITEM_UNION_DEF)
{
  text[0]          = "zUnBonusTrain";
  text[1]          = "Configure independent training settings";
  onselaction[0]   = SEL_ACTION_STARTMENU;
  onselaction_s[0] = "zUnBonusTrain:MENU_UNBONUSTRAN_SETTINGS";
};

instance MENU_UNBONUSTRAN_SETTINGS(C_MENU_DEF)
{
  backpic   = MENU_BACK_PIC;
  items[0]  = "zUnBonusTrain:MENUITEM_HEADLINE";
  items[1]  = "zUnBonusTrain:MENUITEM_ENABLED";
  items[2]  = "zUnBonusTrain:MENUITEM_ENABLED_CHOICE";
  items[3]  = "zUnBonusTrain:MENUITEM_SHOW_STATS";
  items[4]  = "zUnBonusTrain:MENUITEM_SHOW_STATS_CHOICE";
  items[5]  = "zUnBonusTrain:MENUITEM_TRAINER_MAX";
  items[6]  = "zUnBonusTrain:MENUITEM_TRAINER_MAX_CHOICE";
  items[7]  = "zUnBonusTrain:MENUITEM_SHOW_CHAR_MENU";
  items[8]  = "zUnBonusTrain:MENUITEM_SHOW_CHAR_MENU_CHOICE";
  items[9]  = "UNION_MENUITEM_BACK";
  flags     = flags | MENU_SHOW_INFO;
};

instance MENUITEM_HEADLINE(C_MENU_ITEM_DEF)
{
  type    = MENU_ITEM_TEXT;
  posx    = 0;
  posy    = MENU_TITLE_Y;
  dimx    = 8100;
  flags   = flags & ~IT_SELECTABLE;
  flags   = flags | IT_TXT_CENTER;
  text[0] = Str_GetLocalizedString(
    "zUnBonusTrain - Настройки",
    "zUnBonusTrain - Settings",
    "zUnBonusTrain - Einstellungen",
    "zUnBonusTrain - Ustawienia"
  );
};

instance C_MENU_ITEM_TEXT_BASE(C_MENU_ITEM_DEF)
{
  backpic        = MENU_ITEM_BACK_PIC;
  posx           = MENU_TEXT_X;
  posy           = MENU_START_Y;
  dimx           = MENU_TEXT_DX;
  dimy           = MENU_TEXT_DY;
  flags          = flags | IT_EFFECTS_NEXT;
  onselaction[0] = SEL_ACTION_UNDEF;
};

instance C_MENUITEM_CHOICE_BASE(C_MENU_ITEM_DEF)
{
  backpic  = MENU_CHOICE_BACK_PIC;
  type     = MENU_ITEM_CHOICEBOX;
  fontname = MENU_FONT_SMALL;
  posx     = MENU_CHOICE_X;
  posy     = MENU_START_Y + MENU_CHOICE_YPLUS;
  dimx     = MENU_CHOICE_DX;
  dimy     = MENU_CHOICE_DY;
  flags    = flags & ~IT_SELECTABLE;
  flags    = flags | IT_TXT_CENTER;
};

instance MENUITEM_ENABLED(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY;
  text[0] = Str_GetLocalizedString("Включение плагина", "Plugin enabled", "Plugin aktiviert", "Wtyczka włączona");
};

instance MENUITEM_ENABLED_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY;
  onchgsetoption         = "Enabled";
  onchgsetoptionsection  = SECTION;
  text[0] = Str_GetLocalizedString("выкл|вкл", "off|on", "aus|an", "wył.|wł.");
};

instance MENUITEM_SHOW_STATS(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY * 2;
  text[0] = Str_GetLocalizedString(
    "Показывать значения при обучении",
    "Show values when training",
    "Werte beim Training zeigen",
    "Pokazuj wartości przy nauce"
  );
};

instance MENUITEM_SHOW_STATS_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY * 2;
  onchgsetoption         = "ShowStatsWhenTraining";
  onchgsetoptionsection  = SECTION;
  text[0] = Str_GetLocalizedString("выкл|вкл", "off|on", "aus|an", "wył.|wł.");
};

instance MENUITEM_TRAINER_MAX(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY * 3;
  text[0] = Str_GetLocalizedString(
    "Предел учителя по эффективному значению",
    "Trainer limit uses effective value",
    "Lehrerlimit nach effektivem Wert",
    "Limit nauczyciela wg wartości efektywnej"
  );
};

instance MENUITEM_TRAINER_MAX_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY * 3;
  onchgsetoption         = "TrainerMaxAgainstEffective";
  onchgsetoptionsection  = SECTION;
  text[0] = Str_GetLocalizedString("выкл|вкл", "off|on", "aus|an", "wył.|wł.");
};

instance MENUITEM_SHOW_CHAR_MENU(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY * 4;
  text[0] = Str_GetLocalizedString(
    "Показывать обученное в меню персонажа",
    "Show trained values in character menu",
    "Gelernten Wert im Charaktermenü zeigen",
    "Pokazuj wyuczone wartości w karcie postaci"
  );
};

instance MENUITEM_SHOW_CHAR_MENU_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY * 4;
  onchgsetoption         = "ShowRealStatsInCharMenu";
  onchgsetoptionsection  = SECTION;
  text[0] = Str_GetLocalizedString("выкл|вкл", "off|on", "aus|an", "wył.|wł.");
};
