META
{
  Parser = Menu;
  After = zUnionMenu.d;
  Namespace = zMiniPlugs
};

const string SECTION = "zMiniPlugs";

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
  text[0]          = "zMiniPlugs";
  text[1]          = "Configure zMiniPlugs settings";
  onselaction[0]   = SEL_ACTION_STARTMENU;
  onselaction_s[0] = "zMiniPlugs:MENU_SAMPLEPLUGIN_SETTINGS";
};

instance MENU_SAMPLEPLUGIN_SETTINGS(C_MENU_DEF)
{
  backpic   = MENU_BACK_PIC;
  items[0]  = "zMiniPlugs:MENUITEM_HEADLINE";
  items[1]  = "zMiniPlugs:MENUITEM_IMMORTALOFF";
  items[2]  = "zMiniPlugs:MENUITEM_IMMORTALOFF_CHOICE";
  items[3]  = "zMiniPlugs:MENUITEM_CCONTROL";
  items[4]  = "zMiniPlugs:MENUITEM_CCONTROL_CHOICE";
  items[5]  = "zMiniPlugs:MENUITEM_CWINDOW";
  items[6]  = "zMiniPlugs:MENUITEM_CWINDOW_CHOICE";
  items[7]  = "zMiniPlugs:MENUITEM_CMARVIN";
  items[8]  = "zMiniPlugs:MENUITEM_CMARVIN_CHOICE";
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
    "zMiniPlugs - Настройки",
    "zMiniPlugs - Settings",
    "zMiniPlugs - Einstellungen",
    "zMiniPlugs - Ustawienia"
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

// ---- ImmortalOff ----
instance MENUITEM_IMMORTALOFF(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY;
  text[0] = "ImmortalOff";
};

instance MENUITEM_IMMORTALOFF_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY;
  onchgsetoption        = "ImmortalOff";
  onchgsetoptionsection = SECTION;
  text[0] = Str_GetLocalizedString(
    "выкл|вкл",
    "off|on",
    "aus|an",
    "wył.|wł."
  );
};

// ---- cControl ----
instance MENUITEM_CCONTROL(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY;
  posy += MENU_DY;
  text[0] = "cControl";
};

instance MENUITEM_CCONTROL_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY;
  posy += MENU_DY;
  onchgsetoption        = "cControl";
  onchgsetoptionsection = SECTION;
  text[0] = Str_GetLocalizedString(
    "выкл|вкл",
    "off|on",
    "aus|an",
    "wył.|wł."
  );
};

// ---- cWindow ----
instance MENUITEM_CWINDOW(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY;
  posy += MENU_DY;
  posy += MENU_DY;
  text[0] = "cWindow";
};

instance MENUITEM_CWINDOW_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY;
  posy += MENU_DY;
  posy += MENU_DY;
  onchgsetoption        = "cWindow";
  onchgsetoptionsection = SECTION;
  text[0] = Str_GetLocalizedString(
    "выкл|вкл",
    "off|on",
    "aus|an",
    "wył.|wł."
  );
};

// ---- cMarvin ----
instance MENUITEM_CMARVIN(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy += MENU_DY;
  posy += MENU_DY;
  posy += MENU_DY;
  posy += MENU_DY;
  text[0] = "cMarvin";
};

instance MENUITEM_CMARVIN_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY;
  posy += MENU_DY;
  posy += MENU_DY;
  posy += MENU_DY;
  onchgsetoption        = "cMarvin";
  onchgsetoptionsection = SECTION;
  text[0] = Str_GetLocalizedString(
    "выкл|вкл",
    "off|on",
    "aus|an",
    "wył.|wł."
  );
};
