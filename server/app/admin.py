"""Server-host Admin API and lightweight single-page dashboard (/admin).

Enabled ONLY when TAMAPOKE_ADMIN_KEY is set in the environment. Never exposes
passcode hashes or secrets; all admin actions require X-Admin-Key verified via
hmac.compare_digest.
"""
from __future__ import annotations

import hmac
import os
import secrets
import time
from typing import Any, Dict, List, Optional

from fastapi import APIRouter, Header, HTTPException
from fastapi.responses import HTMLResponse
from pydantic import BaseModel, Field

from .db import RelayDB, _hash_passcode, _parse_static_groups
from .raid_pool import (
    BOSS_BY_DEX,
    NO_REPEAT_WEEKS,
    compute_boss_max_hp,
    pick_raid_boss,
    weekend_window,
)


def _require_admin(x_admin_key: Optional[str]) -> None:
    expected = os.environ.get("TAMAPOKE_ADMIN_KEY", "").strip()
    if not expected:
        raise HTTPException(status_code=404, detail="Admin disabled")
    got = (x_admin_key or "").strip()
    if not got or not hmac.compare_digest(got.encode("utf-8"), expected.encode("utf-8")):
        raise HTTPException(status_code=401, detail="Invalid admin key")


class SetPasscodeReq(BaseModel):
    groupCode: str = Field(..., min_length=1, max_length=16)
    passcode: str = Field(..., min_length=1, max_length=32)


class GroupMemberReq(BaseModel):
    groupCode: str = Field(..., min_length=1, max_length=16)
    deviceId: str = Field(..., min_length=1, max_length=32)


class GroupOnlyReq(BaseModel):
    groupCode: str = Field(..., min_length=1, max_length=16)


class RaidResetMemberReq(BaseModel):
    groupCode: str = Field(..., min_length=1, max_length=16)
    weekendKey: str = Field(..., min_length=1, max_length=16)
    deviceId: str = Field(..., min_length=1, max_length=32)


class TradeCancelReq(BaseModel):
    tradeId: str = Field(..., min_length=1, max_length=32)


ADMIN_HTML = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>TamaPoke Relay Admin</title>
<style>
  :root{--bg:#f4f1e6;--card:#fff;--ink:#23232f;--muted:#6d6a60;--bdr:#dcd6c3;--ok:#2f855a;--bad:#c53030;--acc:#2b6cb0}
  *{box-sizing:border-box}
  body{font-family:system-ui,-apple-system,sans-serif;background:var(--bg);color:var(--ink);margin:0;padding:16px}
  .wrap{max-width:960px;margin:0 auto}
  h1{margin:0 0 4px;font-size:1.5rem}
  h2{margin:0 0 10px;font-size:1.1rem}
  .sub{color:var(--muted);font-size:.9rem;margin:0 0 16px}
  .card{background:var(--card);border:1px solid var(--bdr);border-radius:14px;padding:16px;margin-bottom:16px}
  .row{display:flex;flex-wrap:wrap;gap:8px;align-items:center}
  input{padding:9px 11px;border:1px solid #bbb;border-radius:9px;font-size:.95rem}
  button{padding:8px 13px;border:0;border-radius:9px;font-weight:600;cursor:pointer;background:var(--acc);color:#fff;font-size:.88rem}
  button.ok{background:var(--ok)}
  button.bad{background:var(--bad)}
  button.ghost{background:#ece7d8;color:var(--ink)}
  .pill{display:inline-block;padding:2px 8px;border-radius:999px;font-size:.78rem;font-weight:700;background:#ece7d8}
  .pill.env{background:#d4f0dc;color:#1b5e32}
  .pill.live{background:#fed7d7;color:#9b2c2c}
  table{width:100%;border-collapse:collapse;font-size:.88rem;margin-top:8px}
  th,td{text-align:left;padding:7px 8px;border-bottom:1px solid #eee9da}
  th{color:var(--muted);font-weight:600}
  .hpbar{height:12px;background:#e5e0cf;border-radius:999px;overflow:hidden;margin:6px 0}
  .hpfill{height:100%;background:linear-gradient(90deg,#e53e3e,#dd6b20)}
  .msg{padding:10px 12px;border-radius:10px;margin-bottom:12px;font-size:.9rem;display:none}
  .msg.ok{background:#d4f0dc;color:#1b5e32;display:block}
  .msg.bad{background:#fed7d7;color:#9b2c2c;display:block}
  .muted{color:var(--muted);font-size:.85rem}
  .mono{font-family:ui-monospace,SFMono-Regular,monospace;font-size:.82rem}
</style></head><body><div class="wrap">
  <div class="row" style="justify-content:space-between">
    <div><h1>TamaPoke Relay Admin</h1><p class="sub">Group, member, passcode &amp; raid controls for your self-hosted server</p></div>
    <div id="topActions" style="display:none" class="row">
      <button class="ghost" id="btnRefresh">Refresh</button>
      <button class="ghost" id="btnLogout">Sign Out</button>
    </div>
  </div>
  <div id="msg" class="msg"></div>
  <div id="loginCard" class="card">
    <h2>Admin Sign In</h2>
    <p class="muted">Enter the <code>TAMAPOKE_ADMIN_KEY</code> configured in your Dockge stack.</p>
    <div class="row">
      <input id="keyInput" type="password" placeholder="Admin key" style="min-width:240px">
      <label class="muted"><input id="chkShowKey" type="checkbox"> Show</label>
      <button class="ok" id="btnLogin">Unlock</button>
    </div>
  </div>
  <div id="app" style="display:none"></div>
</div>
<script>
const K = 'tamapoke_admin_key';
function getKey() { return sessionStorage.getItem(K) || ''; }
function flash(text, ok = true) {
  const m = document.getElementById('msg');
  m.className = 'msg ' + (ok ? 'ok' : 'bad');
  m.textContent = text;
}
function esc(s) {
  return String(s ?? '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
}
function ago(ts) {
  if (!ts) return '-';
  const d = Math.max(0, Math.floor(Date.now() / 1000 - ts));
  if (d < 60) return d + 's ago';
  if (d < 3600) return Math.floor(d / 60) + 'm ago';
  if (d < 86400) return Math.floor(d / 3600) + 'h ago';
  return Math.floor(d / 86400) + 'd ago';
}
async function api(path, method = 'GET', body = null) {
  const opts = { method, headers: { 'X-Admin-Key': getKey() } };
  if (body) {
    opts.headers['Content-Type'] = 'application/json';
    opts.body = JSON.stringify(body);
  }
  const r = await fetch(path, opts);
  const data = await r.json().catch(() => ({}));
  if (!r.ok) throw new Error(data.detail || ('HTTP ' + r.status));
  return data;
}
async function login() {
  const k = document.getElementById('keyInput').value.trim();
  if (!k) { flash('Enter your admin key first', false); return; }
  sessionStorage.setItem(K, k);
  await loadState();
}
function logout() {
  sessionStorage.removeItem(K);
  document.getElementById('app').style.display = 'none';
  document.getElementById('topActions').style.display = 'none';
  document.getElementById('loginCard').style.display = 'block';
}
async function act(path, body, okMsg) {
  try {
    await api(path, 'POST', body);
    flash(okMsg, true);
    await loadState();
  } catch (e) {
    flash(e.message, false);
  }
}
async function loadState() {
  try {
    const d = await api('/admin/api/overview');
    document.getElementById('loginCard').style.display = 'none';
    document.getElementById('topActions').style.display = 'flex';
    const app = document.getElementById('app');
    app.style.display = 'block';
    let html = '';
    if (d.staticGroups.length) {
      html += '<div class="card"><h2>Pinned Groups (Dockge Env)</h2><p class="muted">Controlled by <code>TAMAPOKE_STATIC_GROUPS</code>: '
        + d.staticGroups.map(g => '<span class="pill env">' + esc(g) + '</span>').join(' ') + '</p></div>';
    }
    if (!d.groups.length) {
      html += '<div class="card"><p class="muted">No groups in SQLite yet. Once a board syncs, it will appear here.</p></div>';
    }
    for (const g of d.groups) {
      const gc = esc(g.groupCode);
      html += '<div class="card"><div class="row" style="justify-content:space-between"><div><h2>'
        + gc + ' ' + (g.pinned ? '<span class="pill env">PINNED IN DOCKGE</span>' : '<span class="pill">SQLITE AUTH</span>')
        + '</h2></div><div class="row">';
      if (!g.pinned) {
        html += '<button class="ghost" data-act="setpass" data-group="' + gc + '">Change Passcode</button>';
      }
      html += '<button class="ghost" data-act="reroll" data-group="' + gc + '">Reroll Raid Boss</button>';
      html += '<button class="bad" data-act="delgroup" data-group="' + gc + '">Delete Group</button>';
      html += '</div></div>';
      html += '<h3 style="margin:12px 0 4px;font-size:.95rem">Members (' + g.members.length + ')</h3>';
      if (g.members.length) {
        html += '<table><tr><th>Trainer</th><th>Device</th><th>Active</th><th>Dex / Streak</th><th>Last Sync</th><th></th></tr>';
        for (const m of g.members) {
          html += '<tr><td><b>' + esc(m.trainerName) + '</b></td><td class="mono">' + esc(m.deviceId)
            + '</td><td>' + (m.isEgg ? 'Egg' : '#' + m.speciesId + ' Lv.' + m.level + (m.shiny ? ' &#9733;' : ''))
            + '</td><td>' + m.dexCount + ' / ' + m.streak + 'd</td><td>' + ago(m.lastSyncTs)
            + '</td><td><button class="bad" data-act="kick" data-group="' + gc + '" data-dev="' + esc(m.deviceId)
            + '" data-name="' + esc(m.trainerName) + '">Kick</button></td></tr>';
        }
        html += '</table>';
      } else {
        html += '<p class="muted">No members yet.</p>';
      }
      if (g.raid) {
        const r = g.raid;
        const pct = r.maxHp > 0 ? Math.round(100 * r.curHp / r.maxHp) : 0;
        html += '<h3 style="margin:14px 0 4px;font-size:.95rem">Weekend Raid <span class="pill live">' + esc(r.weekendKey)
          + '</span> &mdash; ' + esc(r.bossName) + ' (#' + r.bossDex + ')</h3>';
        html += '<div class="muted">HP: <b>' + r.curHp + ' / ' + r.maxHp + '</b> (' + pct + '%)'
          + (r.curHp === 0 ? ' &middot; DEFEATED by ' + esc(r.finisherName) : '') + '</div>';
        html += '<div class="hpbar"><div class="hpfill" style="width:' + pct + '%"></div></div>';
        if (r.damage.length) {
          html += '<table><tr><th>Trainer</th><th>Damage</th><th>Attempts</th><th>Claimed</th><th></th></tr>';
          for (const row of r.damage) {
            html += '<tr><td>' + esc(row.trainerName) + '</td><td>' + row.damage + '</td><td>' + row.attemptsUsed + '/2</td><td>'
              + (row.claimed ? 'Yes' : 'No') + '</td><td><button class="ghost" data-act="resetraid" data-group="' + gc
              + '" data-wk="' + esc(r.weekendKey) + '" data-dev="' + esc(row.deviceId)
              + '" data-name="' + esc(row.trainerName) + '">Reset Cooldown</button></td></tr>';
          }
          html += '</table>';
        }
      }
      if (g.trades.length) {
        html += '<h3 style="margin:14px 0 4px;font-size:.95rem">Active Trades (' + g.trades.length + ')</h3><table><tr><th>ID</th><th>From &rarr; To</th><th>Status</th><th></th></tr>';
        for (const t of g.trades) {
          html += '<tr><td class="mono">' + esc(t.id) + '</td><td>' + esc(t.fromName) + ' &rarr; ' + esc(t.toName)
            + '</td><td>' + esc(t.status) + '</td><td><button class="bad" data-act="canceltrade" data-trade="' + esc(t.id)
            + '">Cancel</button></td></tr>';
        }
        html += '</table>';
      }
      html += '</div>';
    }
    html += '<div class="card"><h2>Recent 403 Auth Failures</h2>';
    if (d.recentAuthFailures.length) {
      html += '<table><tr><th>When</th><th>Group Sent</th><th>Matched</th><th>Trainer</th><th>Device</th><th>Reason</th></tr>';
      for (const f of d.recentAuthFailures) {
        html += '<tr><td>' + ago(f.ts) + '</td><td class="mono">' + esc(f.groupCode) + '</td><td class="mono">'
          + esc(f.canonicalGroup) + '</td><td>' + esc(f.trainerName) + '</td><td class="mono">' + esc(f.deviceId)
          + '</td><td>' + esc(f.reason) + '</td></tr>';
      }
      html += '</table>';
    } else {
      html += '<p class="muted">None recorded since container start.</p>';
    }
    html += '</div>';
    app.innerHTML = html;
  } catch (e) {
    logout();
    flash(e.message, false);
  }
}

document.getElementById('btnLogin').addEventListener('click', login);
document.getElementById('btnRefresh').addEventListener('click', loadState);
document.getElementById('btnLogout').addEventListener('click', logout);
document.getElementById('keyInput').addEventListener('keydown', e => { if (e.key === 'Enter') login(); });
document.getElementById('chkShowKey').addEventListener('change', e => {
  document.getElementById('keyInput').type = e.target.checked ? 'text' : 'password';
});
document.getElementById('app').addEventListener('click', async e => {
  const b = e.target.closest('button[data-act]');
  if (!b) return;
  const a = b.dataset.act;
  const g = b.dataset.group;
  if (a === 'setpass') {
    const pw = prompt('New passcode for group "' + g + '" (1-32 chars):');
    if (pw && pw.trim()) await act('/admin/api/group/passcode', { groupCode: g, passcode: pw.trim() }, 'Updated passcode for ' + g);
  } else if (a === 'reroll') {
    if (confirm('Reroll current weekend Raid Boss for "' + g + '"?')) {
      await act('/admin/api/raid/reroll', { groupCode: g }, 'Rerolled Raid Boss');
    }
  } else if (a === 'delgroup') {
    if (confirm('Delete group "' + g + '" and ALL its members/raids/trades?')) {
      await act('/admin/api/group/delete', { groupCode: g }, 'Deleted group ' + g);
    }
  } else if (a === 'kick') {
    if (confirm('Kick ' + b.dataset.name + ' from "' + g + '"?')) {
      await act('/admin/api/member/kick', { groupCode: g, deviceId: b.dataset.dev }, 'Kicked ' + b.dataset.name);
    }
  } else if (a === 'resetraid') {
    await act('/admin/api/raid/reset-member', { groupCode: g, weekendKey: b.dataset.wk, deviceId: b.dataset.dev }, 'Reset attempts for ' + b.dataset.name);
  } else if (a === 'canceltrade') {
    await act('/admin/api/trade/cancel', { tradeId: b.dataset.trade }, 'Canceled trade');
  }
});
if (getKey()) loadState();
</script></body></html>
"""


def build_admin_router(db: RelayDB) -> APIRouter:
    router = APIRouter()

    @router.get("/admin", response_class=HTMLResponse)
    def admin_page() -> HTMLResponse:
        if not os.environ.get("TAMAPOKE_ADMIN_KEY", "").strip():
            raise HTTPException(status_code=404, detail="Admin disabled")
        return HTMLResponse(ADMIN_HTML)

    @router.get("/admin/api/overview")
    def admin_overview(x_admin_key: Optional[str] = Header(default=None)) -> Dict[str, Any]:
        _require_admin(x_admin_key)
        static_groups = _parse_static_groups(os.environ.get("TAMAPOKE_STATIC_GROUPS", ""))
        static_lower = {k.lower() for k in static_groups}
        now_ts = int(time.time())
        force_raid = os.environ.get("TAMAPOKE_FORCE_RAID", "0") == "1"
        _, cur_wk, _, _ = weekend_window(now_ts, force_active=force_raid)

        with db._connect() as conn:
            g_rows = conn.execute(
                "SELECT group_code, created_at FROM groups ORDER BY created_at ASC"
            ).fetchall()
            groups_out: List[Dict[str, Any]] = []
            for gr in g_rows:
                gc = gr["group_code"]
                m_rows = conn.execute(
                    "SELECT device_id, trainer_name, species_id, shiny, level, is_egg, "
                    "dex_count, streak, last_sync_ts FROM members WHERE group_code = ? "
                    "ORDER BY last_sync_ts DESC",
                    (gc,),
                ).fetchall()
                members = [
                    {
                        "deviceId": r["device_id"],
                        "trainerName": r["trainer_name"],
                        "speciesId": int(r["species_id"]),
                        "shiny": bool(r["shiny"]),
                        "level": int(r["level"]),
                        "isEgg": bool(r["is_egg"]),
                        "dexCount": int(r["dex_count"]),
                        "streak": int(r["streak"]),
                        "lastSyncTs": int(r["last_sync_ts"]),
                    }
                    for r in m_rows
                ]
                raid_row = conn.execute(
                    "SELECT * FROM raids WHERE group_code = ? ORDER BY created_at DESC LIMIT 1",
                    (gc,),
                ).fetchone()
                raid_out = None
                if raid_row is not None:
                    bd = int(raid_row["boss_dex"])
                    boss = BOSS_BY_DEX.get(bd)
                    d_rows = conn.execute(
                        "SELECT device_id, trainer_name, damage, attempts_used, last_attempt_ts, claimed "
                        "FROM raid_damage WHERE weekend_key = ? AND group_code = ? ORDER BY damage DESC",
                        (raid_row["weekend_key"], gc),
                    ).fetchall()
                    raid_out = {
                        "weekendKey": raid_row["weekend_key"],
                        "isCurrent": raid_row["weekend_key"] == cur_wk,
                        "bossDex": bd,
                        "bossName": boss.name if boss else f"#{bd}",
                        "maxHp": int(raid_row["max_hp"]),
                        "curHp": int(raid_row["cur_hp"]),
                        "finisherName": raid_row["finisher_name"],
                        "damage": [
                            {
                                "deviceId": dr["device_id"],
                                "trainerName": dr["trainer_name"],
                                "damage": int(dr["damage"]),
                                "attemptsUsed": int(dr["attempts_used"]),
                                "claimed": bool(dr["claimed"]),
                            }
                            for dr in d_rows
                        ],
                    }
                t_rows = conn.execute(
                    "SELECT id, from_name, to_name, status FROM trades "
                    "WHERE group_code = ? AND status IN ('pending', 'accepted') ORDER BY updated_at DESC",
                    (gc,),
                ).fetchall()
                trades = [
                    {
                        "id": tr["id"],
                        "fromName": tr["from_name"],
                        "toName": tr["to_name"],
                        "status": tr["status"],
                    }
                    for tr in t_rows
                ]
                groups_out.append(
                    {
                        "groupCode": gc,
                        "pinned": gc.lower() in static_lower,
                        "members": members,
                        "raid": raid_out,
                        "trades": trades,
                    }
                )
        return {
            "ts": now_ts,
            "staticGroups": sorted(static_groups.keys()),
            "groups": groups_out,
            "recentAuthFailures": list(db.recent_auth_failures),
        }

    @router.post("/admin/api/group/passcode")
    def admin_set_passcode(
        req: SetPasscodeReq, x_admin_key: Optional[str] = Header(default=None)
    ) -> Dict[str, Any]:
        _require_admin(x_admin_key)
        gc = req.groupCode.strip()
        pw = req.passcode.strip()
        salt = secrets.token_hex(16)
        h = _hash_passcode(pw, salt)
        with db._connect() as conn:
            cur = conn.execute(
                "UPDATE groups SET pass_salt = ?, pass_hash = ? WHERE group_code = ?",
                (salt, h, gc),
            )
            if cur.rowcount == 0:
                conn.execute(
                    "INSERT INTO groups (group_code, pass_salt, pass_hash, created_at) VALUES (?, ?, ?, ?)",
                    (gc, salt, h, int(time.time())),
                )
        return {"ok": True, "groupCode": gc}

    @router.post("/admin/api/member/kick")
    def admin_kick_member(
        req: GroupMemberReq, x_admin_key: Optional[str] = Header(default=None)
    ) -> Dict[str, Any]:
        _require_admin(x_admin_key)
        with db._connect() as conn:
            cur = conn.execute(
                "DELETE FROM members WHERE group_code = ? AND device_id = ?",
                (req.groupCode.strip(), req.deviceId.strip()),
            )
        return {"ok": True, "removed": cur.rowcount}

    @router.post("/admin/api/group/delete")
    def admin_delete_group(
        req: GroupOnlyReq, x_admin_key: Optional[str] = Header(default=None)
    ) -> Dict[str, Any]:
        _require_admin(x_admin_key)
        gc = req.groupCode.strip()
        with db._connect() as conn:
            for tbl in (
                "raid_damage",
                "raids",
                "trades",
                "postcard_cheers",
                "postcards",
                "care_packages",
                "processed_events",
                "members",
                "groups",
            ):
                conn.execute(f"DELETE FROM {tbl} WHERE group_code = ?", (gc,))
        return {"ok": True, "groupCode": gc}

    @router.post("/admin/api/raid/reroll")
    def admin_reroll_raid(
        req: GroupOnlyReq, x_admin_key: Optional[str] = Header(default=None)
    ) -> Dict[str, Any]:
        _require_admin(x_admin_key)
        gc = req.groupCode.strip()
        now_ts = int(time.time())
        force_raid = os.environ.get("TAMAPOKE_FORCE_RAID", "0") == "1"
        _, wk_key, start_ts, end_ts = weekend_window(now_ts, force_active=force_raid)
        with db._connect() as conn:
            hist_rows = conn.execute(
                "SELECT boss_dex FROM raids WHERE group_code = ? ORDER BY created_at DESC LIMIT ?",
                (gc, NO_REPEAT_WEEKS),
            ).fetchall()
            recent = [int(r["boss_dex"]) for r in hist_rows]
            boss = pick_raid_boss(recent)
            cnt = conn.execute(
                "SELECT COUNT(*) AS c FROM members WHERE group_code = ?",
                (gc,),
            ).fetchone()["c"]
            max_hp = compute_boss_max_hp(boss.dex, max(1, int(cnt)))
            conn.execute(
                "DELETE FROM raid_damage WHERE weekend_key = ? AND group_code = ?",
                (wk_key, gc),
            )
            conn.execute(
                "INSERT INTO raids (weekend_key, group_code, boss_dex, max_hp, cur_hp, start_ts, end_ts, created_at) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?) "
                "ON CONFLICT(weekend_key, group_code) DO UPDATE SET "
                "boss_dex=excluded.boss_dex, max_hp=excluded.max_hp, cur_hp=excluded.cur_hp, "
                "finisher_device='', finisher_name='', defeated_at=NULL",
                (wk_key, gc, boss.dex, max_hp, max_hp, start_ts, end_ts, now_ts),
            )
        return {"ok": True, "weekendKey": wk_key, "bossDex": boss.dex, "bossName": boss.name, "maxHp": max_hp}

    @router.post("/admin/api/raid/reset-member")
    def admin_reset_raid_member(
        req: RaidResetMemberReq, x_admin_key: Optional[str] = Header(default=None)
    ) -> Dict[str, Any]:
        _require_admin(x_admin_key)
        with db._connect() as conn:
            conn.execute(
                "UPDATE raid_damage SET attempts_used = 0, last_attempt_ts = 0 "
                "WHERE weekend_key = ? AND group_code = ? AND device_id = ?",
                (req.weekendKey.strip(), req.groupCode.strip(), req.deviceId.strip()),
            )
        return {"ok": True}

    @router.post("/admin/api/trade/cancel")
    def admin_cancel_trade(
        req: TradeCancelReq, x_admin_key: Optional[str] = Header(default=None)
    ) -> Dict[str, Any]:
        _require_admin(x_admin_key)
        with db._connect() as conn:
            conn.execute(
                "UPDATE trades SET status = 'canceled', updated_at = ? WHERE id = ?",
                (int(time.time()), req.tradeId.strip()),
            )
        return {"ok": True}

    return router
