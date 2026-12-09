META
{
  Parser = Menu;
  After = zUnionMenu.d;
  Namespace = zFirtsPerson
};

const string SECTION = "zFirtsPerson";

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
  text[0]          = "zFirtsPerson";
  text[1]          = "Configure zFirtsPerson settings";
  onselaction[0]   = SEL_ACTION_STARTMENU;
  onselaction_s[0] = "zFirtsPerson:MENU_ZFIRSTPERSON_SETTINGS";
};

instance MENU_ZFIRSTPERSON_SETTINGS(C_MENU_DEF)
{
  backpic   = MENU_BACK_PIC;
  items[0]  = "zFirtsPerson:MENUITEM_HEADLINE";
  items[1]  = "zFirtsPerson:MENUITEM_ENABLED";
  items[2]  = "zFirtsPerson:MENUITEM_ENABLED_CHOICE";
  items[3]  = "zFirtsPerson:MENUITEM_CAMERA_HEIGHT";
  items[4]  = "zFirtsPerson:MENUITEM_CAMERA_HEIGHT_SLIDER";
  items[5]  = "zFirtsPerson:MENUITEM_NECK_FORWARD";
  items[6]  = "zFirtsPerson:MENUITEM_NECK_FORWARD_SLIDER";
  items[7]  = "zFirtsPerson:MENUITEM_CAMERA_FORWARD";
  items[8]  = "zFirtsPerson:MENUITEM_CAMERA_FORWARD_SLIDER";
  items[9]  = "zFirtsPerson:MENUITEM_FOV";
  items[10] = "zFirtsPerson:MENUITEM_FOV_SLIDER";
  items[11] = "zFirtsPerson:MENUITEM_NEAR_CLIP";
  items[12] = "zFirtsPerson:MENUITEM_NEAR_CLIP_SLIDER";
  items[13] = "zFirtsPerson:MENUITEM_BIP_ROTATION";
  items[14] = "zFirtsPerson:MENUITEM_BIP_ROTATION_CHOICE";
  items[15] = "zFirtsPerson:MENUITEM_MOB_PARENT";
  items[16] = "zFirtsPerson:MENUITEM_MOB_PARENT_CHOICE";
  items[17] = "zFirtsPerson:MENUITEM_FREE_ROTATION";
  items[18] = "zFirtsPerson:MENUITEM_FREE_ROTATION_CHOICE";
  items[19] = "UNION_MENUITEM_BACK";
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
    "zFirtsPerson - Настройки",
    "zFirtsPerson - Settings",
    "zFirtsPerson - Einstellungen",
    "zFirtsPerson - Ustawienia"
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
  text[0] = Str_GetLocalizedString(
    "Включение плагина",
    "Plugin enabled",
    "Plugin aktiviert",
    "Wtyczka włączona"
  );
};

instance MENUITEM_ENABLED_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy += MENU_DY;
  onchgsetoption        = "Enabled";
  onchgsetoptionsection = SECTION;
  text[0] = Str_GetLocalizedString(
    "выкл|вкл",
    "off|on",
    "aus|an",
    "wył.|wł."
  );
};

instance C_MENUITEM_SLIDER_BASE(C_MENU_ITEM_DEF)
{
  backpic = MENU_SLIDER_BACK_PIC;
  type = MENU_ITEM_SLIDER;
  text[0] = "";
  fontname = MENU_FONT_SMALL;
  posx = 5500;
  dimx = 2000;
  dimy = MENU_SLIDER_DY;
  onchgsetoptionsection = SECTION;
  userString[0] = MENU_SLIDER_POS_PIC;
  flags = flags & ~IT_SELECTABLE;
  flags = flags | IT_TXT_CENTER;
};

instance MENUITEM_CAMERA_HEIGHT(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 2;
  text[0] = Str_GetLocalizedString(
    "Высота камеры",
    "Camera height",
    "Kamerahöhe",
    "Wysokość kamery"
  );
};

instance MENUITEM_CAMERA_HEIGHT_SLIDER(C_MENU_ITEM_DEF)
{
  C_MENUITEM_SLIDER_BASE();
  posy = MENU_START_Y + MENU_DY * 2 + MENU_SLIDER_YPLUS;
  onchgsetoption = "kCameraHeightOffset";
  // 7 positions, stored by the engine as index / 7.
  userFloat[0] = 7;
};

instance MENUITEM_NECK_FORWARD(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 3;
  text[0] = Str_GetLocalizedString(
    "Сдвиг шеи при взгляде вниз",
    "Neck shift when looking down",
    "Nackenversatz beim Blick nach unten",
    "Przesunięcie szyi przy patrzeniu w dół"
  );
};

instance MENUITEM_NECK_FORWARD_SLIDER(C_MENU_ITEM_DEF)
{
  C_MENUITEM_SLIDER_BASE();
  posy = MENU_START_Y + MENU_DY * 3 + MENU_SLIDER_YPLUS;
  onchgsetoption = "kNeckForwardMaximum";
  // 10 positions, stored by the engine as index / 10.
  userFloat[0] = 10;
};

instance MENUITEM_CAMERA_FORWARD(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 4;
  text[0] = Str_GetLocalizedString(
    "Смещение камеры вперёд",
    "Camera forward offset",
    "Kameraversatz nach vorn",
    "Przesunięcie kamery do przodu"
  );
};

instance MENUITEM_CAMERA_FORWARD_SLIDER(C_MENU_ITEM_DEF)
{
  C_MENUITEM_SLIDER_BASE();
  posy = MENU_START_Y + MENU_DY * 4 + MENU_SLIDER_YPLUS;
  onchgsetoption = "kCameraForwardOffset";
  // 6 positions, stored by the engine as index / 6.
  userFloat[0] = 6;
};

instance MENUITEM_FOV(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 5;
  text[0] = Str_GetLocalizedString(
    "Горизонтальный FOV",
    "Horizontal FOV",
    "Horizontaler FOV",
    "Poziomy FOV"
  );
};

instance MENUITEM_FOV_SLIDER(C_MENU_ITEM_DEF)
{
  C_MENUITEM_SLIDER_BASE();
  posy = MENU_START_Y + MENU_DY * 5 + MENU_SLIDER_YPLUS;
  onchgsetoption = "kHorizontalFovDegrees";
  // 9 positions, stored by the engine as index / 9.
  userFloat[0] = 9;
};

instance MENUITEM_NEAR_CLIP(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 6;
  text[0] = Str_GetLocalizedString(
    "Ближняя плоскость отсечения",
    "Near clip plane",
    "Nahe Clipping-Ebene",
    "Bliska płaszczyzna obcięcia"
  );
};

instance MENUITEM_NEAR_CLIP_SLIDER(C_MENU_ITEM_DEF)
{
  C_MENUITEM_SLIDER_BASE();
  posy = MENU_START_Y + MENU_DY * 6 + MENU_SLIDER_YPLUS;
  onchgsetoption = "kNearClipZ";
  // 10 positions, stored by the engine as index / 10.
  userFloat[0] = 10;
};

instance MENUITEM_BIP_ROTATION(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 7;
  text[0] = Str_GetLocalizedString(
    "Поворот корпуса в движении",
    "Rotation of the body while moving",
    "Körperdrehung in Bewegung",
    "Obrót ciała w ruchu"
  );
};

instance MENUITEM_BIP_ROTATION_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy = MENU_START_Y + MENU_DY * 7 + MENU_CHOICE_YPLUS;
  onchgsetoption        = "XBipRotation";
  onchgsetoptionsection = SECTION;
  // 9 entries, 0..80%, step 10%.
  text[0] = "0%|10%|20%|30%|40%|50%|60%|70%|80%";
};

instance MENUITEM_MOB_PARENT(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 8;
  text[0] = Str_GetLocalizedString(
    "Кость поворота в позах",
    "Rotation bone in poses",
    "Drehknochen in Posen",
    "Kość obrotu w pozach"
  );
};

instance MENUITEM_MOB_PARENT_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy = MENU_START_Y + MENU_DY * 8 + MENU_CHOICE_YPLUS;
  onchgsetoption        = "XRotationMobParent";
  onchgsetoptionsection = SECTION;
  text[0] = "Bip01|Bip01 Pelvis|Bip01 Spine|Bip01 Neck|Bip01 Head";
};

instance MENUITEM_FREE_ROTATION(C_MENU_ITEM)
{
  C_MENU_ITEM_TEXT_BASE();
  posy = MENU_START_Y + MENU_DY * 9;
  text[0] = Str_GetLocalizedString(
    "Поворот обзора от тела",
    "Turning the view away from the body",
    "Blickdrehung vom Körper weg",
    "Obrót widoku od ciała"
  );
};

instance MENUITEM_FREE_ROTATION_CHOICE(C_MENU_ITEM_DEF)
{
  C_MENUITEM_CHOICE_BASE();
  posy = MENU_START_Y + MENU_DY * 9 + MENU_CHOICE_YPLUS;
  onchgsetoption        = "XFreeRotation";
  onchgsetoptionsection = SECTION;
  // 19 entries, 0..180 degrees, step 10. 0 keeps the view on the body.
  text[0] = "0|10|20|30|40|50|60|70|80|90|100|110|120|130|140|150|160|170|180";
};
