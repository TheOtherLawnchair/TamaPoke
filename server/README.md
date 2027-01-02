# TamaPoke Private-Group Async Relay Server

Lightweight, self-hostable FastAPI + SQLite (WAL mode) relay for TamaPoke's **Private-Group Async Community** features:
- **Weekend Co-op Raid Bosses** (53 Gen 1–3 bosses, 70/30 Final Form/Legendary with 12-week no-repeat, locked Lv 73 smoothed shared HP scaling `19.0 × smoothedLv73Hp × activeMembers`, Turn-10 Boss Enrage, 2 attempts with 24h cooldown, atomic delta damage including 0-damage retreats)
- **Cross-Country Playdates** (fresh trainer & party snapshots rotated across group members)
- **Care Packages** (1/brother/day: Cheer, Treat, or Gift a Ball)
- **Curated Milestone Postcards + Cheers** (Shiny, Final-Form Evo, Raid Victory — 72h expiry)
- **Async 2-Way Mailbox Trading** (any Box Pokémon, permanent OT tags, 7-day auto-expiry)

All data is strictly isolated per `groupCode`, authenticated with a PBKDF2-HMAC-SHA256 hashed `groupPasscode`, and persisted in a single SQLite database (`/data/tamapoke.db`).

---

## Quick Start (Local Docker Compose)

```bash
cd server
docker compose up -d --build
curl http://localhost:8080/health
# {"ok":true,"ts":...}
```

## Deploying with Dockge + Cloudflare Tunnel

1. Copy the `server/` directory into your Dockge stacks folder (e.g. `/opt/stacks/tamapoke-relay`).
2. In Cloudflare Zero Trust → **Networks → Tunnels**, create a tunnel and copy its `CLOUDFLARED_TOKEN`.
3. Add a Public Hostname route pointing `tamapoke.yourdomain.com` → `http://tamapoke-relay:8080`.
4. Uncomment the `cloudflared:` service in `compose.yaml`, set `CLOUDFLARED_TOKEN` in Dockge's `.env`, and click **Deploy**.
5. On each TamaPoke device (via **Settings → Wi-Fi → SETUP WI-FI** phone portal, or `GROUP <url> <code> <pass>` over serial):
   - **Server URL:** `https://tamapoke.yourdomain.com`
   - **Group Code:** your private group name (up to 16 chars, e.g. `BROS`)
   - **Group Passcode:** shared secret (up to 32 chars — created automatically on the first board that syncs with a new Group Code, or pinned permanently via `TAMAPOKE_STATIC_GROUPS="MyGroup=MyPasscode"` in `compose.yaml`, which overrides any stored SQLite hash; mismatched boards receive `403`).
6. *(Optional)* Set `TAMAPOKE_ADMIN_KEY` in `compose.yaml` to unlock the host admin panel at `https://tamapoke.yourdomain.com/admin` (inspect groups/members, kick devices, change passcodes, reroll raids, reset raid cooldowns, cancel stuck trades, and view recent `403` auth failures). Disabled (`404`) when unset.

## Weekend Raid Window

- **Fixed UTC anchor:** **Friday 22:00 UTC** through **Monday 07:59:59 UTC** (Friday 5:00 PM EST through Sunday 11:59 PM PST; 58-hour window).
- For local off-weekend testing, set `TAMAPOKE_FORCE_RAID=1` in `compose.yaml` (or environment).

## Running Server Tests Locally

```bash
cd server
uv venv --python 3.12 .venv
source .venv/bin/activate
uv pip install -r requirements-dev.txt
pytest -v
```
