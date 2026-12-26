"""Gen 1-3 Weekend Raid Boss pool (53 species, Snorlax/Slaking/Blissey excluded)
and locked Lv. 73 HP scaling matching battle.cpp / pet.cpp.
"""
from __future__ import annotations

import datetime as dt
import random
from dataclasses import dataclass
from typing import Iterable, Optional, Tuple


@dataclass(frozen=True)
class RaidBossSpec:
    dex: int
    name: str
    b_hp: int
    biome: int
    is_legendary: bool


# Exact 53-species Gen 1-3 boss pool (32 Final Forms + 21 Legendaries/Mythicals).
# Explicitly excludes Snorlax (#143), Slaking (#289), and Blissey (#242).
RAID_BOSSES: Tuple[RaidBossSpec, ...] = (
    # 32 Final Forms (~70% roll weight)
    RaidBossSpec(6,   "CHARIZARD",  78,  3, False),
    RaidBossSpec(9,   "BLASTOISE",  79,  1, False),
    RaidBossSpec(3,   "VENUSAUR",   80,  2, False),
    RaidBossSpec(65,  "ALAKAZAM",   55,  0, False),
    RaidBossSpec(68,  "MACHAMP",    90,  0, False),
    RaidBossSpec(94,  "GENGAR",     60,  6, False),
    RaidBossSpec(130, "GYARADOS",   95,  1, False),
    RaidBossSpec(131, "LAPRAS",     130, 1, False),
    RaidBossSpec(142, "AERODACTYL", 80,  4, False),
    RaidBossSpec(149, "DRAGONITE",  91,  1, False),
    RaidBossSpec(157, "TYPHLOSION", 78,  3, False),
    RaidBossSpec(160, "FERALIGATR", 85,  1, False),
    RaidBossSpec(169, "CROBAT",     85,  0, False),
    RaidBossSpec(181, "AMPHAROS",   90,  0, False),
    RaidBossSpec(208, "STEELIX",    75,  4, False),
    RaidBossSpec(212, "SCIZOR",     70,  2, False),
    RaidBossSpec(214, "HERACROSS",  80,  2, False),
    RaidBossSpec(229, "HOUNDOOM",   75,  2, False),
    RaidBossSpec(230, "KINGDRA",    75,  1, False),
    RaidBossSpec(248, "TYRANITAR",  100, 4, False),
    RaidBossSpec(254, "SCEPTILE",   70,  2, False),
    RaidBossSpec(257, "BLAZIKEN",   80,  3, False),
    RaidBossSpec(260, "SWAMPERT",   100, 1, False),
    RaidBossSpec(282, "GARDEVOIR",  68,  0, False),
    RaidBossSpec(306, "AGGRON",     70,  4, False),
    RaidBossSpec(330, "FLYGON",     80,  4, False),
    RaidBossSpec(350, "MILOTIC",    95,  1, False),
    RaidBossSpec(356, "DUSCLOPS",   40,  6, False),
    RaidBossSpec(359, "ABSOL",      65,  2, False),
    RaidBossSpec(365, "WALREIN",    110, 5, False),
    RaidBossSpec(373, "SALAMENCE",  95,  1, False),
    RaidBossSpec(376, "METAGROSS",  80,  4, False),
    # 21 Legendaries & Mythicals (~30% roll weight)
    RaidBossSpec(144, "ARTICUNO",   90,  5, True),
    RaidBossSpec(145, "ZAPDOS",     90,  0, True),
    RaidBossSpec(146, "MOLTRES",    90,  3, True),
    RaidBossSpec(150, "MEWTWO",     106, 0, True),
    RaidBossSpec(151, "MEW",        100, 0, True),
    RaidBossSpec(243, "RAIKOU",     90,  0, True),
    RaidBossSpec(244, "ENTEI",      115, 3, True),
    RaidBossSpec(245, "SUICUNE",    100, 1, True),
    RaidBossSpec(249, "LUGIA",      106, 0, True),
    RaidBossSpec(250, "HO-OH",      106, 3, True),
    RaidBossSpec(251, "CELEBI",     100, 0, True),
    RaidBossSpec(377, "REGIROCK",   80,  4, True),
    RaidBossSpec(378, "REGICE",     80,  5, True),
    RaidBossSpec(379, "REGISTEEL",  80,  4, True),
    RaidBossSpec(380, "LATIAS",     80,  1, True),
    RaidBossSpec(381, "LATIOS",     80,  1, True),
    RaidBossSpec(382, "KYOGRE",     100, 1, True),
    RaidBossSpec(383, "GROUDON",    100, 4, True),
    RaidBossSpec(384, "RAYQUAZA",   105, 1, True),
    RaidBossSpec(385, "JIRACHI",    100, 4, True),
    RaidBossSpec(386, "DEOXYS",     50,  0, True),
)

BOSS_BY_DEX = {b.dex: b for b in RAID_BOSSES}
FINAL_FORM_BOSSES = tuple(b for b in RAID_BOSSES if not b.is_legendary)
LEGENDARY_BOSSES = tuple(b for b in RAID_BOSSES if b.is_legendary)
NO_REPEAT_WEEKS = 12
RAID_BULK_BASELINE = 95
RAID_HP_MULT = 19.00


def standard_lv73_hp(b_hp: int) -> int:
    """Matches raidStandardLv73Hp() in battle.cpp:
    effHp = (bHp + 95 + 1) // 2; return effHp + 73 + (22*73)//100 + 10.
    """
    eff_hp = (b_hp + RAID_BULK_BASELINE + 1) // 2
    return eff_hp + 73 + (22 * 73) // 100 + 10


def compute_boss_max_hp(dex: int, active_members: int) -> int:
    """Shared weekend raid boss HP: round(RAID_HP_MULT * standardLv73Hp * max(1, active))."""
    spec = BOSS_BY_DEX[dex]
    return int(round(RAID_HP_MULT * standard_lv73_hp(spec.b_hp) * max(1, active_members)))


def pick_raid_boss(
    recent_dexes: Iterable[int],
    rng: Optional[random.Random] = None,
) -> RaidBossSpec:
    """Weighted ~70% Final Form / ~30% Legendary pick respecting 12-week history."""
    r = rng or random.Random()
    blocked = set(list(recent_dexes)[:NO_REPEAT_WEEKS])
    finals = [b for b in FINAL_FORM_BOSSES if b.dex not in blocked]
    legs = [b for b in LEGENDARY_BOSSES if b.dex not in blocked]
    if not finals:
        finals = list(FINAL_FORM_BOSSES)
    if not legs:
        legs = list(LEGENDARY_BOSSES)
    want_leg = r.random() < 0.30
    pool = legs if want_leg else finals
    return r.choice(pool)


def weekend_window(now_ts: int, force_active: bool = False) -> Tuple[bool, str, int, int]:
    """Fixed UTC weekend anchor: Friday 22:00 UTC -> Monday 07:59:59 UTC
    (covers Fri 5:00 PM EST through Sun 11:59 PM PST; 58-hour window).

    Returns (is_active, weekend_key, start_ts, end_ts).
    """
    now_dt = dt.datetime.fromtimestamp(now_ts, tz=dt.timezone.utc)
    # Find the Friday of the current or most recent weekend.
    # weekday(): Mon=0..Fri=4, Sat=5, Sun=6
    wd = now_dt.weekday()
    if wd >= 4:
        days_since_fri = wd - 4
    else:
        days_since_fri = wd + 3  # Mon=3, Tue=4, Wed=5, Thu=6
    fri_date = (now_dt - dt.timedelta(days=days_since_fri)).date()
    start_dt = dt.datetime(fri_date.year, fri_date.month, fri_date.day, 22, 0, 0, tzinfo=dt.timezone.utc)
    # Duration: Fri 22:00 UTC -> Mon 07:59:59 UTC = 57h 59m 59s (208799 s)
    end_dt = start_dt + dt.timedelta(hours=57, minutes=59, seconds=59)

    start_ts = int(start_dt.timestamp())
    end_ts = int(end_dt.timestamp())

    if start_ts <= now_ts <= end_ts:
        return True, fri_date.isoformat(), start_ts, end_ts

    if force_active:
        # Local dev/testing override: anchor a synthetic live window around now_ts.
        f_start = now_ts - 3600
        f_end = now_ts + 48 * 3600
        return True, f"forced-{now_dt.date().isoformat()}", f_start, f_end

    # Not currently in the weekend window: also compute the NEXT upcoming window
    if now_ts < start_ts:
        nxt_start, nxt_end, nxt_key = start_ts, end_ts, fri_date.isoformat()
    else:
        nxt_fri = fri_date + dt.timedelta(days=7)
        nxt_start_dt = dt.datetime(nxt_fri.year, nxt_fri.month, nxt_fri.day, 22, 0, 0, tzinfo=dt.timezone.utc)
        nxt_start = int(nxt_start_dt.timestamp())
        nxt_end = int((nxt_start_dt + dt.timedelta(hours=57, minutes=59, seconds=59)).timestamp())
        nxt_key = nxt_fri.isoformat()
    return False, nxt_key, nxt_start, nxt_end
