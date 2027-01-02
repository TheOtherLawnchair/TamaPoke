"""Comprehensive pytest suite for TamaPoke Private-Group Relay Server."""
from __future__ import annotations

import datetime as dt
import os
import random

import pytest
from fastapi.testclient import TestClient

from app.main import create_app
from app.raid_pool import (
    BOSS_BY_DEX,
    FINAL_FORM_BOSSES,
    LEGENDARY_BOSSES,
    RAID_BOSSES,
    compute_boss_max_hp,
    pick_raid_boss,
    standard_lv73_hp,
    weekend_window,
)


@pytest.fixture()
def client(tmp_path, monkeypatch):
    monkeypatch.setenv("TAMAPOKE_ALLOW_TEST_TIME", "1")
    monkeypatch.setenv("TAMAPOKE_FORCE_RAID", "0")
    app = create_app(str(tmp_path / "test.db"))
    return TestClient(app)


def _sat_noon_ts() -> int:
    # Saturday 2026-12-26 12:00:00 UTC (inside Fri 22:00 UTC -> Mon 07:59 UTC)
    return int(dt.datetime(2026, 12, 26, 12, 0, 0, tzinfo=dt.timezone.utc).timestamp())


def _tue_noon_ts() -> int:
    # Tuesday 2026-12-29 12:00:00 UTC (outside weekend window)
    return int(dt.datetime(2026, 12, 29, 12, 0, 0, tzinfo=dt.timezone.utc).timestamp())


def _sync(client: TestClient, group: str, pw: str, dev: str, name: str, now_ts: int,
          snapshot=None, events=None):
    return client.post(
        "/sync",
        json={
            "groupCode": group,
            "groupPasscode": pw,
            "deviceId": dev,
            "trainerName": name,
            "snapshot": snapshot or {"speciesId": 25, "level": 40, "shiny": False, "nick": "PIKA", "isEgg": False, "party": []},
            "events": events or [],
            "nowTs": now_ts,
        },
    )


def test_raid_pool_composition_and_no_repeat():
    assert len(RAID_BOSSES) == 53
    assert len(FINAL_FORM_BOSSES) == 32
    assert len(LEGENDARY_BOSSES) == 21
    # Snorlax (#143), Slaking (#289), Blissey (#242) strictly excluded
    for banned in (143, 242, 289):
        assert banned not in BOSS_BY_DEX
    # Smoothed Lv 73 HP matches battle.cpp: effHp = (bHp + 95 + 1) // 2; stdLv73Hp = effHp + 99
    assert standard_lv73_hp(78) == 186   # Charizard: (78+96)//2 + 99 = 87 + 99 = 186
    assert standard_lv73_hp(40) == 167   # Dusclops:  (40+96)//2 + 99 = 68 + 99 = 167
    assert standard_lv73_hp(50) == 172   # Deoxys:    (50+96)//2 + 99 = 73 + 99 = 172
    assert standard_lv73_hp(106) == 200  # Mewtwo:    (106+96)//2 + 99 = 101 + 99 = 200
    assert compute_boss_max_hp(6, 1) == round(19.0 * 186 * 1)
    assert compute_boss_max_hp(6, 3) == round(19.0 * 186 * 3)
    assert compute_boss_max_hp(150, 3) == 11400

    # 12-week no-repeat check & ~70/30 weighting
    rng = random.Random(12345)
    history = []
    leg_hits = 0
    for _ in range(200):
        b = pick_raid_boss(history[:12], rng=rng)
        assert b.dex not in history[:12]
        history.insert(0, b.dex)
        if b.is_legendary:
            leg_hits += 1
    assert 40 <= leg_hits <= 85  # ~30% of 200 = 60

    # Weekend window boundaries: Fri 22:00 UTC -> Mon 07:59:59 UTC
    fri_2159 = int(dt.datetime(2026, 12, 25, 21, 59, 0, tzinfo=dt.timezone.utc).timestamp())
    fri_2200 = int(dt.datetime(2026, 12, 25, 22, 0, 0, tzinfo=dt.timezone.utc).timestamp())
    mon_0759 = int(dt.datetime(2026, 12, 28, 7, 59, 59, tzinfo=dt.timezone.utc).timestamp())
    mon_0800 = int(dt.datetime(2026, 12, 28, 8, 0, 0, tzinfo=dt.timezone.utc).timestamp())
    assert weekend_window(fri_2159)[0] is False
    assert weekend_window(fri_2200)[0] is True
    assert weekend_window(mon_0759)[0] is True
    assert weekend_window(mon_0800)[0] is False


def test_private_group_passcode_and_isolation(client):
    ts = _tue_noon_ts()
    r1 = _sync(client, "BROS", "secret123", "devA", "SEAN", ts)
    assert r1.status_code == 200

    # Wrong passcode -> 403
    bad = _sync(client, "BROS", "wrongpass", "devB", "INTRUDER", ts)
    assert bad.status_code == 403

    # Separate group has zero leakage
    r2 = _sync(client, "OTHER", "otherpass", "devX", "ALICE", ts,
               events=[{"eventId": "pc1", "type": "postcard", "kind": "shiny", "speciesId": 6, "shiny": True}])
    assert r2.status_code == 200

    r3 = _sync(client, "BROS", "secret123", "devA", "SEAN", ts + 10)
    data = r3.json()
    assert [m["deviceId"] for m in data["members"]] == ["devA"]
    assert data["postcards"] == []
    assert data["playdate"] is None


def test_weekend_raid_scaling_deltas_cooldown_and_idempotency(client):
    sat = _sat_noon_ts()
    # Two brothers sync in the past 7 days BEFORE raid spawns -> activeGroupMembers = 2
    tue = _tue_noon_ts() - 7 * 86400  # Tue before Saturday
    assert _sync(client, "FAM", "pw", "devA", "SEAN", tue).status_code == 200
    assert _sync(client, "FAM", "pw", "devB", "MIKE", tue + 10).status_code == 200

    # Saturday: raid spawns scaled to 2 active members
    rA = _sync(client, "FAM", "pw", "devA", "SEAN", sat).json()
    raid = rA["raid"]
    assert raid["active"] is True and raid["live"] is True
    expected_hp = compute_boss_max_hp(raid["bossDex"], 2)
    assert raid["maxHp"] == expected_hp
    assert raid["curHp"] == expected_hp
    assert raid["canFight"] is True and raid["attemptsUsed"] == 0

    # Attempt 1 by Sean (300 dmg) with idempotent retry -> only counted ONCE!
    ev1 = {"eventId": "dmg-a-1", "type": "raid_dmg", "damage": 300}
    rA1 = _sync(client, "FAM", "pw", "devA", "SEAN", sat + 60, events=[ev1]).json()["raid"]
    rA1_dup = _sync(client, "FAM", "pw", "devA", "SEAN", sat + 65, events=[ev1]).json()["raid"]
    assert rA1["curHp"] == expected_hp - 300
    assert rA1_dup["curHp"] == expected_hp - 300
    assert rA1_dup["attemptsUsed"] == 1
    assert rA1_dup["canFight"] is False
    assert rA1_dup["cooldownSec"] > 23 * 3600

    # Attempt 2 too early (12h later) is rejected by 24h cooldown
    rA_early = _sync(client, "FAM", "pw", "devA", "SEAN", sat + 12 * 3600,
                     events=[{"eventId": "dmg-a-early", "type": "raid_dmg", "damage": 200}]).json()["raid"]
    assert rA_early["curHp"] == expected_hp - 300
    assert rA_early["attemptsUsed"] == 1

    # Concurrent delta from Mike (500 dmg) subtracts cleanly from current HP
    rB1 = _sync(client, "FAM", "pw", "devB", "MIKE", sat + 120,
                events=[{"eventId": "dmg-b-1", "type": "raid_dmg", "damage": 500}]).json()["raid"]
    assert rB1["curHp"] == expected_hp - 800

    # 24h+ later: Attempt 2 unlocks for Sean and finishes the boss!
    fin_ts = sat + 24 * 3600 + 120
    rA2 = _sync(client, "FAM", "pw", "devA", "SEAN", fin_ts,
                events=[{"eventId": "dmg-a-2", "type": "raid_dmg", "damage": 99999}]).json()
    assert rA2["raid"]["curHp"] == 0
    assert rA2["raid"]["defeated"] is True
    assert rA2["raid"]["finisherName"] == "SEAN"
    assert rA2["raid"]["canClaim"] is True
    # Victory postcard was automatically generated for the group
    assert any(p["kind"] == "raid_win" and "KO:SEAN" in p["extra"] for p in rA2["postcards"])

    # Claim reward marks claimed=True; Mike can still claim his own
    rA_claim = _sync(client, "FAM", "pw", "devA", "SEAN", fin_ts + 5,
                     events=[{"eventId": "claim-a", "type": "raid_claim", "weekendKey": raid["weekendKey"]}]).json()["raid"]
    assert rA_claim["claimed"] is True and rA_claim["canClaim"] is False
    rB_check = _sync(client, "FAM", "pw", "devB", "MIKE", fin_ts + 10).json()["raid"]
    assert rB_check["canClaim"] is True and rB_check["myDamage"] == 500


def test_care_packages_all_types_and_daily_cap(client):
    ts = _tue_noon_ts()
    _sync(client, "G1", "pw", "devA", "SEAN", ts)
    _sync(client, "G1", "pw", "devB", "MIKE", ts)

    # Sean sends a Master Ball (ballType=3) to Mike; second package same day ignored
    _sync(client, "G1", "pw", "devA", "SEAN", ts + 10, events=[
        {"eventId": "c1", "type": "care", "toDevice": "devB", "kind": "ball", "ballType": 3},
        {"eventId": "c2", "type": "care", "toDevice": "devB", "kind": "cheer", "ballType": 0},
    ])
    rB = _sync(client, "G1", "pw", "devB", "MIKE", ts + 20).json()
    assert len(rB["carePackages"]) == 1
    assert rB["carePackages"][0]["kind"] == "ball"
    assert rB["carePackages"][0]["ballType"] == 3

    # Already delivered -> empty on next sync
    rB2 = _sync(client, "G1", "pw", "devB", "MIKE", ts + 30).json()
    assert rB2["carePackages"] == []

    # Next UTC day -> allowed again (treat)
    next_day = ts + 86400
    _sync(client, "G1", "pw", "devA", "SEAN", next_day, events=[
        {"eventId": "c3", "type": "care", "toDevice": "devB", "kind": "treat"},
    ])
    rB3 = _sync(client, "G1", "pw", "devB", "MIKE", next_day + 5).json()
    assert len(rB3["carePackages"]) == 1 and rB3["carePackages"][0]["kind"] == "treat"


def test_postcards_72h_expiry_and_cheers(client):
    ts = _tue_noon_ts()
    _sync(client, "G2", "pw", "devA", "SEAN", ts, events=[
        {"eventId": "pc-shiny", "type": "postcard", "kind": "shiny", "speciesId": 133, "shiny": True, "extra": "EEVEE"}
    ])
    rB = _sync(client, "G2", "pw", "devB", "MIKE", ts + 60).json()
    assert len(rB["postcards"]) == 1
    pc_id = rB["postcards"][0]["id"]
    assert rB["postcards"][0]["cheered"] is False

    # Mike cheers Sean's postcard (duplicate cheer ignored)
    _sync(client, "G2", "pw", "devB", "MIKE", ts + 120, events=[
        {"eventId": "ch1", "type": "cheer", "postcardId": pc_id},
        {"eventId": "ch2", "type": "cheer", "postcardId": pc_id},
    ])
    rA = _sync(client, "G2", "pw", "devA", "SEAN", ts + 180).json()
    assert len(rA["cheers"]) == 1 and rA["cheers"][0]["fromName"] == "MIKE"

    # Past 72 hours -> postcard expires
    rB_late = _sync(client, "G2", "pw", "devB", "MIKE", ts + 72 * 3600 + 10).json()
    assert rB_late["postcards"] == []


def test_two_way_trade_lifecycle_and_7day_expiry(client):
    ts = _tue_noon_ts()
    _sync(client, "G3", "pw", "devA", "SEAN", ts)
    _sync(client, "G3", "pw", "devB", "MIKE", ts)

    mon_a = {"dex": 147, "level": 1, "medals": 0x8000, "ivAtk": 25, "ivDef": 20, "ivSpe": 28, "ivHp": 22,
             "trAtk": 0, "trDef": 0, "trSpe": 0, "shiny": 1, "nick": "DRATINI", "moves": [1, 2, 0, 0], "ot": ""}
    mon_b = {"dex": 246, "level": 1, "medals": 0x8000, "ivAtk": 30, "ivDef": 24, "ivSpe": 19, "ivHp": 21,
             "trAtk": 0, "trDef": 0, "trSpe": 0, "shiny": 0, "nick": "LARVITAR", "moves": [3, 4, 0, 0], "ot": ""}

    # 1. Sean offers Dratini to Mike
    _sync(client, "G3", "pw", "devA", "SEAN", ts + 10, events=[
        {"eventId": "to1", "type": "trade_offer", "tradeId": "tr-1", "toDevice": "devB", "offerMon": mon_a}
    ])
    rB = _sync(client, "G3", "pw", "devB", "MIKE", ts + 20).json()
    assert len(rB["trades"]) == 1
    assert rB["trades"][0]["status"] == "pending"
    assert rB["trades"][0]["offerMon"]["ot"] == "SEAN"

    # 2. Mike accepts with Larvitar
    _sync(client, "G3", "pw", "devB", "MIKE", ts + 30, events=[
        {"eventId": "ta1", "type": "trade_accept", "tradeId": "tr-1", "returnMon": mon_b}
    ])
    rA = _sync(client, "G3", "pw", "devA", "SEAN", ts + 40).json()
    assert rA["trades"][0]["status"] == "accepted"
    assert rA["trades"][0]["returnMon"]["dex"] == 246
    assert rA["trades"][0]["returnMon"]["ot"] == "MIKE"

    # 3. Sean acks completion
    rA_done = _sync(client, "G3", "pw", "devA", "SEAN", ts + 50, events=[
        {"eventId": "tack1", "type": "trade_ack", "tradeId": "tr-1"}
    ]).json()
    assert rA_done["trades"] == []

    # 4. 7-day auto-expiry of untouched pending offer
    _sync(client, "G3", "pw", "devA", "SEAN", ts + 100, events=[
        {"eventId": "to2", "type": "trade_offer", "tradeId": "tr-exp", "toDevice": "devB", "offerMon": mon_a}
    ])
    rA_exp = _sync(client, "G3", "pw", "devA", "SEAN", ts + 100 + 7 * 86400 + 5).json()
    assert len(rA_exp["trades"]) == 1 and rA_exp["trades"][0]["status"] == "expired"


def test_raid_zero_damage_retreat_consumes_attempt_and_cooldown(client):
    sat = _sat_noon_ts()
    _sync(client, "FAMR", "pw", "devA", "SEAN", sat)
    _sync(client, "FAMR", "pw", "devB", "MIKE", sat)

    # Sean retreats with 0 damage -> MUST consume Attempt 1 and trigger 24h cooldown
    rA = _sync(client, "FAMR", "pw", "devA", "SEAN", sat + 10,
               events=[{"eventId": "retreat-0", "type": "raid_dmg", "damage": 0}]).json()["raid"]
    assert rA["attemptsUsed"] == 1
    assert rA["myDamage"] == 0
    assert rA["canFight"] is False
    assert rA["cooldownSec"] > 80000

    # Retrying duplicate eventId is idempotent (still 1 attempt, not 2)
    rA_dup = _sync(client, "FAMR", "pw", "devA", "SEAN", sat + 20,
                   events=[{"eventId": "retreat-0", "type": "raid_dmg", "damage": 0}]).json()["raid"]
    assert rA_dup["attemptsUsed"] == 1

    # Another raid_dmg during 24h cooldown is rejected
    rA_early = _sync(client, "FAMR", "pw", "devA", "SEAN", sat + 300,
                     events=[{"eventId": "sneak-2", "type": "raid_dmg", "damage": 500}]).json()["raid"]
    assert rA_early["attemptsUsed"] == 1
    assert rA_early["myDamage"] == 0

    # Mike finishes the boss -> Sean (who only retreated with 0 dmg) cannot claim victory reward
    rB_ko = _sync(client, "FAMR", "pw", "devB", "MIKE", sat + 600,
                  events=[{"eventId": "mike-ko", "type": "raid_dmg", "damage": 99999}]).json()["raid"]
    assert rB_ko["defeated"] is True and rB_ko["canClaim"] is True

    rA_post = _sync(client, "FAMR", "pw", "devA", "SEAN", sat + 610).json()["raid"]
    assert rA_post["defeated"] is True
    assert rA_post["myDamage"] == 0
    assert rA_post["canClaim"] is False


def test_static_group_passcode_override(client, monkeypatch):
    ts = _tue_noon_ts()
    # Group initially created in SQLite with an old/mistyped passcode
    r1 = _sync(client, "Test Squad", "mistyped", "devA", "NEPHEW", ts)
    assert r1.status_code == 200
    assert _sync(client, "Test Squad", "pinnedpw", "devB", "SEAN", ts).status_code == 403

    # Pin permanent passcodes via TAMAPOKE_STATIC_GROUPS -> immediately overrides SQLite hash
    monkeypatch.setenv("TAMAPOKE_STATIC_GROUPS", "Test Squad=pinnedpw; Second Group = alpha123 ")
    assert _sync(client, "Test Squad", "mistyped", "devA", "NEPHEW", ts + 5).status_code == 403
    r2 = _sync(client, "Test Squad", "pinnedpw", "devB", "SEAN", ts + 10)
    assert r2.status_code == 200
    # Existing members in that group are preserved
    assert sorted(m["deviceId"] for m in r2.json()["members"]) == ["devA", "devB"]

    # Second pinned group works directly even before any SQLite row existed
    assert _sync(client, "Second Group", "wrong", "devC", "ALEX", ts + 15).status_code == 403
    assert _sync(client, "Second Group", "alpha123", "devC", "ALEX", ts + 20).status_code == 200

    # Non-pinned groups still use normal SQLite first-sync auth
    assert _sync(client, "DYNAMIC", "dyn1", "devD", "PAT", ts + 25).status_code == 200
    assert _sync(client, "DYNAMIC", "wrong", "devE", "SAM", ts + 30).status_code == 403

    # Case-insensitive canonicalization for pinned groups ("test squad" -> "Test Squad")
    r_ci = _sync(client, "test squad", "pinnedpw", "devF", "CHRIS", ts + 35)
    assert r_ci.status_code == 200
    assert "devF" in [m["deviceId"] for m in r_ci.json()["members"]]
    assert "devB" in [m["deviceId"] for m in r_ci.json()["members"]]


def test_admin_panel_and_controls(client, monkeypatch):
    ts = _sat_noon_ts()
    # Disabled (404) when TAMAPOKE_ADMIN_KEY is not set
    monkeypatch.delenv("TAMAPOKE_ADMIN_KEY", raising=False)
    assert client.get("/admin").status_code == 404
    assert client.get("/admin/api/overview").status_code == 404

    # Enable admin key
    monkeypatch.setenv("TAMAPOKE_ADMIN_KEY", "super-admin-secret")
    assert client.get("/admin").status_code == 200
    assert client.get("/admin/api/overview").status_code == 401
    assert client.get("/admin/api/overview", headers={"X-Admin-Key": "wrong"}).status_code == 401

    # Seed group + 2 members + 1 auth failure
    assert _sync(client, "ADM", "oldpw", "dev1", "SEAN", ts).status_code == 200
    assert _sync(client, "ADM", "oldpw", "dev2", "NEPHEW", ts + 5).status_code == 200
    assert _sync(client, "ADM", "badpw", "dev3", "GUEST", ts + 10).status_code == 403

    hdr = {"X-Admin-Key": "super-admin-secret"}
    ov = client.get("/admin/api/overview", headers=hdr)
    assert ov.status_code == 200
    data = ov.json()
    assert len(data["groups"]) == 1
    assert len(data["groups"][0]["members"]) == 2
    assert len(data["recentAuthFailures"]) >= 1
    assert data["recentAuthFailures"][0]["reason"] == "db_passcode_mismatch"

    # Admin changes group passcode directly
    assert client.post("/admin/api/group/passcode", headers=hdr,
                       json={"groupCode": "ADM", "passcode": "newpw"}).status_code == 200
    assert _sync(client, "ADM", "oldpw", "dev1", "SEAN", ts + 20).status_code == 403
    assert _sync(client, "ADM", "newpw", "dev1", "SEAN", ts + 25).status_code == 200

    # Admin kicks a member
    assert client.post("/admin/api/member/kick", headers=hdr,
                       json={"groupCode": "ADM", "deviceId": "dev2"}).status_code == 200
    ov2 = client.get("/admin/api/overview", headers=hdr).json()
    assert [m["deviceId"] for m in ov2["groups"][0]["members"]] == ["dev1"]

    # Admin rerolls raid boss
    rr = client.post("/admin/api/raid/reroll", headers=hdr, json={"groupCode": "ADM"})
    assert rr.status_code == 200 and rr.json()["bossDex"] > 0
