"""SQLite (WAL mode) persistence & private-group isolation for TamaPoke Relay."""
from __future__ import annotations

import hashlib
import hmac
import json
import os
import secrets
import sqlite3
import time
import uuid
from typing import Any, Dict, List, Optional, Tuple

from .raid_pool import (
    BOSS_BY_DEX,
    NO_REPEAT_WEEKS,
    compute_boss_max_hp,
    pick_raid_boss,
    weekend_window,
)

POSTCARD_TTL_SEC = 72 * 3600
TRADE_TTL_SEC = 7 * 86400
RAID_COOLDOWN_SEC = 24 * 3600
ACTIVE_MEMBER_WINDOW_SEC = 7 * 86400
PBKDF2_ITERS = 200_000

SCHEMA = """
PRAGMA journal_mode=WAL;
PRAGMA foreign_keys=ON;

CREATE TABLE IF NOT EXISTS groups (
    group_code TEXT PRIMARY KEY,
    pass_salt  TEXT NOT NULL,
    pass_hash  TEXT NOT NULL,
    created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS members (
    group_code   TEXT NOT NULL,
    device_id    TEXT NOT NULL,
    trainer_name TEXT NOT NULL,
    species_id   INTEGER NOT NULL DEFAULT -1,
    shiny        INTEGER NOT NULL DEFAULT 0,
    nick         TEXT NOT NULL DEFAULT '',
    level        INTEGER NOT NULL DEFAULT 1,
    is_egg       INTEGER NOT NULL DEFAULT 0,
    party_json   TEXT NOT NULL DEFAULT '[]',
    dex_count    INTEGER NOT NULL DEFAULT 0,
    streak       INTEGER NOT NULL DEFAULT 0,
    last_sync_ts INTEGER NOT NULL,
    PRIMARY KEY (group_code, device_id)
);

CREATE TABLE IF NOT EXISTS processed_events (
    group_code TEXT NOT NULL,
    device_id  TEXT NOT NULL,
    event_id   TEXT NOT NULL,
    created_at INTEGER NOT NULL,
    PRIMARY KEY (group_code, device_id, event_id)
);

CREATE TABLE IF NOT EXISTS care_packages (
    id           TEXT PRIMARY KEY,
    group_code   TEXT NOT NULL,
    from_device  TEXT NOT NULL,
    from_name    TEXT NOT NULL,
    to_device    TEXT NOT NULL,
    kind         TEXT NOT NULL,
    ball_type    INTEGER NOT NULL DEFAULT 0,
    day_bucket   INTEGER NOT NULL,
    created_at   INTEGER NOT NULL,
    delivered_at INTEGER
);
CREATE INDEX IF NOT EXISTS idx_care_to ON care_packages(group_code, to_device, delivered_at);

CREATE TABLE IF NOT EXISTS postcards (
    id          TEXT PRIMARY KEY,
    group_code  TEXT NOT NULL,
    from_device TEXT NOT NULL,
    from_name   TEXT NOT NULL,
    kind        TEXT NOT NULL,
    species_id  INTEGER NOT NULL DEFAULT 0,
    shiny       INTEGER NOT NULL DEFAULT 0,
    extra_text  TEXT NOT NULL DEFAULT '',
    created_at  INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_pc_grp ON postcards(group_code, created_at);

CREATE TABLE IF NOT EXISTS postcard_cheers (
    postcard_id  TEXT NOT NULL,
    group_code   TEXT NOT NULL,
    from_device  TEXT NOT NULL,
    from_name    TEXT NOT NULL,
    to_device    TEXT NOT NULL,
    created_at   INTEGER NOT NULL,
    delivered_at INTEGER,
    PRIMARY KEY (postcard_id, from_device)
);
CREATE INDEX IF NOT EXISTS idx_cheers_to ON postcard_cheers(group_code, to_device, delivered_at);

CREATE TABLE IF NOT EXISTS trades (
    id              TEXT PRIMARY KEY,
    group_code      TEXT NOT NULL,
    from_device     TEXT NOT NULL,
    from_name       TEXT NOT NULL,
    to_device       TEXT NOT NULL,
    to_name         TEXT NOT NULL,
    offer_mon_json  TEXT NOT NULL,
    return_mon_json TEXT,
    status          TEXT NOT NULL,
    created_at      INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL,
    expires_at      INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_trades_grp ON trades(group_code, status);

CREATE TABLE IF NOT EXISTS raids (
    weekend_key     TEXT NOT NULL,
    group_code      TEXT NOT NULL,
    boss_dex        INTEGER NOT NULL,
    max_hp          INTEGER NOT NULL,
    cur_hp          INTEGER NOT NULL,
    start_ts        INTEGER NOT NULL,
    end_ts          INTEGER NOT NULL,
    finisher_device TEXT NOT NULL DEFAULT '',
    finisher_name   TEXT NOT NULL DEFAULT '',
    defeated_at     INTEGER,
    created_at      INTEGER NOT NULL,
    PRIMARY KEY (weekend_key, group_code)
);

CREATE TABLE IF NOT EXISTS raid_damage (
    weekend_key     TEXT NOT NULL,
    group_code      TEXT NOT NULL,
    device_id       TEXT NOT NULL,
    trainer_name    TEXT NOT NULL,
    damage          INTEGER NOT NULL DEFAULT 0,
    attempts_used   INTEGER NOT NULL DEFAULT 0,
    last_attempt_ts INTEGER NOT NULL DEFAULT 0,
    claimed         INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (weekend_key, group_code, device_id)
);
"""


def _hash_passcode(passcode: str, salt_hex: str) -> str:
    dk = hashlib.pbkdf2_hmac(
        "sha256",
        passcode.encode("utf-8"),
        bytes.fromhex(salt_hex),
        PBKDF2_ITERS,
    )
    return dk.hex()


def _parse_static_groups(raw: str) -> Dict[str, str]:
    """Parse TAMAPOKE_STATIC_GROUPS env var ('Group1=Pass1;Group2=Pass2')."""
    out: Dict[str, str] = {}
    if not raw:
        return out
    for item in raw.split(";"):
        item = item.strip()
        if not item or "=" not in item:
            continue
        code, pw = item.split("=", 1)
        code = code.strip()
        pw = pw.strip()
        if code and pw:
            out[code] = pw
    return out


def _resolve_static_group(group_code: str) -> Optional[Tuple[str, str]]:
    """Return (canonical_group_code, expected_passcode) if group_code matches a static env group."""
    static_groups = _parse_static_groups(os.environ.get("TAMAPOKE_STATIC_GROUPS", ""))
    if not static_groups:
        return None
    if group_code in static_groups:
        return group_code, static_groups[group_code]
    low = group_code.lower()
    for code, pw in static_groups.items():
        if code.lower() == low:
            return code, pw
    return None


class RelayDB:
    def __init__(self, db_path: str):
        parent = os.path.dirname(os.path.abspath(db_path))
        if parent:
            os.makedirs(parent, exist_ok=True)
        self.db_path = db_path
        self.recent_auth_failures: List[Dict[str, Any]] = []
        with self._connect() as conn:
            conn.executescript(SCHEMA)

    def _connect(self) -> sqlite3.Connection:
        conn = sqlite3.connect(self.db_path, timeout=15.0, isolation_level=None)
        conn.row_factory = sqlite3.Row
        conn.execute("PRAGMA journal_mode=WAL;")
        conn.execute("PRAGMA busy_timeout=15000;")
        return conn

    def authenticate_or_create_group(
        self, conn: sqlite3.Connection, group_code: str, passcode: str
    ) -> Tuple[bool, str, str]:
        """Return (ok, canonical_group_code, reason_if_failed)."""
        static_match = _resolve_static_group(group_code)
        if static_match is not None:
            canon_code, expected = static_match
            clean_pw = passcode.strip()
            if not (
                hmac.compare_digest(passcode.encode("utf-8"), expected.encode("utf-8"))
                or hmac.compare_digest(clean_pw.encode("utf-8"), expected.encode("utf-8"))
            ):
                return False, canon_code, "static_passcode_mismatch"
            # Keep groups table row present for consistency
            row = conn.execute(
                "SELECT 1 FROM groups WHERE group_code = ?",
                (canon_code,),
            ).fetchone()
            if row is None:
                salt = secrets.token_hex(16)
                h = _hash_passcode(expected, salt)
                conn.execute(
                    "INSERT INTO groups (group_code, pass_salt, pass_hash, created_at) VALUES (?, ?, ?, ?)",
                    (canon_code, salt, h, int(time.time())),
                )
            return True, canon_code, ""

        row = conn.execute(
            "SELECT pass_salt, pass_hash FROM groups WHERE group_code = ?",
            (group_code,),
        ).fetchone()
        if row is None:
            salt = secrets.token_hex(16)
            h = _hash_passcode(passcode, salt)
            conn.execute(
                "INSERT INTO groups (group_code, pass_salt, pass_hash, created_at) VALUES (?, ?, ?, ?)",
                (group_code, salt, h, int(time.time())),
            )
            return True, group_code, ""
        got = _hash_passcode(passcode, row["pass_salt"])
        if hmac.compare_digest(got, row["pass_hash"]):
            return True, group_code, ""
        return False, group_code, "db_passcode_mismatch"

    def _mark_event_once(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        device_id: str,
        event_id: str,
        now_ts: int,
    ) -> bool:
        if not event_id:
            return True
        cur = conn.execute(
            "INSERT OR IGNORE INTO processed_events (group_code, device_id, event_id, created_at) "
            "VALUES (?, ?, ?, ?)",
            (group_code, device_id, event_id, now_ts),
        )
        return cur.rowcount == 1

    def _ensure_weekend_raid(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        now_ts: int,
        force_active: bool = False,
    ) -> Optional[sqlite3.Row]:
        is_active, wk_key, start_ts, end_ts = weekend_window(now_ts, force_active=force_active)
        if not is_active:
            return None
        row = conn.execute(
            "SELECT * FROM raids WHERE weekend_key = ? AND group_code = ?",
            (wk_key, group_code),
        ).fetchone()
        if row is not None:
            return row

        # Collect 12-week recent boss history for this group
        hist_rows = conn.execute(
            "SELECT boss_dex FROM raids WHERE group_code = ? ORDER BY created_at DESC LIMIT ?",
            (group_code, NO_REPEAT_WEEKS),
        ).fetchall()
        recent = [int(r["boss_dex"]) for r in hist_rows]
        boss = pick_raid_boss(recent)

        active_cnt = conn.execute(
            "SELECT COUNT(*) AS c FROM members WHERE group_code = ? AND last_sync_ts >= ?",
            (group_code, now_ts - ACTIVE_MEMBER_WINDOW_SEC),
        ).fetchone()["c"]
        max_hp = compute_boss_max_hp(boss.dex, max(1, int(active_cnt)))
        conn.execute(
            "INSERT INTO raids (weekend_key, group_code, boss_dex, max_hp, cur_hp, start_ts, end_ts, created_at) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
            (wk_key, group_code, boss.dex, max_hp, max_hp, start_ts, end_ts, now_ts),
        )
        return conn.execute(
            "SELECT * FROM raids WHERE weekend_key = ? AND group_code = ?",
            (wk_key, group_code),
        ).fetchone()

    def process_sync(
        self,
        payload: Dict[str, Any],
        now_ts: int,
        force_raid: bool = False,
        ota_version: Optional[str] = None,
    ) -> Tuple[int, Dict[str, Any]]:
        group_code = str(payload["groupCode"]).strip()
        passcode = str(payload["groupPasscode"])
        device_id = str(payload["deviceId"]).strip()
        trainer_name = str(payload.get("trainerName") or "TRAINER").strip()[:12] or "TRAINER"

        conn = self._connect()
        try:
            conn.execute("BEGIN IMMEDIATE")
            ok_auth, canon_code, fail_reason = self.authenticate_or_create_group(
                conn, group_code, passcode
            )
            if not ok_auth:
                conn.execute("ROLLBACK")
                self.recent_auth_failures.insert(
                    0,
                    {
                        "ts": now_ts,
                        "groupCode": group_code,
                        "canonicalGroup": canon_code,
                        "deviceId": device_id,
                        "trainerName": trainer_name,
                        "reason": fail_reason,
                    },
                )
                del self.recent_auth_failures[15:]
                print(
                    f"[tamapoke-relay] 403 Forbidden: group={group_code!r} "
                    f"device={device_id!r} trainer={trainer_name!r} reason={fail_reason}",
                    flush=True,
                )
                return 403, {"detail": "Invalid group passcode"}
            group_code = canon_code

            # 1. Upsert caller's trainer snapshot
            snap = payload.get("snapshot") or {}
            party_list = snap.get("party") or []
            conn.execute(
                """
                INSERT INTO members
                  (group_code, device_id, trainer_name, species_id, shiny, nick, level,
                   is_egg, party_json, dex_count, streak, last_sync_ts)
                VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                ON CONFLICT(group_code, device_id) DO UPDATE SET
                  trainer_name = excluded.trainer_name,
                  species_id   = excluded.species_id,
                  shiny        = excluded.shiny,
                  nick         = excluded.nick,
                  level        = excluded.level,
                  is_egg       = excluded.is_egg,
                  party_json   = excluded.party_json,
                  dex_count    = excluded.dex_count,
                  streak       = excluded.streak,
                  last_sync_ts = excluded.last_sync_ts
                """,
                (
                    group_code,
                    device_id,
                    trainer_name,
                    int(snap.get("speciesId", -1)),
                    1 if snap.get("shiny") else 0,
                    str(snap.get("nick") or "")[:12],
                    max(1, min(100, int(snap.get("level", 1)))),
                    1 if snap.get("isEgg") else 0,
                    json.dumps(party_list[:6]),
                    int(snap.get("dexCount", 0)),
                    int(snap.get("streak", 0)),
                    now_ts,
                ),
            )

            # 2. Expire untouched pending trades older than 7 days
            conn.execute(
                "UPDATE trades SET status = 'expired', updated_at = ? "
                "WHERE group_code = ? AND status = 'pending' AND expires_at <= ?",
                (now_ts, group_code, now_ts),
            )

            # 3. Ensure active weekend raid (if in window or forced)
            raid_row = self._ensure_weekend_raid(conn, group_code, now_ts, force_active=force_raid)

            # 4. Process outgoing queued events idempotently
            events = payload.get("events") or []
            accepted_events: List[str] = []
            for ev in events:
                if not isinstance(ev, dict):
                    continue
                ev_id = str(ev.get("eventId") or "").strip()
                ev_type = str(ev.get("type") or "").strip()
                if not self._mark_event_once(conn, group_code, device_id, ev_id, now_ts):
                    if ev_id:
                        accepted_events.append(ev_id)
                    continue

                if ev_type == "care":
                    self._handle_care(conn, group_code, device_id, trainer_name, ev, now_ts)
                elif ev_type == "postcard":
                    self._handle_postcard(conn, group_code, device_id, trainer_name, ev, now_ts)
                elif ev_type == "cheer":
                    self._handle_cheer(conn, group_code, device_id, trainer_name, ev, now_ts)
                elif ev_type == "raid_dmg":
                    raid_row = self._handle_raid_dmg(
                        conn, group_code, device_id, trainer_name, ev, now_ts, raid_row
                    )
                elif ev_type == "raid_claim":
                    self._handle_raid_claim(conn, group_code, device_id, ev, raid_row)
                elif ev_type == "trade_offer":
                    self._handle_trade_offer(conn, group_code, device_id, trainer_name, ev, now_ts)
                elif ev_type == "trade_accept":
                    self._handle_trade_accept(conn, group_code, device_id, ev, now_ts)
                elif ev_type == "trade_decline":
                    self._handle_trade_status(conn, group_code, device_id, ev, "declined", now_ts, as_recipient=True)
                elif ev_type == "trade_cancel":
                    self._handle_trade_status(conn, group_code, device_id, ev, "canceled", now_ts, as_recipient=False)
                elif ev_type == "trade_ack":
                    self._handle_trade_ack(conn, group_code, device_id, ev, now_ts)

                if ev_id:
                    accepted_events.append(ev_id)

            # 5. Build compact response scoped strictly to group_code
            members_rows = conn.execute(
                "SELECT * FROM members WHERE group_code = ? ORDER BY last_sync_ts DESC",
                (group_code,),
            ).fetchall()
            members_out = []
            playdate_candidates = []
            for m in members_rows:
                party_data = json.loads(m["party_json"] or "[]")
                entry = {
                    "deviceId": m["device_id"],
                    "trainerName": m["trainer_name"],
                    "speciesId": m["species_id"],
                    "shiny": bool(m["shiny"]),
                    "nick": m["nick"],
                    "level": m["level"],
                    "isEgg": bool(m["is_egg"]),
                    "dexCount": m["dex_count"],
                    "streak": m["streak"],
                    "lastSyncTs": m["last_sync_ts"],
                    "party": party_data,
                }
                members_out.append(entry)
                if m["device_id"] != device_id:
                    playdate_candidates.append(entry)

            # Pending care packages for caller (mark delivered)
            care_rows = conn.execute(
                "SELECT * FROM care_packages WHERE group_code = ? AND to_device = ? AND delivered_at IS NULL "
                "ORDER BY created_at ASC",
                (group_code, device_id),
            ).fetchall()
            care_out = [
                {
                    "id": r["id"],
                    "fromDevice": r["from_device"],
                    "fromName": r["from_name"],
                    "kind": r["kind"],
                    "ballType": r["ball_type"],
                    "createdAt": r["created_at"],
                }
                for r in care_rows
            ]
            if care_rows:
                conn.execute(
                    "UPDATE care_packages SET delivered_at = ? WHERE group_code = ? AND to_device = ? AND delivered_at IS NULL",
                    (now_ts, group_code, device_id),
                )

            # Curated postcards (< 72h old) for this group
            pc_cutoff = now_ts - POSTCARD_TTL_SEC
            pc_rows = conn.execute(
                "SELECT p.*, EXISTS(SELECT 1 FROM postcard_cheers c WHERE c.postcard_id = p.id AND c.from_device = ?) AS cheered "
                "FROM postcards p WHERE p.group_code = ? AND p.created_at >= ? "
                "ORDER BY p.created_at DESC LIMIT 12",
                (device_id, group_code, pc_cutoff),
            ).fetchall()
            postcards_out = [
                {
                    "id": r["id"],
                    "fromDevice": r["from_device"],
                    "fromName": r["from_name"],
                    "kind": r["kind"],
                    "speciesId": r["species_id"],
                    "shiny": bool(r["shiny"]),
                    "extra": r["extra_text"],
                    "createdAt": r["created_at"],
                    "cheered": bool(r["cheered"]),
                }
                for r in pc_rows
            ]

            # Incoming cheers on caller's postcards (mark delivered)
            cheer_rows = conn.execute(
                "SELECT * FROM postcard_cheers WHERE group_code = ? AND to_device = ? AND delivered_at IS NULL "
                "ORDER BY created_at ASC",
                (group_code, device_id),
            ).fetchall()
            cheers_out = [
                {
                    "postcardId": r["postcard_id"],
                    "fromDevice": r["from_device"],
                    "fromName": r["from_name"],
                    "createdAt": r["created_at"],
                }
                for r in cheer_rows
            ]
            if cheer_rows:
                conn.execute(
                    "UPDATE postcard_cheers SET delivered_at = ? WHERE group_code = ? AND to_device = ? AND delivered_at IS NULL",
                    (now_ts, group_code, device_id),
                )

            # Trades involving caller (pending, accepted awaiting ack, or recently closed)
            trade_rows = conn.execute(
                "SELECT * FROM trades WHERE group_code = ? AND (from_device = ? OR to_device = ?) "
                "AND status IN ('pending', 'accepted', 'declined', 'canceled', 'expired') "
                "ORDER BY updated_at DESC LIMIT 12",
                (group_code, device_id, device_id),
            ).fetchall()
            trades_out = [
                {
                    "id": r["id"],
                    "fromDevice": r["from_device"],
                    "fromName": r["from_name"],
                    "toDevice": r["to_device"],
                    "toName": r["to_name"],
                    "offerMon": json.loads(r["offer_mon_json"]),
                    "returnMon": json.loads(r["return_mon_json"]) if r["return_mon_json"] else None,
                    "status": r["status"],
                    "createdAt": r["created_at"],
                    "expiresAt": r["expires_at"],
                }
                for r in trade_rows
            ]

            # Weekend Raid status
            raid_out = self._build_raid_response(conn, group_code, device_id, now_ts, raid_row, force_raid)

            conn.execute("COMMIT")

            resp: Dict[str, Any] = {
                "serverTs": now_ts,
                "acceptedEvents": accepted_events,
                "members": members_out,
                "playdate": playdate_candidates[0] if playdate_candidates else None,
                "playdates": playdate_candidates[:4],
                "carePackages": care_out,
                "postcards": postcards_out,
                "cheers": cheers_out,
                "trades": trades_out,
                "raid": raid_out,
            }
            if ota_version:
                resp["otaVersion"] = ota_version
            return 200, resp
        except Exception:
            conn.execute("ROLLBACK")
            raise
        finally:
            conn.close()

    def _handle_care(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        from_device: str,
        from_name: str,
        ev: Dict[str, Any],
        now_ts: int,
    ) -> None:
        to_dev = str(ev.get("toDevice") or "").strip()
        kind = str(ev.get("kind") or "").strip()
        ball_type = int(ev.get("ballType", 0))
        if not to_dev or to_dev == from_device or kind not in ("cheer", "treat", "ball"):
            return
        if kind == "ball" and not (0 <= ball_type <= 3):
            return
        # Ensure recipient belongs to this group
        rec = conn.execute(
            "SELECT 1 FROM members WHERE group_code = ? AND device_id = ?",
            (group_code, to_dev),
        ).fetchone()
        if rec is None:
            return
        day_bucket = now_ts // 86400
        exists = conn.execute(
            "SELECT 1 FROM care_packages WHERE group_code = ? AND from_device = ? AND to_device = ? AND day_bucket = ?",
            (group_code, from_device, to_dev, day_bucket),
        ).fetchone()
        if exists is not None:
            return  # 1 care package per brother per day
        conn.execute(
            "INSERT INTO care_packages (id, group_code, from_device, from_name, to_device, kind, ball_type, day_bucket, created_at) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
            (uuid.uuid4().hex[:12], group_code, from_device, from_name, to_dev, kind, ball_type, day_bucket, now_ts),
        )

    def _handle_postcard(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        from_device: str,
        from_name: str,
        ev: Dict[str, Any],
        now_ts: int,
    ) -> None:
        kind = str(ev.get("kind") or "").strip()
        if kind not in ("shiny", "final_evo", "raid_win"):
            return
        conn.execute(
            "INSERT INTO postcards (id, group_code, from_device, from_name, kind, species_id, shiny, extra_text, created_at) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
            (
                uuid.uuid4().hex[:12],
                group_code,
                from_device,
                from_name,
                kind,
                int(ev.get("speciesId", 0)),
                1 if ev.get("shiny") else 0,
                str(ev.get("extra") or "")[:64],
                now_ts,
            ),
        )

    def _handle_cheer(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        from_device: str,
        from_name: str,
        ev: Dict[str, Any],
        now_ts: int,
    ) -> None:
        pc_id = str(ev.get("postcardId") or "").strip()
        if not pc_id:
            return
        pc = conn.execute(
            "SELECT from_device, created_at FROM postcards WHERE id = ? AND group_code = ?",
            (pc_id, group_code),
        ).fetchone()
        if pc is None or pc["from_device"] == from_device:
            return
        if now_ts - int(pc["created_at"]) > POSTCARD_TTL_SEC:
            return
        conn.execute(
            "INSERT OR IGNORE INTO postcard_cheers (postcard_id, group_code, from_device, from_name, to_device, created_at) "
            "VALUES (?, ?, ?, ?, ?, ?)",
            (pc_id, group_code, from_device, from_name, pc["from_device"], now_ts),
        )

    def _handle_raid_dmg(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        device_id: str,
        trainer_name: str,
        ev: Dict[str, Any],
        now_ts: int,
        raid_row: Optional[sqlite3.Row],
    ) -> Optional[sqlite3.Row]:
        if raid_row is None:
            return None
        wk_key = raid_row["weekend_key"]
        dmg = max(0, int(ev.get("damage", 0)))
        # Enforce 2 attempts per weekend + 24h cooldown after attempt 1.
        # Note: 0-damage retreats/interrupts STILL consume the attempt and trigger
        # the 24h cooldown so fleeing or rebooting cannot reset an attempt.
        rd = conn.execute(
            "SELECT * FROM raid_damage WHERE weekend_key = ? AND group_code = ? AND device_id = ?",
            (wk_key, group_code, device_id),
        ).fetchone()
        attempts = int(rd["attempts_used"]) if rd else 0
        last_att = int(rd["last_attempt_ts"]) if rd else 0
        if attempts >= 2:
            return raid_row
        if attempts == 1 and (now_ts - last_att) < RAID_COOLDOWN_SEC:
            return raid_row

        old_hp = int(raid_row["cur_hp"])
        if old_hp <= 0:
            return raid_row
        applied = min(dmg, old_hp)
        new_hp = old_hp - applied

        conn.execute(
            """
            INSERT INTO raid_damage (weekend_key, group_code, device_id, trainer_name, damage, attempts_used, last_attempt_ts, claimed)
            VALUES (?, ?, ?, ?, ?, 1, ?, 0)
            ON CONFLICT(weekend_key, group_code, device_id) DO UPDATE SET
              trainer_name    = excluded.trainer_name,
              damage          = raid_damage.damage + excluded.damage,
              attempts_used   = raid_damage.attempts_used + 1,
              last_attempt_ts = excluded.last_attempt_ts
            """,
            (wk_key, group_code, device_id, trainer_name, applied, now_ts),
        )

        if new_hp == 0 and old_hp > 0:
            conn.execute(
                "UPDATE raids SET cur_hp = 0, finisher_device = ?, finisher_name = ?, defeated_at = ? "
                "WHERE weekend_key = ? AND group_code = ?",
                (device_id, trainer_name, now_ts, wk_key, group_code),
            )
            # Emit curated Group Victory Postcard showing finisher & top damage dealers
            top_rows = conn.execute(
                "SELECT trainer_name, damage FROM raid_damage WHERE weekend_key = ? AND group_code = ? "
                "ORDER BY damage DESC LIMIT 3",
                (wk_key, group_code),
            ).fetchall()
            summary = " ".join(f"{r['trainer_name']}:{r['damage']}" for r in top_rows)
            extra = f"KO:{trainer_name} {summary}"[:64]
            conn.execute(
                "INSERT INTO postcards (id, group_code, from_device, from_name, kind, species_id, shiny, extra_text, created_at) "
                "VALUES (?, ?, ?, ?, 'raid_win', ?, 0, ?, ?)",
                (uuid.uuid4().hex[:12], group_code, device_id, trainer_name, int(raid_row["boss_dex"]), extra, now_ts),
            )
        else:
            conn.execute(
                "UPDATE raids SET cur_hp = ? WHERE weekend_key = ? AND group_code = ?",
                (new_hp, wk_key, group_code),
            )

        return conn.execute(
            "SELECT * FROM raids WHERE weekend_key = ? AND group_code = ?",
            (wk_key, group_code),
        ).fetchone()

    def _handle_raid_claim(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        device_id: str,
        ev: Dict[str, Any],
        raid_row: Optional[sqlite3.Row],
    ) -> None:
        wk_key = str(ev.get("weekendKey") or (raid_row["weekend_key"] if raid_row else "")).strip()
        if not wk_key:
            return
        r = conn.execute(
            "SELECT cur_hp FROM raids WHERE weekend_key = ? AND group_code = ?",
            (wk_key, group_code),
        ).fetchone()
        if r is None or int(r["cur_hp"]) > 0:
            return
        conn.execute(
            "UPDATE raid_damage SET claimed = 1 "
            "WHERE weekend_key = ? AND group_code = ? AND device_id = ? AND damage > 0",
            (wk_key, group_code, device_id),
        )

    def _handle_trade_offer(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        from_device: str,
        from_name: str,
        ev: Dict[str, Any],
        now_ts: int,
    ) -> None:
        to_dev = str(ev.get("toDevice") or "").strip()
        offer_mon = ev.get("offerMon")
        if not to_dev or to_dev == from_device or not isinstance(offer_mon, dict):
            return
        rec = conn.execute(
            "SELECT trainer_name FROM members WHERE group_code = ? AND device_id = ?",
            (group_code, to_dev),
        ).fetchone()
        if rec is None:
            return
        trade_id = str(ev.get("tradeId") or uuid.uuid4().hex[:12]).strip()[:24]
        # Stamp permanent OT on the offered mon if empty
        if not offer_mon.get("ot"):
            offer_mon = dict(offer_mon)
            offer_mon["ot"] = from_name
        conn.execute(
            "INSERT OR IGNORE INTO trades "
            "(id, group_code, from_device, from_name, to_device, to_name, offer_mon_json, return_mon_json, status, created_at, updated_at, expires_at) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, NULL, 'pending', ?, ?, ?)",
            (
                trade_id,
                group_code,
                from_device,
                from_name,
                to_dev,
                rec["trainer_name"],
                json.dumps(offer_mon),
                now_ts,
                now_ts,
                now_ts + TRADE_TTL_SEC,
            ),
        )

    def _handle_trade_accept(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        device_id: str,
        ev: Dict[str, Any],
        now_ts: int,
    ) -> None:
        trade_id = str(ev.get("tradeId") or "").strip()
        ret_mon = ev.get("returnMon")
        if not trade_id or not isinstance(ret_mon, dict):
            return
        tr = conn.execute(
            "SELECT * FROM trades WHERE id = ? AND group_code = ? AND to_device = ? AND status = 'pending'",
            (trade_id, group_code, device_id),
        ).fetchone()
        if tr is None:
            return
        if not ret_mon.get("ot"):
            ret_mon = dict(ret_mon)
            ret_mon["ot"] = tr["to_name"]
        conn.execute(
            "UPDATE trades SET return_mon_json = ?, status = 'accepted', updated_at = ? "
            "WHERE id = ? AND group_code = ?",
            (json.dumps(ret_mon), now_ts, trade_id, group_code),
        )

    def _handle_trade_status(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        device_id: str,
        ev: Dict[str, Any],
        new_status: str,
        now_ts: int,
        as_recipient: bool,
    ) -> None:
        trade_id = str(ev.get("tradeId") or "").strip()
        if not trade_id:
            return
        col = "to_device" if as_recipient else "from_device"
        conn.execute(
            f"UPDATE trades SET status = ?, updated_at = ? "
            f"WHERE id = ? AND group_code = ? AND {col} = ? AND status = 'pending'",
            (new_status, now_ts, trade_id, group_code, device_id),
        )

    def _handle_trade_ack(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        device_id: str,
        ev: Dict[str, Any],
        now_ts: int,
    ) -> None:
        trade_id = str(ev.get("tradeId") or "").strip()
        if not trade_id:
            return
        # Sender acknowledges accepted/declined/expired/canceled trade so it moves out of active list
        conn.execute(
            "UPDATE trades SET status = 'completed', updated_at = ? "
            "WHERE id = ? AND group_code = ? AND from_device = ? AND status IN ('accepted', 'declined', 'expired', 'canceled')",
            (now_ts, trade_id, group_code, device_id),
        )

    def _build_raid_response(
        self,
        conn: sqlite3.Connection,
        group_code: str,
        device_id: str,
        now_ts: int,
        raid_row: Optional[sqlite3.Row],
        force_raid: bool,
    ) -> Dict[str, Any]:
        # Even after the weekend window ends, if the player has an unclaimed victory
        # from the most recent defeated raid, expose it so they can claim their reward.
        unclaimed_row = None
        if raid_row is None:
            unclaimed_row = conn.execute(
                """
                SELECT r.* FROM raids r
                JOIN raid_damage d ON d.weekend_key = r.weekend_key AND d.group_code = r.group_code
                WHERE r.group_code = ? AND d.device_id = ? AND r.cur_hp = 0 AND d.damage > 0 AND d.claimed = 0
                ORDER BY r.created_at DESC LIMIT 1
                """,
                (group_code, device_id),
            ).fetchone()

        row = raid_row or unclaimed_row
        is_live = raid_row is not None
        if row is None:
            _, nxt_key, nxt_start, nxt_end = weekend_window(now_ts, force_active=force_raid)
            return {
                "active": False,
                "weekendKey": nxt_key,
                "startTs": nxt_start,
                "endTs": nxt_end,
            }

        wk_key = row["weekend_key"]
        boss = BOSS_BY_DEX[int(row["boss_dex"])]
        dmg_rows = conn.execute(
            "SELECT device_id, trainer_name, damage, attempts_used, last_attempt_ts, claimed "
            "FROM raid_damage WHERE weekend_key = ? AND group_code = ? ORDER BY damage DESC",
            (wk_key, group_code),
        ).fetchall()
        my_dmg = 0
        my_att = 0
        my_last_att = 0
        my_claimed = False
        breakdown = []
        for r in dmg_rows:
            breakdown.append({"name": r["trainer_name"], "damage": int(r["damage"])})
            if r["device_id"] == device_id:
                my_dmg = int(r["damage"])
                my_att = int(r["attempts_used"])
                my_last_att = int(r["last_attempt_ts"])
                my_claimed = bool(r["claimed"])

        cooldown_rem = 0
        if my_att == 1 and my_last_att > 0:
            rem = (my_last_att + RAID_COOLDOWN_SEC) - now_ts
            cooldown_rem = max(0, rem)

        defeated = int(row["cur_hp"]) <= 0
        can_claim = defeated and my_dmg > 0 and not my_claimed
        can_fight = is_live and not defeated and (my_att == 0 or (my_att == 1 and cooldown_rem == 0))

        return {
            "active": is_live or can_claim,
            "live": is_live,
            "weekendKey": wk_key,
            "bossDex": boss.dex,
            "bossName": boss.name,
            "bossBiome": boss.biome,
            "maxHp": int(row["max_hp"]),
            "curHp": int(row["cur_hp"]),
            "startTs": int(row["start_ts"]),
            "endTs": int(row["end_ts"]),
            "defeated": defeated,
            "finisherName": row["finisher_name"],
            "myDamage": my_dmg,
            "attemptsUsed": my_att,
            "cooldownSec": cooldown_rem,
            "canFight": can_fight,
            "canClaim": can_claim,
            "claimed": my_claimed,
            "breakdown": breakdown[:6],
        }
