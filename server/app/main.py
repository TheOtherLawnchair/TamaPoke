"""FastAPI app for the TamaPoke Private-Group Async Community Relay."""
from __future__ import annotations

import os
import time
from typing import Any, Dict, List, Optional

from fastapi import FastAPI, HTTPException
from pydantic import BaseModel, Field

from .db import RelayDB


class SyncRequest(BaseModel):
    groupCode: str = Field(..., min_length=1, max_length=16)
    groupPasscode: str = Field(..., min_length=1, max_length=32)
    deviceId: str = Field(..., min_length=1, max_length=32)
    trainerName: str = Field("TRAINER", max_length=12)
    snapshot: Dict[str, Any] = Field(default_factory=dict)
    events: List[Dict[str, Any]] = Field(default_factory=list)
    cursors: Dict[str, Any] = Field(default_factory=dict)
    nowTs: Optional[int] = None  # Honored ONLY when TAMAPOKE_ALLOW_TEST_TIME=1


def create_app(db_path: Optional[str] = None) -> FastAPI:
    path = db_path or os.environ.get("TAMAPOKE_DB", "./data/tamapoke.db")
    db = RelayDB(path)
    app = FastAPI(title="TamaPoke Private-Group Relay", version="1.0.0")
    app.state.db = db

    @app.get("/health")
    def health() -> Dict[str, Any]:
        return {"ok": True, "ts": int(time.time())}

    @app.post("/sync")
    def sync(req: SyncRequest) -> Dict[str, Any]:
        allow_test_time = os.environ.get("TAMAPOKE_ALLOW_TEST_TIME", "0") == "1"
        force_raid = os.environ.get("TAMAPOKE_FORCE_RAID", "0") == "1"
        ota_ver = os.environ.get("TAMAPOKE_OTA_VERSION") or None
        now_ts = int(req.nowTs) if (allow_test_time and req.nowTs) else int(time.time())
        code, body = db.process_sync(
            req.model_dump(),
            now_ts=now_ts,
            force_raid=force_raid,
            ota_version=ota_ver,
        )
        if code != 200:
            raise HTTPException(status_code=code, detail=body.get("detail", "Forbidden"))
        return body

    return app


# Lazy ASGI wrapper for `uvicorn app.main:app` so importing create_app() in
# tests does not eagerly create ./data/tamapoke.db.
_default_app: Optional[FastAPI] = None


async def app(scope, receive, send):
    global _default_app
    if _default_app is None:
        _default_app = create_app()
    await _default_app(scope, receive, send)
