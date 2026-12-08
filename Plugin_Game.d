META
{
    Parser = Game;
    MergeMode = true;
    Engine = G2A;
};

// The game's standard aivar slots hold trained values:
// 81 strength, 82 dexterity, 83 max mana, 84-87 weapon talents.

func int zUnBonusTrain_GetRealAttribute(var C_NPC oth, var int attrib)
{
    if (attrib == ATR_STRENGTH) { return oth.aivar[REAL_STRENGTH]; }
    else if (attrib == ATR_DEXTERITY) { return oth.aivar[REAL_DEXTERITY]; }
    else if (attrib == ATR_MANA_MAX) { return oth.aivar[REAL_MANA_MAX]; };
    return -1;
};

func int zUnBonusTrain_GetAttribute(var C_NPC oth, var int attrib)
{
    if (attrib == ATR_STRENGTH) { return oth.attribute[ATR_STRENGTH]; }
    else if (attrib == ATR_DEXTERITY) { return oth.attribute[ATR_DEXTERITY]; }
    else if (attrib == ATR_MANA_MAX) { return oth.attribute[ATR_MANA_MAX]; };
    return -1;
};

func int zUnBonusTrain_GetRealTalent(var C_NPC oth, var int talent)
{
    if (talent == NPC_TALENT_1H) { return oth.aivar[REAL_TALENT_1H]; }
    else if (talent == NPC_TALENT_2H) { return oth.aivar[REAL_TALENT_2H]; }
    else if (talent == NPC_TALENT_BOW) { return oth.aivar[REAL_TALENT_BOW]; }
    else if (talent == NPC_TALENT_CROSSBOW) { return oth.aivar[REAL_TALENT_CROSSBOW]; };
    return -1;
};

func int zUnBonusTrain_GetHitChance(var C_NPC oth, var int talent)
{
    if (talent == NPC_TALENT_1H) { return oth.Hitchance[NPC_TALENT_1H]; }
    else if (talent == NPC_TALENT_2H) { return oth.Hitchance[NPC_TALENT_2H]; }
    else if (talent == NPC_TALENT_BOW) { return oth.Hitchance[NPC_TALENT_BOW]; }
    else if (talent == NPC_TALENT_CROSSBOW) { return oth.Hitchance[NPC_TALENT_CROSSBOW]; };
    return -1;
};

func void zUnBonusTrain_ModAttribute(var C_NPC oth, var int attrib, var int points)
{
    if (attrib == ATR_STRENGTH) {
        oth.attribute[ATR_STRENGTH] = oth.attribute[ATR_STRENGTH] + points;
    } else if (attrib == ATR_DEXTERITY) {
        oth.attribute[ATR_DEXTERITY] = oth.attribute[ATR_DEXTERITY] + points;
    } else if (attrib == ATR_MANA_MAX) {
        oth.attribute[ATR_MANA_MAX] = oth.attribute[ATR_MANA_MAX] + points;
    };
};

func string zUnBonusTrain_AttributeName(var int attrib)
{
    if (attrib == ATR_STRENGTH) { return "Strength"; }
    else if (attrib == ATR_DEXTERITY) { return "Dexterity"; }
    else if (attrib == ATR_MANA_MAX) { return "Mana"; };
    return "Unknown";
};

func string zUnBonusTrain_TalentName(var int talent)
{
    if (talent == NPC_TALENT_1H) { return "One-Handed"; }
    else if (talent == NPC_TALENT_2H) { return "Two-Handed"; }
    else if (talent == NPC_TALENT_BOW) { return "Bow"; }
    else if (talent == NPC_TALENT_CROSSBOW) { return "Crossbow"; };
    return "Unknown";
};

func int B_TeachAttributePoints(var C_NPC slf, var C_NPC oth, var int attrib, var int points, var int teacherMAX)
{
    if (!zUnBonusTrain_IsEnabled()) {
        return B_TeachAttributePoints_old(slf, oth, attrib, points, teacherMAX);
    };

    var int realAttr;
    var int attr;
    realAttr = zUnBonusTrain_GetRealAttribute(oth, attrib);
    attr = zUnBonusTrain_GetAttribute(oth, attrib);

    if (realAttr == -1 || attr == -1) {
        return B_TeachAttributePoints_old(slf, oth, attrib, points, teacherMAX);
    };

    var int diff;
    diff = realAttr - attr;

    if (!zUnBonusTrain_TrainerMaxAgainstEffective()) {
        zUnBonusTrain_ModAttribute(oth, attrib, diff);
    };

    var int result;
    result = B_TeachAttributePoints_old(slf, oth, attrib, points, teacherMAX);

    if (!zUnBonusTrain_TrainerMaxAgainstEffective()) {
        zUnBonusTrain_ModAttribute(oth, attrib, -diff);
    };

    if (result == FALSE) {
        return FALSE;
    };

    B_RaiseRealAttributeLearnCounter(oth, attrib, points);

    if (zUnBonusTrain_ShowStatsWhenTraining()) {
        var string msg;
        msg = ConcatStrings(zUnBonusTrain_AttributeName(attrib), " trained: ");
        msg = ConcatStrings(msg, IntToString(realAttr));
        msg = ConcatStrings(msg, " -> ");
        msg = ConcatStrings(msg, IntToString(zUnBonusTrain_GetRealAttribute(oth, attrib)));
        msg = ConcatStrings(msg, "   effective: ");
        msg = ConcatStrings(msg, IntToString(attr));
        msg = ConcatStrings(msg, " -> ");
        msg = ConcatStrings(msg, IntToString(zUnBonusTrain_GetAttribute(oth, attrib)));
        PrintScreen(msg, 5, 5, FONT_SCREEN, 5);
    };

    return result;
};

func int B_TeachFightTalentPercent(var C_NPC slf, var C_NPC oth, var int talent, var int percent, var int teacherMAX)
{
    if (!zUnBonusTrain_IsEnabled()) {
        return B_TeachFightTalentPercent_old(slf, oth, talent, percent, teacherMAX);
    };

    var int realTalent;
    var int fightSkill;
    realTalent = zUnBonusTrain_GetRealTalent(oth, talent);
    fightSkill = zUnBonusTrain_GetHitChance(oth, talent);

    if (realTalent == -1 || fightSkill == -1) {
        return B_TeachFightTalentPercent_old(slf, oth, talent, percent, teacherMAX);
    };

    var int diff;
    diff = realTalent - fightSkill;

    if (!zUnBonusTrain_TrainerMaxAgainstEffective()) {
        B_AddFightSkill(oth, talent, diff);
    };

    var int result;
    result = B_TeachFightTalentPercent_old(slf, oth, talent, percent, teacherMAX);

    if (!zUnBonusTrain_TrainerMaxAgainstEffective()) {
        B_AddFightSkill(oth, talent, -diff);
    };

    if (result == FALSE) {
        return FALSE;
    };

    // An untrained weapon skill has an effective baseline of 10%.
    var int raiseTo;
    raiseTo = percent;
    if (realTalent < 10) {
        raiseTo = 10 - realTalent + percent;
    };
    B_RaiseRealFightTalentPercent(oth, talent, raiseTo);

    if (zUnBonusTrain_ShowStatsWhenTraining()) {
        var string msg;
        msg = ConcatStrings(zUnBonusTrain_TalentName(talent), " trained: ");
        msg = ConcatStrings(msg, IntToString(realTalent));
        msg = ConcatStrings(msg, " -> ");
        msg = ConcatStrings(msg, IntToString(zUnBonusTrain_GetRealTalent(oth, talent)));
        msg = ConcatStrings(msg, "   effective: ");
        msg = ConcatStrings(msg, IntToString(fightSkill));
        msg = ConcatStrings(msg, " -> ");
        msg = ConcatStrings(msg, IntToString(zUnBonusTrain_GetHitChance(oth, talent)));
        PrintScreen(msg, 5, 5, FONT_SCREEN, 5);
    };

    return result;
};

func void B_RaiseAttribute(var C_NPC oth, var int attrib, var int points)
{
    if (!zUnBonusTrain_IsEnabled()) {
        B_RaiseAttribute_old(oth, attrib, points);
        return;
    };

    var int oldReal;
    oldReal = zUnBonusTrain_GetRealAttribute(oth, attrib);
    B_RaiseAttribute_old(oth, attrib, points);

    if (oldReal != -1) {
        var int diff;
        diff = zUnBonusTrain_GetRealAttribute(oth, attrib) - oldReal;
        B_RaiseRealAttributeLearnCounter(oth, attrib, -diff);
    };
};

func void B_RaiseFightTalent(var C_NPC oth, var int talent, var int percent)
{
    if (!zUnBonusTrain_IsEnabled()) {
        B_RaiseFightTalent_old(oth, talent, percent);
        return;
    };

    var int oldReal;
    oldReal = zUnBonusTrain_GetRealTalent(oth, talent);
    B_RaiseFightTalent_old(oth, talent, percent);

    if (oldReal != -1) {
        var int diff;
        diff = zUnBonusTrain_GetRealTalent(oth, talent) - oldReal;
        B_RaiseRealFightTalentPercent(oth, talent, -diff);
    };
};

func void B_BlessAttribute(var C_NPC oth, var int attrib, var int points)
{
    if (!zUnBonusTrain_IsEnabled()) {
        B_BlessAttribute_old(oth, attrib, points);
        return;
    };

    var int oldReal;
    oldReal = zUnBonusTrain_GetRealAttribute(oth, attrib);
    B_BlessAttribute_old(oth, attrib, points);

    if (oldReal != -1) {
        var int diff;
        diff = zUnBonusTrain_GetRealAttribute(oth, attrib) - oldReal;
        B_RaiseRealAttributeLearnCounter(oth, attrib, -diff);
    };
};
