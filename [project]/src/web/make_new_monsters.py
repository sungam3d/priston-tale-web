"""Writes the server monster files (.inf) and monster lists (.spm) of the fields added by
add_new_fields.py. See fields.md at the site root.

  python web\\make_new_monsters.py <server folder>

The newer client has the models but no server data, and the monster pages only give
levels, so the stats are scaled from this server's own monsters of the same tier:
normal monsters from Sathla (Sea of Abyss, level 124), bosses from Midranda (level 130).
HP stays 30000 like every monster of that tier here (the field is a 16-bit value).
"""
import os, sys

ENC = 'cp949'

# file, name (= *이름, used in .spm), model folder, level, race, resist (organic, lightning, ice, fire, poison)
FIRE, CRYS, NURN, OBLV, ABYS = (90, 80, 30, 100, 90), (80, 90, 100, 40, 80), (85, 85, 85, 85, 85), \
    (90, 90, 90, 90, 95), (97, 97, 100, 50, 90)
NORMAL = [
    # Heart of Fire
    ('126_Igniculus', 'Igniculus', 'Igniculus', 126, '디먼', FIRE),
    ('126_LavaArmor', 'Lava Armor', 'LavaArmor', 126, '디먼', FIRE),
    ('127_LavaArcher', 'Lava Archer', 'LavaArcher', 127, '디먼', FIRE),
    ('128_Insec', 'Insec', 'Insec', 128, '디먼', FIRE),
    ('129_LavaGolem', 'Lava Golem', 'LavaGolem', 129, '디먼', FIRE),
    ('130_LavaGiant', 'Lava Giant', 'LavaGiant', 130, '디먼', FIRE),
    ('131_Flamo', 'Flamo', 'Flamo', 131, '디먼', FIRE),
    # Crystal Nest
    ('129_Amesyst', 'Amesyst', 'Amesyst', 129, '디먼', CRYS),
    ('129_QuartzBat', 'Quartz Bat', 'QuartzBat', 129, '디먼', CRYS),
    ('130_QuartzSaurus', 'Quartz Saurus', 'QuartzSaurus', 130, '디먼', CRYS),
    ('130_Korpion', 'Korpion', 'Korpion', 130, '디먼', CRYS),
    ('132_Amonk', 'Amonk', 'Amonk', 132, '디먼', CRYS),
    ('133_UndeadSlave', 'Undead Slave', 'UndeadSlave', 133, '디먼', CRYS),
    ('134_CrystalWraith', 'Crystal Wraith', 'CrystalWrath', 134, '디먼', CRYS),
    # Land of Nurn
    ('134_Tus', 'Tus', 'Toos', 134, '디먼', NURN),
    ('134_Tis', 'Tis', 'Tees', 134, '디먼', NURN),
    ('135_Raeda', 'Raeda', 'Raeda', 135, '디먼', NURN),
    ('136_Granzium', 'Granzium', 'Grangium', 136, '디먼', NURN),
    ('137_Roblanco', 'Roblanco', 'Roblanko', 137, '디먼', NURN),
    ('138_Oblanco', 'Oblanco', 'Oblanko', 138, '디먼', NURN),
    ('139_Silas', 'Silas', 'Sylers', 139, '디먼', NURN),
    # Beach of Oblivion
    ('139_Perma', 'Perma', 'Perma', 139, '디먼', OBLV),
    ('139_Bydream', 'Bydream', 'Bydream', 139, '디먼', OBLV),
    ('140_Mel', 'Mel', 'Mell', 140, '디먼', OBLV),
    ('140_Gem', 'Gem', 'Gem', 140, '디먼', OBLV),
    ('141_Verdom', 'Verdom', 'Virdom', 141, '디먼', OBLV),
    ('142_Materum', 'Materum', 'Marterum', 142, '디먼', OBLV),
    ('143_Moros', 'Moros', 'Moros', 143, '디먼', OBLV),
    ('144_Domina', 'Domina', 'Domina', 144, '언데드', OBLV),
    # Temple of Abyss (this server's Sea of Abyss models)
    ('122_InjuredDey', 'Injured Dey', 'Dey', 122, '디먼', ABYS),
    ('122_InjuredKoon', 'Injured Koon', 'Koon', 122, '디먼', ABYS),
    ('123_InsaneCrios', 'Insane Crios', 'Crios', 123, '디먼', ABYS),
    ('124_BrokenArhdyra', 'Broken Arhdyra', 'Arhdyra', 124, '디먼', ABYS),
    ('125_InjuredSathla', 'Injured Sathla', 'Sathla', 125, '디먼', ABYS),
    ('126_InsaneFaugn', 'Insane Faugn', 'Faugn', 126, '디먼', ABYS),
    ('127_InsaneWitchLord', 'Insane Witch Lord', 'WLord', 127, '디먼', ABYS),
]
BOSS = [
    ('132_FlameMaiden', 'Flame Maiden', 'FlameMaiden', 132, '디먼', FIRE),
    ('135_Aragonian', 'Aragonian', 'Aragonian', 135, '디먼', CRYS),
    ('140_Deius', 'Deius', 'Deius', 140, '디먼', NURN),
    ('145_Samsara', 'Samsara', 'Samsara', 145, '디먼', OBLV),
]

# spawn base name, comment, [(monster, weight)], [(boss, minion, minions, hours)], interval, count
SPM = [
    ('HeartOfFire', 'Heart of Fire (126-132)',
     [('Igniculus', 16), ('Lava Armor', 16), ('Lava Archer', 15), ('Insec', 15), ('Lava Golem', 14), ('Lava Giant', 12), ('Flamo', 12)],
     [('Flame Maiden', 'Lava Golem', 2, '0 6 12 18')]),
    ('CrystalNest', 'Crystal Nest (129-135)',
     [('Amesyst', 16), ('Quartz Bat', 16), ('Quartz Saurus', 15), ('Korpion', 15), ('Amonk', 14), ('Undead Slave', 12), ('Crystal Wraith', 12)],
     [('Aragonian', 'Korpion', 2, '3 9 15 21')]),
    ('LandofNurwn', 'Land of Nurn (134-140)',
     [('Tus', 16), ('Tis', 16), ('Raeda', 15), ('Granzium', 15), ('Roblanco', 14), ('Oblanco', 12), ('Silas', 12)],
     [('Deius', 'Raeda', 2, '4 10 16 22')]),
    ('Oblivion', 'Beach of Oblivion (139-145)',
     [('Perma', 14), ('Bydream', 14), ('Mel', 13), ('Gem', 13), ('Verdom', 12), ('Materum', 12), ('Moros', 11), ('Domina', 11)],
     [('Samsara', 'Domina', 2, '5 11 17 23')]),
    ('Stemple', 'Temple of Abyss (122-130)',
     [('Injured Dey', 16), ('Injured Koon', 16), ('Insane Crios', 15), ('Broken Arhdyra', 15), ('Injured Sathla', 14), ('Insane Faugn', 12), ('Insane Witch Lord', 12)],
     [('미드란다', 'Insane Witch Lord', 2, '1 7 13 19')]),     # 미드란다 = Midranda (130_Midranda.inf)
]

NORMAL_DROPS = """*아이템카운터		1
*아이템 	22973	없음
*아이템 	11000	돈 30000	35000
*아이템 	8414	ps104 ps104 ps104 pm104
*아이템 	1500	os109 os110 os111 gp144 fo112 fo113 ec105 ec106 ec107 ec105 ec106 ec107
*아이템 	1000	os112 gp144 fo110 gp135 gp136 gp137 ec105 ec106 ec107
*아이템 	1000	fo131 gp141 fo131 gp141
*아이템 	1200	os113 os114 se101 ec105 ec106 ec107
*아이템 	1000	os115 os116 os117 se101 se105 ec105 ec106 ec107 ec105 ec106 ec107 ec105 ec106 ec107
*아이템 	200		da228 da128 dg125 db125 ds125 oa225 wa127 wh128 wc126 wm128 wp127 ws128 ws230 wt127 wd126 wv126 wn126 oa124 or124 oa123 or123
*아이템 	20		da229 da129 dg126 db126 ds126 oa226 wa128 wh129 wc127 wm129 wp128 ws129 ws231 wt128 wd127 wv127 wn127 oa125 or125
*아이템 	5		da301 da401 dg127 db127 ds127 oa227 wa129 wh130 wc128 wm130 wp129 ws130 ws232 wt129 wd128 wv128 wn128 oa126 or126
*아이템 	300		pr503 pr506 pr509 pr512 pr515 pr503 pr506 pr509 pr512 pr515 sp266 sp266 sp266 sp266 sp266 sp266 sp266 sp266 sp266 sp266
*아이템  50		sp261 sp262 sp263 sp264 sp265 sp266
"""
BOSS_DROPS = """*아이템카운터		6
*아이템 	120		os109 os110 os111 os112 os113 os114 se101 se101 se105 se105 se105 se105 se105
*아이템 	100		os115 os116 os117 se101 se101 se101 se101 se105 se105 se105 se105 se105
*아이템 	200		da228 da128 dg125 db125 ds125 oa225 wa127 wh128 wc126 wm128 wp127 ws128 ws230 wt127 wd126 wv126 wn126 oa124 or124 oa123 or123
*아이템 	100		da229 da129 dg126 db126 ds126 oa226 wa128 wh129 wc127 wm129 wp128 ws129 ws231 wt128 wd127 wv127 wn127 oa125 or125 ec105
*아이템 	10		da301 da401 dg127 db127 ds127 oa227 wa129 wh130 wc128 wm130 wp129 ws130 ws232 wt129 wd128 wv128 wn128 oa126 or126
*아이템 	5		da302 da402 dg128 db128 ds127 oa228 wa130 wh131 wc129 wm131 wp130 ws131 ws233 wt130 wd129 wv129 wn129 oa129 or129
*아이템 	700		pr503 pr506 pr509 pr512 pr515 pr503 pr506 pr509 pr512 pr515 sp266 sp266 sp266 sp266 sp266 sp266 sp266 sp266 sp266 sp266
*아이템 	100		pr503 pr506 pr509 pr512 pr515 pr503 pr506 pr509 pr512 pr515 pr503 pr506 pr509 pr512 pr515 pr503 pr506 pr509 pr512 pr515
*아이템  50		sp261 sp262 sp263 sp264 sp265 sp266 sp261 sp262 sp263 sp264 sp265 sp266
"""


def inf(name, model, lv, race, res, boss):
    if boss:
        d = lv - 130
        at, sk = (1600 + 40 * d, 1900 + 40 * d), (1800 + 40 * d, 2100 + 40 * d)
        df, ab, acc, blk = 2200 + 40 * d, 97, 3000 + 60 * d, 44
        exp = int(5000000 * 1.08 ** d)
        size, sight, org, drops, speed = '대형', 450, '1 1', BOSS_DROPS, 5
        extra = '*보스\n'
        skill = '*기술공격률\t\t50\n*기술공격거리\t\t70\n*기술공격범위\t\t400\n'
        potions = '*물약보유수\t\t18\n*물약보유률\t\t100\n'
    else:
        d = lv - 124
        at, sk = (920 + 30 * d, 1020 + 30 * d), (970 + 30 * d, 1070 + 30 * d)
        df, ab, acc, blk = 2400 + 40 * d, min(95, 90 + d // 4), 2800 + 60 * d, 46
        exp = int(3200000 * 1.06 ** d)
        size, sight, org, drops, speed = '중대형', 450, '1 1', NORMAL_DROPS, 4
        extra = ''
        skill = '*기술공격률\t\t45\n*기술공격거리\t\t350\n*기술공격범위\t\t200\n'
        potions = '*물약보유수\t3\n*물약보유률\t\t100\n'
    return f"""//{name} - level {lv}. Made for the new fields (fields.md): stats scaled from {'Midranda' if boss else 'Sathla'}.
*모델크기		1
{extra}*속성			적
*모양파일		"char\\monster\\{model}\\{model}.ini"

*이름			"{name}"
*Name			"{name}"

*레벨			{lv}
*활동시간		제한없음
*조직			{org}
*지능			9
*품성			Evil
*시야			{sight}

*생명력			30000

{skill}*기술공격력		{sk[0]}	{sk[1]}
*공격력			{at[0]}	{at[1]}

*흡수율			{ab}
*블럭율			{blk}
*스턴율			{25 if boss else 31}
*방어력			{df}
*공격속도		9
*명중력			{acc}
*특수공격률		{50 if boss else 45}

*크기			{size}
*공격범위		{450 if boss else 150}

*생체			{res[0]}
*번개			{res[1]}
*얼음			{res[2]}
*불			{res[3]}
*독			{res[4]}
*매직			{50 if boss else 5}

*몬스터종족		{race}
*이동속도		{speed}
*이동타입		0

{potions}
*경험치			{exp}

{drops}"""


def spm(title, mons, bosses):
    s = '//몬스터 출현 비율\n//%s - fields.md\n\n*최대동시출현수\t\t200\n//출현간격 범위 9-1 1차이당 2배씩 빨라짐\n' \
        '*출현간격\t\t5\t5\n*출현수\t\t\t2\n\n//\t\t몬스터 이름          출현빈도\n' % title
    for n, w in mons:
        s += '*출연자\t\t"%s"\t\t%d\n' % (n, w)
    s += '\n//\t\t몬스터 이름             대동몬스터 이름\t\t대동몬스터출현수\t출현시간\n'
    for b, m, c, h in bosses:
        s += '*출연자두목\t"%s"\t\t"%s"\t\t%d\t\t%s\n' % (b, m, c, h)
    return s


def main():
    server = sys.argv[1]
    mdir = os.path.join(server, 'GameServer', 'Monster')
    fdir = os.path.join(server, 'GameServer', 'Field')
    names = set()
    for rows, boss in ((NORMAL, False), (BOSS, True)):
        for fn, name, model, lv, race, res in rows:
            assert len(name.encode(ENC)) < 32 and name not in names
            names.add(name)
            if not os.path.isdir(os.path.join(server, 'char', 'monster', model)):
                print('WARNING no model', model)
            with open(os.path.join(mdir, fn + '.inf'), 'w', encoding=ENC, newline='\r\n') as fp:
                fp.write(inf(name, model, lv, race, res, boss))
    # the old stand-in Flame Maiden (level 140, not a boss, used by no .spm) would share the name
    old = os.path.join(mdir, 'FlameMaiden.inf')
    if os.path.exists(old):
        os.replace(old, os.path.join(mdir, 'removed', 'FlameMaiden.inf'))
    for base, title, mons, bosses in SPM:
        for n, _ in mons:
            assert n in names, n
        with open(os.path.join(fdir, base + '.ase.spm'), 'w', encoding=ENC, newline='\r\n') as fp:
            fp.write(spm(title, mons, bosses))
    print('wrote %d monsters, %d monster lists' % (len(names), len(SPM)))


if __name__ == '__main__':
    main()
